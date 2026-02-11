from picamera2 import Picamera2
import cv2
import config
import parsing
import numpy as np
import motion_controller as mc


class ErrorWithFaceDetection(Exception):
    """Raised when face detection fails."""
    pass


def image_processing(detector, picam2) -> None:
    global run_function
    global font
    while run_function:
        success: bool
        face: np.ndarray
        frame: np.ndarray = picam2.capture_array()
        frame = cv2.cvtColor(frame, cv2.COLOR_RGBA2BGR)
        success, face = detector.detect(frame)
        nb_faces: int = face.shape[0]
        print(type(face))
        if not success:
            raise ErrorWithFaceDetection("""
An error occurred during face detection.""")
        if face is not None:
            x: int
            y: int
            w: int
            h: int
            score: float
            for x, y, w, h, score in face[:, [0, 1, 2, 3, -1]]:
                x, y, w, h = int(x), int(y), int(w), int(h)
                score = float(score)
                if parsing.v_bench:
                    draw_on_frame(frame, x, y, w, h, score)
                display_frame(frame)
            if nb_faces > 1:
                coord: tuple = take_the_best_score(face)
            mc.test(coord)
    clean_exit()


def init(picam2):
    detector = cv2.FaceDetectorYN.create(model="/home/minepop/Documents/face_tracking_project/model/face_detection_yunet_2023mar_int8bq.onnx",
                                         config="",
                                         input_size=(config.v_width,
                                                     config.v_height),
                                         score_threshold=0.75,
                                         nms_threshold=0.3,
                                         top_k=1)
    # Camera setup
    video_config = picam2.create_video_configuration(
        main={"size": (config.v_width, config.v_height)},
        controls={"FrameRate": 40})
    picam2.configure(video_config)
    return detector


def display_frame(frame) -> None:
    global run_function
    global font
    cv2.namedWindows('Video flow', cv2.WINDOW_AUTOSIZE)
    cv2.imshow("Video flow", frame)
    # cv2.putText(frame, f"{(score*100):.2f}%", (x, y - 10),
    #             font, 0.4, (255, 0, 0), 1)
    if cv2.waitKey(0.25) == ord('1'):
        run_function = False
    if cv2.waitKey(0.25) == ord('2'):
        parsing.v_bench = not parsing.v_bench


def draw_on_frame(frame: np.ndarray, x: int, y: int, w: int, h: int,
                  score: float) -> None:
    cv2.rectangle(frame, (x, y), (x + w, y + h), (0, 0, 255), 1)
    cv2.putText(frame, f"{(score*100):.2f}%", (x, y - 10),
                font, 0.4, (255, 0, 0), 1)


def take_the_best_score(face: np.ndarray):
    max_score: float = 0
    max_coord: tuple = (0, 0)
    for x, y, score in face[:, [0, 1, -1]]:
        if score > max_score:
            max_score = score
            max_coord = (x, y)
    return max_coord


def clean_exit() -> None:
    cv2.destroyAllWindows()


if __name__ == "__main__":
    run_function = True
    font = cv2.FONT_HERSHEY_SIMPLEX
    picam2 = Picamera2()
    detector = init(picam2)
    try:
        image_processing(detector, picam2)
    except ErrorWithFaceDetection:
        print("An error are occured.")
        clean_exit()
    finally:
        print("The program is to close properly.")
