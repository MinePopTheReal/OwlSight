"""from picamera2 import Picamera2
import const_var.cv2
import const_var.time
import const_var.threading
from adafruit_servokit import ServoKit
import ft_moteur

#Variable & constante
const_var. = 320
const_var.h_cam = 240
stop_function = True

#Servo setup
kit = ServoKit(channels = 16)

#Camera setup
const_var.picam2 = Picamera2()
video_config = const_var.picam2.create_video_configuration(
    main={"size": (const_var.,const_var.h_cam)},
    controls={"FrameRate": 60})
const_var.picam2.configure(video_config)

#const_var.cv2 const_var.detector setup
const_var.detector = const_var.cv2.Faceconst_var.DetectorYN.create(model = "/home/pi/Documents/face_detection_yunet_2023mar_int8bq.onnx",
				config="",
				input_size=(const_var.,const_var.h_cam),
				score_threshold=0.75,
				nms_threshold=0.3,
				top_k=1)
"""
import const_var
import ft_moteur

#Début du script
def cam2moteur(mid_face_x, mid_face_y):
	mid_cam_x = const_var.w_cam/2
	mid_cam_y = const_var.h_cam/2
	sensibilite_x = 0.15
	sensibilite_y = 0.15


	coef_c2m_x = 180/const_var.w_cam
	coef_c2m_y = 180/const_var.h_cam

	diff_x = abs(mid_cam_x - mid_face_x)
	diff_y = abs(mid_cam_y - mid_face_y)

	if mid_face_x < mid_cam_x and diff_x > 15:
		#moteur vers la gauche
		ft_moteur.add_rotation(0,diff_x*coef_c2m_x*sensibilite_x,const_var.m_deg_actuel)
	elif mid_face_x > mid_cam_x and diff_x > 15:
		#vers la droite
		ft_moteur.remove_rotation(0,diff_x*coef_c2m_x*sensibilite_x,const_var.m_deg_actuel)
	if mid_face_y > mid_cam_y and diff_y > 15:
		#vers le bas
		ft_moteur.add_rotation(1,diff_y*coef_c2m_y*sensibilite_y,const_var.m_deg_actuel)
	elif mid_face_y < mid_cam_y and diff_y > 15:
		#vers le haut
		ft_moteur.remove_rotation(1,diff_y*coef_c2m_y*sensibilite_y,const_var.m_deg_actuel)

def image_processing():
	stop_function = True
	while stop_function:
		frame = const_var.picam2.capture_array()
		frame = const_var.cv2.cvtColor(frame, const_var.cv2.COLOR_RGBA2BGR)
		success, faces = const_var.detector.detect(frame)
		if faces is not None:
			for (x, y, w, h, score) in faces[:,[0,1,2,3,-1]]:
				#print(f"x: {x:.2f}, y: {y:.2f}\n")
				cam2moteur(round(x+(w/2),2),round(y+(h/2),2))
				const_var.cv2.putText(frame, f"y: {int(y)}, x:{int(x)}, {score*100:.2f}%", (int(x), int(y) - 10), const_var.cv2.FONT_HERSHEY_SIMPLEX, 0.4, (255, 0, 0), 1)
				const_var.cv2.rectangle(frame, (int(x), int(y)), (int(x + w), int(y + h)), (255, 0, 0), 1)
				const_var.cv2.circle(frame, (int(x+(w/2)), int(y+(h/2))), radius=3, color=(0, 0, 255), thickness=-1)

		const_var.cv2.imshow("OpenCV",frame)
		if const_var.cv2.waitKey(1) & 0xFF == ord('q'):
			stop_function = False

	const_var.cv2.destroyAllWindows()

def ft_run():
	const_var.picam2.start()
	const_var.time.sleep(0.5)

	ft_moteur.verification()

	t = const_var.threading.Thread(target = image_processing)
	t.start()
	t.join()

try:
	ft_moteur.ft_test(const_var.test, const_var.nb_moteur, const_var.m_min_deg, const_var.m_max_deg, const_var.m_reset)
	ft_run()

finally:
	print("-"*30)
	print(f"\033[33m[{const_var.time.strftime("%H:%M:%S")}][Système] Terminé\033[0m")
	ft_moteur.space()
	const_var.cv2.destroyAllWindows()
	const_var.picam2.stop()
