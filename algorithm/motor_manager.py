from adafruit_servokit import ServoKit
from config.config import load_config
import time
import parsing_flag
from error_manager import DisplayError
from config.parsing_flag import parse_flags


class MotorManager:
    """
    This class is use for init motor and manage it
    """
    def __init__(self, v_reset: int, v_motor_tag: int) -> None:
        config = load_config()
        self.flags = parse_flags()
        self.v_reset: int = v_reset
        self.v_mindeg: int = config.v_min_deg
        self.v_maxdeg: int = config.v_max_deg
        self.v_motor_tag: int = v_motor_tag
        self.calibrage()
        self.actual_deg: int = 0

    def calibrage(self) -> None:
        """
        This function is use to put the motor to this original values
        like a 'reset'
        """
        if self.actual_deg == self.v_reset:
            if self.flags["v_verbose"]:
                print(f"[{time.strftime("%H:%M:%S")}]: No need to calibrate the motor; it is already at its default value.")
        else:
            kit.servo[self.v_motor_tag].angle = self.v_reset
            self.actual_deg = self.v_reset
            if self.flags["v_verbose"]:
                print(f"[{time.strftime("%H:%M:%S")}]: The {self.v_motor_tag} motor have been correctly update to {self.v_reset}")

    def rotate(self, deg: int) -> None:
        """
        This function is use to rotate motor

        ARGS:
        deg: is a int, he represents the number of degrees that the motor
        will turn.
        """
        if (deg > self.v_maxdeg or deg < self.v_mindeg):
            DisplayError(f"""The requested rotation of motor
                {self.v_motor_tag} exceeds the limits.""")
        else:
            self.actual_deg += deg
            kit.servo[self.v_motor_tag].angle = self.actual_deg
            if self.flags["v_verbose"]:
                print(f"[{time.strftime("%H:%M:%S")}]: The {self.v_motor_tag} motor have been correctly update to {deg}.")


kit = ServoKit(channels=16)
if __name__ == '__main__':
    motor_1 = MotorManager(config.v_init_m1, 0)
    motor_2 = MotorManager(config.v_init_m2, 1)
    time.sleep(2)
    motor_1.rotate(5)
    motor_2.rotate(5)
