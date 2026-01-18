from adafruit_servokit import ServoKit
import sys
import time
import parsing


class ErrorsManager:
    @staticmethod
    def displayErrors(message):
        print(f"[{time.strftime("%H:%M:%S")}][ERROR]: {message}")


class MotorManager:
    def __init__(self, v_reset, v_min_deg, v_max_deg, v_motor_tag):
        self.v_reset = v_reset
        self.v_mindeg = v_min_deg
        self.v_maxdeg = v_max_deg
        self.v_motor_tag = v_motor_tag

    def calibrage(self):
        kit.servo[self.v_motor_tag].angle = self.v_reset
        if parsing.v_verbose:
            print(f"""[{time.strftime("%H:%M:%S")}]: The
                {self.v_motor_tag} motor have been
                correctly update to {self.v_reset}""")

    def go_to(self, deg):
        if (deg > self.v_maxdeg or deg < self.v_mindeg):
            ErrorsManager.displayErrors(f"""The requested rotation of motor
                {self.v_motor_tag} exceeds the limits.""")
        kit.servo[self.v_motor_tag].angle = deg
        if parsing.v_verbose:
            print(f"""[{time.strftime("%H:%M:%S")}]: The
                {self.v_motor_tag} motor have been
                correctly update to {deg}""")


kit = ServoKit(channels=16)
sys.path.append("parsing")
