from adafruit_servokit import ServoKit
import config
import time
import parsing
import sys


class ErrorsManager:
    @staticmethod
    def displayErrors(message):
        err = sys.stderr
        print(f"""[{time.strftime("%H:%M:%S")}][ERROR]: {message}""", file=err)


class MotorManager:
    """
    This class is use for init motor and manage it
    """
    def __init__(self, v_reset: int, v_motor_tag: int) -> None:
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
            if parsing.v_verbose:
                print(f"[{time.strftime("%H:%M:%S")}]: No need to calibrate the motor; it is already at its default value.")
        else:
            kit.servo[self.v_motor_tag].angle = self.v_reset
            self.actual_deg = self.v_reset
            if parsing.v_verbose:
                print(f"[{time.strftime("%H:%M:%S")}]: The {self.v_motor_tag} motor have been correctly update to {self.v_reset}")

    def rotate(self, deg: int) -> None:
        """
        This function is use to rotate motor

        ARGS:
        deg: is a int, he represents the number of degrees that the motor
        will turn.
        """
        if (deg > self.v_maxdeg or deg < self.v_mindeg):
            ErrorsManager.displayErrors(f"""The requested rotation of motor
                {self.v_motor_tag} exceeds the limits.""")
        else:
            kit.servo[self.v_motor_tag].angle = deg
            self.actual_deg += deg
            if parsing.v_verbose:
                print(f"[{time.strftime("%H:%M:%S")}]: The {self.v_motor_tag} motor have been correctly update to {deg}.")


kit = ServoKit(channels=16)
if __name__ == '__main__':
    motor_1 = MotorManager(config.v_init_m1, 0)
    motor_2 = MotorManager(config.v_init_m2, 1)
    time.sleep(2)
    motor_1.rotate(5)
    motor_2.rotate(5)
