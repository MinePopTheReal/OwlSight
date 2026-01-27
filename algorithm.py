from picamera2 import Picamera2
import config

def 

def image_processing()
	while stop_function:
		faces = []
		frame = picam2.capture_array()
		frame = cv2.cvtColor(frame, cv2.COLOR_RGBA2BGR)
		success, faces = detector.detect(frame)
		if faces is not None:
			for (x, y, w, h, score) in faces[:,[0,1,2,3,-1]]:
				#print(f"x: {x:.2f}, y: {y:.2f}\n")
				# cam2moteur(round(x+(w/2),2),round(y+(h/2),2))
				cv2.putText(frame, f"y: {int(y)}, x:{int(x)}, {score*100:.2f}%", (int(x), int(y) - 10), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (255, 0, 0), 1)
				cv2.rectangle(frame, (int(x), int(y)), (int(x + w), int(y + h)), (255, 0, 0), 1)
				cv2.circle(frame, (int(x+(w/2)), int(y+(h/2))), radius=3, color=(0, 0, 255), thickness=-1)
		# else:
		# 	if m_deg_actuel[0] + step > m_max_deg:
		# 		ft_moteur.remove_rotation(0,m_deg_actuel[0],m_deg_actuel)
		# 		ft_moteur.add_rotation(1,step,m_deg_actuel)
		# 	if m_deg_actuel[1] + step > m_max_deg:
		# 		ft_moteur.remove_rotation(1,m_deg_actuel[1],m_deg_actuel)
		# 	ft_moteur.add_rotation(0,step,m_deg_actuel)

		cv2.imshow("OpenCV",frame)
		if cv2.waitKey(1) & 0xFF == ord('q'):
			stop_function = False

	cv2.destroyAllWindows()

# Camera setup
picam2 = Picamera2()
video_config = picam2.create_video_configuration(
    main={"size": (config.v_width, config.v_height)},
    controls={"FrameRate": 40})
picam2.configure(video_config)
