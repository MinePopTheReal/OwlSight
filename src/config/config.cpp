#include "config/config.hpp"

#include <toml++/toml.hpp>

#include <chrono>
#include <deque>
#include <filesystem>
#include <format>
#include <limits>
#include <set>
#include <type_traits>
#include <stdexcept>
#include <string_view>

namespace bigbrother {

namespace {

// Reads the keys of one TOML table (a [section]) into C++ variables, and
// remembers which keys were used, to warn about the others afterwards.
class SectionReader {
public:
    // `table` may be null when the section is absent from the file: every
    // optional key then keeps its default value.
    SectionReader(const toml::table* table, std::string name, const std::string& file)
        : table_(table)
        , name_(std::move(name))
        , file_(file)
    {
    }

    // Optional key: `out` keeps its default value if the key is absent.
    template <typename T>
    void read(std::string_view key, T& out)
    {
        if (const toml::node* node = find(key)) {
            out = convert<T>(*node, key);
        }
    }

    // Required key: error if absent.
    template <typename T>
    void require(std::string_view key, T& out)
    {
        const toml::node* node = find(key);
        if (node == nullptr) {
            throw std::runtime_error(std::format("{}: missing required key '{}.{}'", file_, name_, key));
        }
        out = convert<T>(*node, key);
    }

    // Marks a key as known without reading it (used for sub-sections,
    // which are read by their own SectionReader).
    void markUsed(std::string_view key) { used_.insert(std::string(key)); }

    // Adds a warning for every key of the section that was never read.
    void collectUnknownKeys(std::vector<std::string>& warnings) const
    {
        if (table_ == nullptr) {
            return;
        }
        for (const auto& [key, node] : *table_) {
            if (!used_.contains(std::string(key.str()))) {
                const std::string fullKey = name_.empty() ? std::string(key.str())
                                                          : std::format("{}.{}", name_, key.str());
                warnings.push_back(std::format("{}:{}: unknown key '{}' (ignored; typo?)", file_,
                                               node.source().begin.line, fullKey));
            }
        }
    }

private:
    const toml::node* find(std::string_view key)
    {
        used_.insert(std::string(key));
        return table_ != nullptr ? table_->get(key) : nullptr;
    }

    [[noreturn]] void typeError(const toml::node& node, std::string_view key, std::string_view expected) const
    {
        throw std::runtime_error(std::format("{}:{}: '{}.{}' must be {}", file_, node.source().begin.line,
                                             name_, key, expected));
    }

    // One overload per C++ type we read. toml++'s value<T>() converts when it
    // is lossless (integer 8 -> 8.0, float 25.0 -> 25) and returns an empty
    // optional otherwise (3.5 as an integer): we turn that into an error.
    template <typename T>
    T convert(const toml::node& node, std::string_view key) const
    {
        if constexpr (std::is_same_v<T, bool>) {
            // value_exact: no conversion at all (toml++ would accept 1 as true).
            if (auto v = node.value_exact<bool>()) {
                return *v;
            }
            typeError(node, key, "true or false");
        } else if constexpr (std::is_same_v<T, std::string>) {
            if (auto v = node.value_exact<std::string>()) {
                return *v;
            }
            typeError(node, key, "a string (between quotes)");
        } else if constexpr (std::is_floating_point_v<T>) {
            if (auto v = node.value<T>(); v && node.is_number()) {
                return *v;
            }
            typeError(node, key, "a number");
        } else { // integers
            if (auto v = node.value<std::int64_t>(); v && node.is_number()
                && *v >= std::numeric_limits<T>::min() && *v <= std::numeric_limits<T>::max()) {
                return static_cast<T>(*v);
            }
            typeError(node, key, "a whole number in range");
        }
    }

    const toml::table* table_;
    std::string name_;
    const std::string& file_;
    std::set<std::string> used_;
};

void readServo(SectionReader& section, ServoConfig& servo)
{
    // The calibration is specific to this arm: no default can be safe.
    section.require("channel", servo.channel);
    section.require("center_pulse_us", servo.centerPulseUs);
    section.require("inverted", servo.inverted);
    section.require("min_angle_deg", servo.minAngleDeg);
    section.require("max_angle_deg", servo.maxAngleDeg);
    section.read("us_per_degree", servo.usPerDegree);
}

// Returns the sub-table `name` of `parent`, or null if absent. Error if the
// key exists but is not a table (e.g. `camera = 3` instead of `[camera]`).
const toml::table* subTable(const toml::table& parent, std::string_view name, std::string_view fullName,
                            const std::string& file)
{
    const toml::node* node = parent.get(name);
    if (node == nullptr) {
        return nullptr;
    }
    if (!node->is_table()) {
        throw std::runtime_error(std::format("{}:{}: '{}' must be a section ([{}])", file,
                                             node->source().begin.line, fullName, fullName));
    }
    return node->as_table();
}

} // namespace

LoadedConfig loadConfig(const std::string& path)
{
    if (!std::filesystem::is_regular_file(path)) {
        throw std::runtime_error(std::format(
            "config file not found: {} (run from the repository root, or use --config <file>)", path));
    }

    toml::table root;
    try {
        root = toml::parse_file(path);
    } catch (const toml::parse_error& e) {
        // Syntax error (missing quote, duplicate key...) or unreadable file.
        const auto& where = e.source().begin;
        throw std::runtime_error(std::format("{}:{}:{}: {}", path, where.line, where.column, e.description()));
    }

    LoadedConfig result;
    AppConfig& config = result.config;
    // Kept to check unknown keys at the end. A deque, not a vector: we hold
    // references to its elements, and a vector may move them in memory when
    // it grows (the references would then dangle); a deque never moves its
    // elements when adding at the end.
    std::deque<SectionReader> sections;

    const auto section = [&](const toml::table* table, std::string name) -> SectionReader& {
        return sections.emplace_back(table, std::move(name), path);
    };

    // [hardware]
    {
        SectionReader& s = section(subTable(root, "hardware", "hardware", path), "hardware");
        s.read("i2c_bus", config.hardware.i2cBus);
        s.read("pca9685_address", config.hardware.pca9685Address);
    }

    // [servos.pan] and [servos.tilt]: required.
    {
        const toml::table* servos = subTable(root, "servos", "servos", path);
        if (servos == nullptr) {
            throw std::runtime_error(std::format(
                "{}: missing [servos.pan] and [servos.tilt] (run tools/servo_calibrate)", path));
        }
        for (const auto& [name, servo] : {std::pair{"pan", &config.pan}, std::pair{"tilt", &config.tilt}}) {
            const std::string fullName = std::string("servos.") + name;
            const toml::table* table = subTable(*servos, name, fullName, path);
            if (table == nullptr) {
                throw std::runtime_error(std::format("{}: missing section [{}]", path, fullName));
            }
            readServo(section(table, fullName), *servo);
            try {
                validateServoConfig(*servo);
            } catch (const std::invalid_argument& e) {
                throw std::runtime_error(std::format("{}: [{}]: {}", path, fullName, e.what()));
            }
        }
        // Anything else under [servos] (e.g. [servos.pna]) is a typo.
        SectionReader& rest = section(servos, "servos");
        rest.markUsed("pan");
        rest.markUsed("tilt");
    }

    // [camera]
    {
        SectionReader& s = section(subTable(root, "camera", "camera", path), "camera");
        s.read("width", config.camera.size.width);
        s.read("height", config.camera.size.height);
        s.read("min_fps", config.camera.minFps);
        s.read("max_fps", config.camera.maxFps);
    }

    // [detector]
    {
        SectionReader& s = section(subTable(root, "detector", "detector", path), "detector");
        s.read("model", config.detector.modelPath);
        s.read("score_threshold", config.detector.scoreThreshold);
        s.read("nms_threshold", config.detector.nmsThreshold);
        s.read("threads", config.detector.threads);
    }

    // [tracker]
    {
        SectionReader& s = section(subTable(root, "tracker", "tracker", path), "tracker");
        std::int64_t forgetAfterMs = config.tracker.forgetAfter.count();
        s.read("forget_after_ms", forgetAfterMs);
        config.tracker.forgetAfter = std::chrono::milliseconds(forgetAfterMs);
    }

    // [controller]
    {
        SectionReader& s = section(subTable(root, "controller", "controller", path), "controller");
        ControllerConfig& c = config.controller;
        s.read("gain", c.gainPerSecond);
        s.read("smoothing_s", c.smoothingTimeS);
        s.read("dead_zone_deg", c.deadZoneDeg);
        s.read("max_speed_deg_per_s", c.maxSpeedDegPerS);
        s.read("coast_time_s", c.coastTimeS);
        s.read("return_home_after_s", c.returnHomeAfterS);
        s.read("return_home_speed_deg_per_s", c.returnHomeSpeedDegPerS);
        s.read("horizontal_fov_deg", c.horizontalFovDeg);
        s.read("vertical_fov_deg", c.verticalFovDeg);
    }

    // [display]
    {
        SectionReader& s = section(subTable(root, "display", "display", path), "display");
        s.read("max_fps", config.display.maxFps);
        s.read("scale", config.display.scale);
        s.read("web_port", config.display.webPort);
        s.read("web_allow_network", config.display.webAllowNetwork);
        s.read("jpeg_quality", config.display.jpegQuality);
        const DisplayConfig& d = config.display;
        if (d.maxFps < 0.0 || d.scale <= 0.0) {
            throw std::runtime_error(std::format(
                "{}: [display]: max_fps must be >= 0 and scale > 0", path));
        }
        if (d.webPort < 1 || d.webPort > 65535 || d.jpegQuality < 1 || d.jpegQuality > 100) {
            throw std::runtime_error(std::format(
                "{}: [display]: web_port must be 1-65535 and jpeg_quality 1-100", path));
        }
    }

    // Top-level sections we do not know about.
    {
        SectionReader& top = section(&root, ""); // empty name = top level
        for (const char* known : {"hardware", "servos", "camera", "detector", "tracker", "controller", "display"}) {
            top.markUsed(known);
        }
    }

    for (const SectionReader& s : sections) {
        s.collectUnknownKeys(result.warnings);
    }
    return result;
}

} // namespace bigbrother
