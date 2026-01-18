from picamera2 import Picamera2

#Camera setup
picam2 = Picamera2()
video_config = picam2.create_video_configuration(
    main={"size": (w_cam, h_cam)},
    controls={"FrameRate": 60})
picam2.configure(video_config)