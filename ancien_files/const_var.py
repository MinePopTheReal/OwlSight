#import
import cv2
import time
import math
import random
#import ft_moteur
#import ft_camera
import threading
from adafruit_servokit import ServoKit

#Variable & constante
w_cam = 320
h_cam = 240
m_max_deg = 180
m_min_deg = 0
m_reset = [97,80]
m_deg_actuel = []
nb_moteur = 2
test = 0

# Servo setup
kit = ServoKit(channels = 16)

# Camera setup
picam2 = Picamera2()
video_config = picam2.create_video_configuration(
    main={"size": (w_cam,h_cam)},
    controls={"FrameRate": 60})
picam2.configure(video_config)

# cv2 detector setup
detector = cv2.FaceDetectorYN.create(model = "/home/pi/Documents/model/face_detection_yunet_2023mar_int8bq.onnx",
                                     config="",
                                     input_size=(w_cam, h_cam),
                                     score_threshold=0.75,
                                     nms_threshold=0.3,
                                     top_k=1)
