"""import time
from adafruit_servokit import ServoKit
import sys
import math
import random

m_max_deg = 180
m_min_deg = 0
m_reset = [97,80]
const_var.m_deg_actuel = []
nb_moteur = 2
test = 0
kit = ServoKit(channels = 16)"""

import const_var
#import ft_camera

def mono_calibrage(mX,v_reset):
	if len(const_var.m_deg_actuel) == const_var.nb_moteur:
		if v_reset == const_var.m_deg_actuel[mX]:
			return
	if (v_reset >= const_var.m_min_deg and v_reset <= const_var.m_max_deg):
		const_var.kit.servo[mX].angle = v_reset
		const_var.m_deg_actuel.append(v_reset)
		print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Le moteur {mX} a bien été calibrer")
	else :
		print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Warning : la rotation demander dépassé les limites physiques des moteur utiliser.")
		return
	const_var.time.sleep(0.1)

def multi_calibrage():
	i = 0
	if const_var.m_deg_actuel == const_var.m_reset:
		return
	print("-"*30)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Calibrage des moteurs")
	while i < const_var.nb_moteur:
		mono_calibrage(i,const_var.m_reset[i])
		i += 1

def verification():
	global m_deg_actuel
	print("-"*30)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Sstème] Début des vérifications...")
	if len(const_var.m_deg_actuel) != const_var.nb_moteur:
		multi_calibrage()
		const_var.m_deg_actuel = const_var.m_reset
	else:
		print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] vérification négative. Tout va bien.")

def add_rotation(mX,deg,m_deg_actuel):
	verification()
	count = 0
	step = 2
	start = const_var.m_deg_actuel[mX]
	if ((const_var.m_deg_actuel[mX] + deg) > const_var.m_max_deg):
		print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Warning : la rotation demander dépassé les limites physiques des moteurs utiliser.")
		return
	print("-"*30)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Rotation positive en cours...")
	while count < deg:
		if const_var.m_deg_actuel[mX] + step > const_var.m_max_deg:
			return
		
		progress = count / step
		smooth = (1 - const_var.math.cos(progress * const_var.math.pi)) / 2
		angle = start + deg * smooth

		const_var.kit.servo[mX].angle = const_var.m_deg_actuel[mX] + step
		const_var.m_deg_actuel[mX] += step
		count += step
		const_var.time.sleep(0.005)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] {deg} deg ont bien été ajouter au {const_var.m_deg_actuel[mX] - deg} deg déjà  présent ({const_var.m_deg_actuel[mX]} deg actuellement) du moteur {mX}.")

def remove_rotation(mX,deg,m_deg_actuel):
	verification()
	count = 0
	step = 2
	start = const_var.m_deg_actuel[mX]
	if ((const_var.m_deg_actuel[mX] - deg) < const_var.m_min_deg):
		print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Warning : la rotation demander dépassé les limites physiques des moteurs utiliser.")
		return
	print("-"*30)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] Rotation négative en cours...")
	while count < deg:
		if const_var.m_deg_actuel[mX] - step < const_var.m_min_deg:
			return
		
		progress = count / step
		smooth = (1 - const_var.math.cos(progress * const_var.math.pi)) / 2
		angle = start + deg * smooth

		const_var.kit.servo[mX].angle = const_var.m_deg_actuel[mX] - step
		const_var.m_deg_actuel[mX] -= step
		count += step
		const_var.time.sleep(0.005)
	print(f"[{const_var.time.strftime("%H:%M:%S")}][Système] {deg} deg ont bien été retiré au {const_var.m_deg_actuel[mX] + deg} deg déjà  présent ({const_var.m_deg_actuel[mX]} deg actuellement) du moteur {mX}.")

def ft_test(test, nb_moteur, m_min_deg, m_max_deg, m_reset):
	if test == 1 or test == 4:
		for m in range(nb_moteur):
			print("-"*30)
			print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Moteur {m} : calibration à {m_reset[m]} deg\033[0m")
			const_var.kit.servo[m].angle = m_reset[m]
			const_var.time.sleep(0.5)

			for jump in [1, 2, 5, 10]:
				print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Moteur {m} : pas = {jump} deg\033[0m")

				angle = m_min_deg
				while angle < m_max_deg:
					const_var.kit.servo[m].angle = angle
					angle += jump
					if angle > m_max_deg:
						angle = m_max_deg
					const_var.time.sleep(0.1)

				const_var.time.sleep(1)
				angle = m_max_deg
				while angle > m_min_deg:
					const_var.kit.servo[m].angle = angle
					angle -= jump
					if angle < m_min_deg:
						angle = m_min_deg
					const_var.time.sleep(0.1)

			const_var.kit.servo[m].angle = m_reset[m]
			const_var.time.sleep(5)

		print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Tous les moteurs ont été testé !\033[0m")

	if test == 2 or test == 4:
		amplitude_x = m_max_deg - m_min_deg
		amplitude_y = amplitude_x / 2

		circular_motion(10,0.5,180,90)
		const_var.time.sleep(5)

	if test == 3 or test == 4:
		random_pos(10)
		const_var.time.sleep(5)

def circular_motion(duration, freq, max_angle_x, max_angle_y):
	print("-"*30)
	print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Début du test de mouvement circulaire...\033[0m")
	start = const_var.time.time()
	while const_var.time.time() - start < duration:
		t = const_var.time.time() - start
		x = (max_angle_x / 2) * (1 + const_var.math.sin(2 * const_var.math.pi * freq * t))
		y = (max_angle_y / 2) * (1 + const_var.math.cos(2 * const_var.math.pi * freq * t))

		const_var.kit.servo[0].angle = x
		const_var.kit.servo[1].angle = y

		const_var.time.sleep(0.02)

	const_var.kit.servo[0].angle = max_angle_x / 2
	const_var.kit.servo[1].angle = max_angle_y / 2
	print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Mouvement circulaire terminé.\033[0m")

def random_pos(duration):
	print("-"*30)
	print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Début du test de mouvement aléatoire...\033[0m")
	m = 0
	start = const_var.time.time()
	while const_var.time.time() - start < duration:
		m = 0 
		while m != const_var.nb_moteur:
			v1 = const_var.random.randint(0,180)
			const_var.kit.servo[m].angle = v1
			m += 1
			const_var.time.sleep(0.1)
		const_var.time.sleep(0.5)
	print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Mouvement aléatoire terminé.\033[0m")

def space():
	for i in range(3):
		print("\t")

space()


