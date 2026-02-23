
from motor_manager import MotorManager
from config.config import load_config


class EngineOrder:
    def __init__(self):
        self.config = load_config()
        self.motor_1 = MotorManager(self.config.v_init_m1, 0)
        self.motor_2 = MotorManager(self.config.v_init_m2, 1)
        self.cam_center_x = self.config.v_width / 2
        self.cam_center_y = self.config.v_height / 2

    def px2deg(self, x: float, y: float, x_radius: int, y_radius: int
               ) -> tuple[float, float]:
        deg_x: float = round(abs((x - self.cam_center_x) / x_radius))
        deg_y: float = round(abs((y - self.cam_center_y) / y_radius))
        return (deg_x, deg_y)

    def engine_order(self, coord: tuple[int, int], size: tuple[int, int]
                     ) -> None:
        # calculing coordinates of center of face
        x, y = (coord[0] + (size[0] / 2)), (coord[1] + (size[1] / 2))
        # calulating disctance into face and camera
        x_radius: int = self.config.v_height - size[1]
        y_radius: int = self.config.v_weight - size[0]
        deg_x, deg_y = self.px2deg(x, y, x_radius, y_radius)
        self.motor_1.rotate(deg_x)
        self.motor_2.rotate(deg_y)
