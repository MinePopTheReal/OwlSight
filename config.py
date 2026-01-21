import configparser

config = configparser.ConfigParser()

config["DEFAULT WINDOWS"] = {
    "v_width": "320",
    "v_height": "240",
    "v_max_deg": "180",
    "v_min_deg": "0",
    "v_init_m1": "97",
    "v_init_m2": "80"
}

with open("config.ini", "w") as configfile:
    config.write(configfile)
configfile.close()

v_width: int = int(config["DEFAULT WINDOWS"]["v_width"])
v_height: int = int(config["DEFAULT WINDOWS"]["v_height"])
v_max_deg: int = int(config["DEFAULT WINDOWS"]["v_max_deg"])
v_min_deg: int = int(config["DEFAULT WINDOWS"]["v_min_deg"])
v_init_m1: int = int(config["DEFAULT WINDOWS"]["v_init_m1"])
v_init_m2: int = int(config["DEFAULT WINDOWS"]["v_init_m2"])
