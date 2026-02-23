# non-custom module
from pydantic import (
    BaseModel,
    field_validator,
    Field
    )
from configparser import ConfigParser
from typing import Optional, Any
from pathlib import Path
# custon module
from error_manager import NoDefaultArgument


class ConfigModel(BaseModel):
    """
    Check the validity of variables
    entered by the user in the configuration
    file. Values are converted to int. I use pydantic
    """
    # display size
    v_width: int = Field(ge=320, le=1920)
    v_height: int = Field(ge=240, le=1080)
    # motor value
    v_max_deg: int
    v_min_deg: int
    v_init_m1: int
    v_init_m2: int

    @field_validator("v_max_deg", "v_min_deg", "v_init_m1", "v_init_m2")
    def motor_type(cls, value: int):
        """
        custom field, check motor variable
        """
        min_val = 0
        max_val = 360
        if value < min_val or value > max_val:
            raise ValueError
        return value


class ConfigManager:
    """
    This class is used to create and parse the
    configuration file. ConfigParser is used.
    """
    def __init__(self, file_name: str, config: Optional[dict[str, str]] = None
                 ) -> None:
        """
        Initialization of our values
        """
        self.config = ConfigParser()
        self.file_name = file_name
        if not self.is_exist():
            if config is None:
                raise NoDefaultArgument(f"The '{file_name}' file "
                                        "does not exist, so you must "
                                        "provide a default configuration.")
            self.config["DEFAULT"] = config

    def parse_file(self) -> dict[str, Any]:
        """Create a dict with our values parse into config file

        Returns:
            dict[str, Any]: This dict contains variable name and us value
        """
        config_values: dict[str, Any] = {}
        self.config.read(self.file_name)
        for key, value in self.config.items("DEFAULT"):
            if not key[0] == '#':
                config_values[key] = value
        return config_values

    def create_config_file(self) -> None:
        """
        Create config file with default config
        """
        with open(self.file_name, "w") as configfile:
            self.config.write(configfile)

    def is_exist(self) -> bool:
        """Return bool is fconfig file exist

        Returns:
            bool: True if file exist False otherwise
        """
        return Path(self.file_name).is_file()

    def get_config(self) -> ConfigModel:
        """Check if the values are correct

        Returns:
            ConfigModel: Represents the variables in my config
        """
        value = self.parse_file()
        return ConfigModel(**value)


def load_config() -> ConfigModel:
    """Organise parsing and checking if value is valid

    Returns:
        ConfigModel: Represents the variables in my config
    """
    default_config = {
        "# display": "min 50 and max 1920",
        "v_width": "320",
        "v_height": "240",
        "# motor": "min 0 and max 360, (be mindful of your engines limits)",
        "v_max_deg": "180",
        "v_min_deg": "0",
        "v_init_m1": "97",
        "v_init_m2": "80"
    }
    config = ConfigManager("config.ini", default_config)
    if not config.is_exist():
        config.create_config_file()
    return config.get_config()


if __name__ == "__main__":
    try:
        print(f"Test Parsing, value return:\n{load_config()}")
    except ValueError:
        print("ERROR: name or value in config file are invalid")
    except NoDefaultArgument as e:
        print(e)
    except Exception as e:
        print(e)
    finally:
        print("Parsing is correctly executed.")
