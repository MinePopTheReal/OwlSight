import time
from adafruit_servokit import ServoKit
import sys
import math
import random

m_max_deg = 180
m_min_deg = 0
m_reset = [97,180]
m_deg_actuel = []
nb_moteur = 2
test = 4
kit = ServoKit(channels = 16)

def mono_calibrage(mX,v_reset):
	if len(m_deg_actuel) == nb_moteur:
		if v_reset == m_deg_actuel[mX]:
			return
	if (v_reset >= m_min_deg and v_reset <= m_max_deg):
		kit.servo[mX].angle = v_reset
		m_deg_actuel.append(v_reset)
		print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Le moteur {mX} a bien Ã©tÃ© calibrer")
	else :
		print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Warning : la rotation demander dÃ©passe les limites physiques des moteur utiliser.")
		sys.exit()
	time.sleep(0.5)

def multi_calibrage():
	i = 0
	if m_deg_actuel == m_reset:
		return
	print("-"*30)
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Calibrage des moteurs")
	while i < nb_moteur:
		mono_calibrage(i,m_reset[i])
		i += 1

def verification():
	global m_deg_actuel
	print("-"*30)
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] DÃ©but des vÃ©rifications...")
	if len(m_deg_actuel) != nb_moteur:
		multi_calibrage()
		m_deg_actuel = m_reset
	else:
		print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] VÃ©rifiaction nÃ©gative. Tout va bien.")

def add_rotation(mX,deg,m_deg_actuel):
	verification()
	if ((m_deg_actuel[mX] + deg) > m_max_deg):
		print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Warning : la rotation demander dÃ©passe les limites physiques des moteur utiliser.")
		sys.exit()
	print("-"*30)
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Rotation positive en cours...")
	kit.servo[mX].angle = m_deg_actuel[mX] + deg
	m_deg_actuel[mX] += deg
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] {deg} deg ont bien Ã©tÃ© ajoutÃ© au {m_deg_actuel[mX] - deg} deg dÃ©jÃ  prÃ©sent ({m_deg_actuel[mX]} deg actuellement) du moteur {mX}.")
	time.sleep(0.01)

def remove_rotation(mX,deg,m_deg_actuel):
	verification()
	if ((m_deg_actuel[mX] - deg) < m_min_deg):
		print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Warning : la rotation demander dÃ©passe les limites physiques des moteurs utiliser.")
		sys.exit()
	print("-"*30)
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] Rotation nÃ©gative en cours...")
	kit.servo[mX].angle = m_deg_actuel[mX] - deg
	m_deg_actuel[mX] -= deg
	print(f"[{time.strftime("%H:%M:%S")}][SystÃ¨me] {deg} deg ont bien Ã©tÃ© retirÃ© au {m_deg_actuel[mX] + deg} deg dÃ©jÃ  prÃ©sent ({m_deg_actuel[mX]} deg actuellement) du moteur {mX}.")
	time.sleep(0.01)

def ft_test(test, nb_moteur, m_min_deg, m_max_deg, m_reset):
	if test == 1 or test == 4:
		for m in range(nb_moteur):
			print("-"*30)
			print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] Moteur {m} : calibration Ã  {m_reset[m]}Â°\033[0m")
			kit.servo[m].angle = m_reset[m]
			time.sleep(0.5)

			for jump in [1, 2, 5, 10]:
				print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] Moteur {m} : pas = {jump}Â°\033[0m")

				angle = m_min_deg
				while angle < m_max_deg:
					kit.servo[m].angle = angle
					angle += jump
					if angle > m_max_deg:
						angle = m_max_deg
					time.sleep(0.1)

				time.sleep(1)
				angle = m_max_deg
				while angle > m_min_deg:
					kit.servo[m].angle = angle
					angle -= jump
					if angle < m_min_deg:
						angle = m_min_deg
					time.sleep(0.1)

			kit.servo[m].angle = m_reset[m]
			time.sleep(5)

		print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] Tous les moteurs ont Ã©tÃ© testÃ©s !\033[0m")

	if test == 2 or test == 4:
		amplitude_x = m_max_deg - m_min_deg
		amplitude_y = amplitude_x / 2

		circular_motion(10,0.5,180,90)
		time.sleep(5)

	if test == 3 or test == 4:
		random_pos(10)
		time.sleep(5)

def circular_motion(duration, freq, max_angle_x, max_angle_y):
	print("-"*30)
	print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] DÃ©but du test de mouvement circulaire...\033[0m")
	start = time.time()
	while time.time() - start < duration:
		t = time.time() - start
		x = (max_angle_x / 2) * (1 + math.sin(2 * math.pi * freq * t))
		y = (max_angle_y / 2) * (1 + math.cos(2 * math.pi * freq * t))

		kit.servo[0].angle = x
		kit.servo[1].angle = y

		time.sleep(0.02)

	kit.servo[0].angle = max_angle_x / 2
	kit.servo[1].angle = max_angle_y / 2
	print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] Mouvement circulaire terminÃ©.\033[0m")

def random_pos(duration):
	print("-"*30)
	print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] DÃ©but du test de mouvement alÃ©atoire...\033[0m")
	m = 0
	start = time.time()
	while time.time() - start < duration:
		m = 0 
		while m != nb_moteur:
			v1 = random.randint(0,180)
			kit.servo[m].angle = v1
			m += 1
			time.sleep(0.1)
		time.sleep(0.5)
	print(f"\033[34m[{time.strftime("%H:%M:%S")}][SystÃ¨me][Test] Mouvement alÃ©atoire terminÃ©.\033[0m")

def space():
	for i in range(3):
		print("\t")

space()
s = time.time()
ft_test(test, nb_moteur, m_min_deg, m_max_deg, m_reset)

multi_calibrage()
add_rotation(0,83,m_deg_actuel)
remove_rotation(1,100,m_deg_actuel)
multi_calibrage()

print("-"*30)
print(f"\033[33m[{time.strftime("%H:%M:%S")}][SystÃ¨me] TerminÃ©\033[0m")
space()
