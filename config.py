import configparser

config = configparser.ConfigParser()

config["DEFAULT WINDOWS"] = {
    "kit": "ServoKit(channels = 16)",
    "v_width": "320",
    "v_height": "240",
    "v_max_deg": "180",
    "v_min_deg": "0",
    "v_init_m1": "97",
    "v_init_m2": "80"
}

with open("config.ini", "w") as configfile:
    config.write(configfile)
