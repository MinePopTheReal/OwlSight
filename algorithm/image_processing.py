# non-custon module
from cv2 import (
    FaceDetectorYN,
    FONT_HERSHEY_SIMPLEX,
    COLOR_RGBA2BGR,
    cvtColor,
    waitKey,
    imshow,
    rectangle,
    circle,
    putText,
    destroyAllWindows
    )
from picamera2 import Picamera2
from pathlib import Path
from os import environ
import numpy as np
# custon module
# from error_manager import ErrorWithFaceDetection
from algorithm.motion_controller import EngineOrder


class ImageProcessing:
    font = FONT_HERSHEY_SIMPLEX
    run_function = True
    picam2 = Picamera2()

    @classmethod
    def image_processing(cls, detector, v_bench) -> None:
        motor_mov = EngineOrder()
        while cls.run_function:
            success: bool
            coord: tuple[int, int]
            face: np.ndarray
            frame: np.ndarray = cls.picam2.capture_array()
            frame = cvtColor(frame, COLOR_RGBA2BGR)
            success, face = detector.detect(frame)
            if not success:
                # raise ErrorWithFaceDetection(
                #     "An error occurred during face detection."
                #     )
                raise Exception
            if face is not None:
                nb_faces: int = face.shape[0]
                score: float
                for x, y, w, h, score in face[:, [0, 1, 2, 3, -1]]:
                    x, y, w, h = int(x), int(y), int(w), int(h)
                    score = float(score)
                    if v_bench:
                        cls.draw_on_frame(frame, (x, y, w, h, score))
                if nb_faces > 1:
                    coord = cls.take_the_best_score(face)
                else:
                    coord: tuple[int, int] = (x, y)
                    size: tuple[int, int] = (w, h)
                motor_mov.engine_order(coord,  size)  # order for engines
            imshow("Video flow", frame)
            if waitKey(1) == ord('1'):
                cls.run_function = False
        cls.clean_exit()

    @classmethod
    def init(cls, v_verbose: bool, v_width, v_height) -> FaceDetectorYN:
        # Path of model
        project_path: Path = Path(__file__).resolve().parent.parent
        # model_path = BASE_DIR / "model" / "face_detection_yunet_2023mar_int8bq.onnx"
        # project_path: Path = Path().absolute()
        file: str = "model/face_detection_yunet_2023mar_int8bq.onnx"
        file_path: str = str(project_path / file)
        # Display info from libcamera
        if not v_verbose:
            environ["LIBCAMERA_LOG_LEVELS"] = "3"
        # Model setup
        detector = FaceDetectorYN.create(
            model=file_path,
            config="",
            input_size=(v_width, v_height),
            score_threshold=0.75,
            nms_threshold=0.3,
            top_k=1
            )
        # Camera setup
        video_config = cls.picam2.create_video_configuration(
            main={"size": (v_width, v_height)},
            controls={"FrameRate": 60})
        cls.picam2.configure(video_config)
        cls.picam2.start()
        return detector

    @classmethod
    def draw_on_frame(cls, frame: np.ndarray,
                      data: tuple[int, int, int, int, float]) -> None:
        x, y, w, h, score = data
        rectangle(frame, (x, y), (x + w, y + h), (0, 0, 255), 1)
        circle(frame, (x + w//2, y + h//2), 1, (0, 0, 255), 1)
        circle(frame, (320//2, 240//2), 1, (0, 255, 0), 1) # fix for all windows format
        putText(frame, f"{(score*100):.2f}%", (x, y - 10),
                cls.font, 0.4, (255, 0, 0), 1)

    @staticmethod
    def take_the_best_score(face: np.ndarray):
        max_score: float = 0
        max_coord: tuple = (0, 0)
        for x, y, score in face[:, [0, 1, -1]]:
            if score > max_score:
                max_score = score
                max_coord = (x, y)
        return max_coord

    @classmethod
    def clean_exit(cls) -> None:
        cls.run_function = False
        cls.picam2.stop()
        destroyAllWindows()


if __name__ == "__main__":
    obj = ImageProcessing()
    detector = obj.init(True, 320, 240)
    print("The program is starting...")
    try:
        obj.image_processing(detector, True)
    except Exception as e:
        print("An error are occured.")
        print(e)
    finally:
        obj.clean_exit()
        print("The program is to close properly.")
