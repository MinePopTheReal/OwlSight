import motor_manager
import time


def ft_test(test, nb_moteur, m_min_deg, m_max_deg, m_reset):
    if test == 1 or test == 4:
        for m in range(nb_moteur):
            print("-"*30)
            print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Moteur {m} : calibration à {m_reset[m]} deg\033[0m")
            const_var.kit.servo[m].angle = m_reset[m]
            time.sleep(0.5)

            for jump in [1, 2, 5, 10]:
                print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Moteur {m} : pas = {jump} deg\033[0m")

                angle = m_min_deg
                while angle < m_max_deg:
                    const_var.kit.servo[m].angle = angle
                    angle += jump
                    if angle > m_max_deg:
                        angle = m_max_deg
                    time.sleep(0.1)

                time.sleep(1)
                angle = m_max_deg
                while angle > m_min_deg:
                    const_var.kit.servo[m].angle = angle
                    angle -= jump
                    if angle < m_min_deg:
                        angle = m_min_deg
                    time.sleep(0.1)

            const_var.kit.servo[m].angle = m_reset[m]
            time.sleep(5)

        print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Tous les moteurs ont été testé !\033[0m")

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
    print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Début du test de mouvement circulaire...\033[0m")
    start = const_var.time.time()
    while const_var.time.time() - start < duration:
        t = const_var.time.time() - start
        x = (max_angle_x / 2) * (1 + const_var.math.sin(2 * const_var.math.pi * freq * t))
        y = (max_angle_y / 2) * (1 + const_var.math.cos(2 * const_var.math.pi * freq * t))

        const_var.kit.servo[0].angle = x
        const_var.kit.servo[1].angle = y

        time.sleep(0.02)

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
            time.sleep(0.1)
        const_var.time.sleep(0.5)
    print(f"\033[34m[{const_var.time.strftime("%H:%M:%S")}][Système][Test] Mouvement aléatoire terminé.\033[0m")