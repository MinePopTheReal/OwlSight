
from algorithm.motor_manager import MotorManager
from config.config import load_config
from math import sqrt
from time import sleep


class EngineOrder:
    def __init__(self):
        self.config = load_config()
        self.motor_1 = MotorManager(self.config.v_init_m1, 0)
        self.motor_2 = MotorManager(self.config.v_init_m2, 1)
        self.cam_center_x = self.config.v_width / 2
        self.cam_center_y = self.config.v_height / 2
        self.coords: tuple[int | float, int | float] = (float('inf'), float('inf'))

    def px2deg(self, face_center_x: float, face_center_y: float, radius: int
               ) -> tuple[float, float]:
        deg_x: float = round((face_center_x - self.cam_center_x) * (radius / 1000000))
        deg_y: float = round((face_center_y - self.cam_center_y) * (radius / 1000000))
        return (deg_x, deg_y)

    def engine_order(self, coord: tuple[int, int], size: tuple[int, int]
                     ) -> None:
        self.coords = coord
        # calculing coordinates of center of face
        face_center_x, face_center_y = (coord[0] + (size[0] / 2)), (coord[1] + (size[1] / 2))
        # calulating disctance into face and camera
        radius: int = (self.config.v_height * self.config.v_width) - (size[1] * size[0])
        deg_x, deg_y = self.px2deg(face_center_x, face_center_y, radius)
        self.motor_1.rotate(int(-deg_x))
        self.motor_2.rotate(int(deg_y))

