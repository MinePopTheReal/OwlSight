from config.config import load_config
from config.parsing_flag import parse_flags
from algorithm.image_processing import image_processing
from error_manager import DisplayError, NoDefaultArgument


def main():
    flags = parse_flags()
    try:
        config = load_config()
    except NoDefaultArgument as e:
        print(e)
        return None
    except ValueError:
        print(DisplayError("In the configuration file, you must use values that are integers like this: str: <int>"))
        return None
    except Exception as e:
        print(e)
        return None