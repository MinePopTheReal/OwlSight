from picamera2 import Picamera2
import cv2
import time
import threading
from adafruit_servokit import ServoKit
import cvzone

#Servo setup
kit = ServoKit(channels = 16)

#Camera setup
picam2 = Picamera2()
video_config = picam2.create_video_configuration(
    main={"size": (320,240)},
    controls={"FrameRate": 60}
)
picam2.configure(video_config)
picam2.start()

detector = cv2.FaceDetectorYN.create(model = "face_detection_yunet_2023mar_int8bq.onnx",
				config="",
				input_size=(320,240),
				score_threshold=0.75,
				nms_threshold=0.3,
				top_k=1)

stop_function = True
time.sleep(1)

def image_processing():
	frame_nb = 0
	faces = []
	global stop_function
	while stop_function:
		frame = picam2.capture_array()
		frame = cv2.cvtColor(frame, cv2.COLOR_RGBA2BGR)
		if frame_nb % 10 == 0:
			success, faces = detector.detect(frame)
			if faces is not None:
				for (x, y, w, h, score) in faces[:,[0,1,2,3,-1]]:
					print(f"x: {x:.2f}, y: {y:.2f}\n")
					cv2.putText(frame, f"y: {int(y)}, x:{int(x)}, {score*100:.2f}%", (int(x), int(y) - 10), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (255, 0, 0), 1)
					cv2.rectangle(frame, (int(x), int(y)), (int(x + w), int(y + h)), (255, 0, 0), 1)
					cv2.circle(frame, (int(x+(w/2)), int(y+(h/2))), radius=3, color=(0, 0, 255), thickness=-1)

		cv2.imshow("OpenCV", cv2.cvtColor(frame, cv2.COLOR_RGB2BGR))
		if cv2.waitKey(1) & 0xFF == ord('q'):
			stop_function = False

	cv2.destroyAllWindows()
try:
	kit.servo[0].angle = 180
	kit.servo[1].angle = 70
	t = threading.Thread(target = image_processing)
	t.start()
	t.join()

finally:
	cv2.destroyAllWindows()
	picam2.stop()
