# Le contrôleur : de l'écart en pixels au mouvement des servos

Ce document explique comment le programme décide **de combien tourner le
bras** à chaque image (`src/control/controller.{hpp,cpp}`) : la boucle
fermée, P/I/D, le rôle de `dt`, et les compléments (lissage, zone morte,
limite de vitesse, retour au centre).

---

## 0. Lexique

| Terme | Ce que c'est concrètement |
|---|---|
| **Écart** (*erreur*) | La distance entre là où on est et là où on veut être. Ici : centre du visage − centre de l'image. Le but du contrôleur : le ramener à 0. |
| **Consigne** | La valeur visée. Ici : écart = 0 (visage au centre). |
| **Boucle fermée** | Le résultat de chaque action est re-mesuré et influence l'action suivante (contraire : boucle ouverte, on agit « à l'aveugle »). |
| **Gain** (Kp) | Le réglage d'agressivité : combien on corrige pour un écart donné. |
| **Oscillation** | Le bras dépasse la cible, revient, redépasse… (≠ oscillateur du PCA9685, voir `pca9685.md`). |
| **`dt`** | Le temps écoulé depuis l'image précédente, en secondes (~0,031 s à 32 fps). |
| **Champ de vision** (FOV) | L'angle total que voit la caméra : ~53,5° en largeur, ~41,4° en hauteur pour l'OV5647. |
| **Retard** (latence) | Le temps entre l'instant où l'image est prise et l'instant où le servo a fini de bouger en réaction (~70 ms). |
| **Lissage** (filtre passe-bas) | Une moyenne glissante qui gomme les petites variations rapides (le tremblement du cadre). |
| **Constante de temps** (τ, « tau ») | Le temps de réaction d'un filtre : il rattrape ~63 % d'un changement en τ secondes. |
| **Zone morte** | Une plage d'écart trop petite pour qu'on réagisse. |
| **Saturation** | Limiter une valeur à un maximum (vitesse max, angle max). |
| **Pas** | La petite rotation appliquée pour **cette** image : `moveBy(pas)`. |

---

## 1. Le problème : une boucle fermée

À chaque image, on mesure l'écart :

```
 ┌───────────────────────────┐
 │             +      ●      │   + = centre de l'image (160, 120)
 │             ◄──────►      │   ● = centre du visage  (200, 120)
 │             écart = +40 px│
 └───────────────────────────┘
```

Comme la caméra est **sur** le bras, chaque mouvement change l'écart de
l'image suivante :

```
   ┌──▶ caméra ──▶ détecteur ──▶ écart ──▶ CONTRÔLEUR ──▶ servos ──┐
   │                                                                │
   └──────────── le bras bouge, la caméra aussi, l'écart change ◀───┘
```

C'est pour ça que la commande est **incrémentale** : on ne calcule pas
« l'angle absolu où il faut être », mais « de combien tourner encore »,
image après image, jusqu'à ce que l'écart soit nul.

---

## 2. De pixels à degrés

Le servo parle en degrés, la caméra en pixels. Le facteur de conversion
vient du **champ de vision** :

```
         ╲      53,5°      ╱
          ╲               ╱        320 pixels se partagent 53,5° :
           ╲             ╱         53,5 / 320 ≈ 0,167 °/px  (horizontal)
            ╲           ╱          41,4 / 240 ≈ 0,173 °/px  (vertical)
             ╲         ╱
              ╲  cam  ╱
```

Exemple : +40 px × 0,167 ≈ **+6,7°**. Il faudrait tourner le pan de 6,7°
vers la droite pour centrer le visage.

**Cette conversion ne dépend pas de la distance** : un visage proche ou
lointain, décalé de 40 px, est toujours à 6,7° de l'axe de la caméra. C'est
pourquoi on a **supprimé** le « gain qui baisse quand le visage est gros » de
l'ancienne version : il n'a plus de raison d'être une fois qu'on raisonne en
degrés.

(C'est une approximation linéaire : en toute rigueur, la relation passe par
une tangente, mais l'erreur est faible sur 53° et la boucle fermée corrige de
toute façon.)

**Les signes** : en image, **x va vers la droite** et **y va vers le bas**.
Nos servos : pan positif = droite, tilt positif = **haut**. Donc :

```
 pas pan  ∝ + écart x      (visage à droite → tourner à droite)
 pas tilt ∝ − écart y      (visage en bas, y > 0 → tilt négatif = descendre)
```

---

## 3. P, I, D : trois façons de réagir

Un **PID** additionne trois réactions à l'écart. Analogie : garder une
voiture au milieu de sa voie.

### P — Proportionnel : « plus je suis loin, plus je corrige fort »

On tourne le volant proportionnellement à l'écart :

```
 vitesse de rotation = Kp × écart
```

```
 Kp trop faible          Kp bien réglé           Kp trop fort
 (mou, lent)             (rapide, sans dépasser) (oscille)

 écart                   écart                   écart
  │╲                      │╲                      │╲    ╱╲
  │ ╲                     │ ╲                     │ ╲  ╱  ╲  ╱‾╲
  │  ╲___                 │  ╲                    │──╲╱────╲╱───── 0
  │      ‾‾‾‾‾───── 0     │   ╲____________ 0     │
  └──────────── temps     └──────────── temps     └──────────── temps
```

### I — Intégral : « ça fait longtemps que je suis à côté, je corrige plus »

On **cumule** l'écart au fil du temps. Si un petit écart persiste, le cumul
grossit et pousse de plus en plus fort.

- Utile pour suivre quelqu'un qui **marche régulièrement** : le P seul reste
  toujours un peu en retard, l'I rattraperait ce retard.
- Risque : l'**emballement** (*windup*). Si le servo est en butée, l'écart ne
  peut pas diminuer, le cumul grossit sans fin, et quand la personne revient,
  le bras dépasse largement la cible.

### D — Dérivé : « l'écart diminue vite, je freine avant d'arriver »

On réagit à la **vitesse de variation** de l'écart. Ça amortit les
oscillations, comme un amortisseur de voiture.

- Risque : il amplifie le **bruit**. Le cadre de YuNet tremble de 1 à 2 px
  d'une image à l'autre ; le D verrait ces petits sauts comme des variations
  très rapides et donnerait des à-coups.

### Notre choix : P seul

Simple, prévisible, suffisant pour commencer. On ajoutera un D seulement si
on observe des oscillations, et un I seulement si le suivi d'une personne en
mouvement est trop en retard.

---

## 4. Pourquoi `dt` est indispensable

L'ancienne version appliquait une correction fixe **par image** :

```
 à 30 fps : 30 corrections par seconde
 à 60 fps : 60 corrections par seconde  → 2× plus agressif !
```

Le comportement changeait donc avec la lumière (rappel : 32 fps dans le noir,
jusqu'à ~58 fps en pleine lumière). Le bras pouvait se mettre à osciller
juste parce qu'on avait allumé la lampe.

La nouvelle version calcule une **vitesse** (en °/s), puis la multiplie par
`dt` :

```
 pas = Kp × écart_en_degrés × dt
```

```
 30 fps :  ██ ██ ██ ██ ██ ██        pas moyens, peu nombreux
 60 fps :  █ █ █ █ █ █ █ █ █ █ █ █  pas 2× plus petits, 2× plus nombreux
           └────── 1 seconde ─────┘
           → même mouvement total par seconde
```

### Exemple chiffré

Kp = 3 /s, écart = 6,7°, dt = 1/32 s :

```
 pas = 3 × 6,7 × 0,031 ≈ 0,63°
```

À l'image suivante, l'écart est un peu plus petit, donc le pas aussi, et
ainsi de suite : le bras **ralentit en approchant**, sans à-coup.

### Comprendre Kp = 3 /s

`1 / Kp` ≈ le temps pour rattraper **63 %** de l'écart restant :

```
 1/3 s  → 63 % rattrapé
 2/3 s  → 86 %
 1 s    → 95 %
```

### La limite : le retard

L'image a toujours **~70 ms de retard** (capture + 24 ms de détection +
temps de déplacement du servo). Le bras réagit donc à une situation déjà
passée. Si Kp est trop grand, il corrige « dans le passé », dépasse la
cible, et oscille. Règle pratique :

```
 Kp × retard < ~0,3   →   Kp < 0,3 / 0,07 ≈ 4 /s
```

D'où Kp = 3 /s au départ, avec un peu de marge. **Cette règle s'est révélée
trop prudente** : voir §10.

### Le garde-fou sur `dt`

Si une image arrive très en retard (un « hoquet » d'une seconde), `dt`
serait énorme et donnerait un seul grand saut. Le contrôleur plafonne donc
`dt` à **0,1 s** (`kMaxDtS`) : il fait comme si seulement 0,1 s s'était
écoulée.

---

## 5. La chaîne complète

```
 écart (px)
   │  × degrés par pixel, signe inversé pour le tilt
   ▼
 écart (°)
   │  lissage (τ = 0,1 s)
   ▼
 écart lissé (°)
   │  zone morte douce (1,5°)
   ▼
 écart utile (°)
   │  × Kp (3 /s)
   ▼
 vitesse (°/s)
   │  limite ±90 °/s
   ▼
 vitesse limitée (°/s)
   │  × dt
   ▼
 pas (°)  ──▶  Servo::moveBy(pas)  (qui borne encore aux limites mécaniques)
```

Chaque axe (pan, tilt) suit cette chaîne indépendamment.

### Le lissage (filtre passe-bas exponentiel)

À chaque image, l'écart lissé fait **une partie du chemin** vers la nouvelle
mesure :

```
 lissé ← lissé + α × (mesure − lissé)        avec   α = 1 − e^(−dt / τ)
```

- α entre 0 et 1 : la fraction du chemin parcourue à cette image ;
- `dt` petit (60 fps) → α petit ; `dt` grand (30 fps) → α plus grand. Le
  lissage est donc **le même par seconde**, quel que soit le nombre d'images.
  C'est la même idée que `pas = vitesse × dt`, appliquée au filtre.
- τ = 0,1 s, à 32 fps : α ≈ 0,27. Chaque mesure ne compte que pour 27 %, ce
  qui gomme le tremblement du cadre.

```
 mesure brute :   ╱╲╱‾╲╱╲_╱‾╲╱‾╲      (le cadre tremble)
 écart lissé  :   ‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾      (courbe calme)
```

Le prix : un peu de **retard en plus**. τ trop grand → le bras réagit
mollement et en retard (risque d'oscillation, cf. §4).

Quand le visage est perdu, le lissage est **remis à zéro** : la première
mesure après le retour est prise telle quelle, au lieu d'être mélangée à une
vieille valeur qui n'a plus de sens.

### La zone morte douce

Sans zone morte, le bras « frétille » sans fin autour du centre à cause du
tremblement du cadre. Avec une zone morte **dure** (on coupe net), il y a un
saut brutal au passage du seuil. Avec une zone morte **douce**, on retire la
zone à l'écart :

```
 zone dure                          zone douce (la nôtre)
 sortie                             sortie
   │      ╱                           │        ╱
   │     ╱                            │       ╱
   │    │  ← saut de 1,5°             │      ╱   ← démarre de 0, sans saut
 ──┼────┘────── écart               ──┼─────╱────── écart
   │  1,5°                            │  1,5°
```

**Conséquence normale** : le bras s'arrête dès que l'écart passe sous
1,5° (~9 px). Le visage n'est donc pas parfaitement au centre, mais à
**moins de 1,5°** du centre. C'est le prix de la stabilité. On peut réduire
la zone si c'est gênant.

### La limite de vitesse

Si le visage apparaît au bord de l'image (écart ~27°), le P demanderait
3 × 27 ≈ 80 °/s. La limite de **90 °/s** empêche des mouvements plus brusques
si on augmente Kp plus tard. Les limites d'**angle** (butées mécaniques), elles,
restent gérées par `Servo`.

---

## 6. Quand le visage est perdu

```
 visage vu ── perdu ─────────────────────── 3 s ──────────────────────▶
              │                              │
              │ immobile                     │ retour doux au centre
              │ (la personne a peut-être     │ (20 °/s, jusqu'à 0°)
              │  juste cligné / tourné la    │
              │  tête)                       │
```

Deux délais différents, à ne pas confondre :

| Délai | Qui | Effet |
|---|---|---|
| 0,5 s | `FaceTracker` (`forgetAfter`) | oublie **quelle personne** il suivait |
| 3 s | `Controller` (`returnHomeAfterS`) | ramène le **bras** au centre |

Pour le retour au centre, le contrôleur a besoin de savoir où sont les
servos : c'est pour ça que `update()` reçoit les angles actuels (`current`).

---

## 7. Le code

### Un contrôleur « pur calcul »

```cpp
PanTilt update(std::optional<cv::Point2f> faceCenter, double dtS, PanTilt current);
```

- **Entrée** : le centre du visage suivi (ou rien), `dt`, les angles actuels.
- **Sortie** : le pas à appliquer sur chaque axe, par exemple `{+0.63, -0.2}`.
- Il **ne touche jamais aux servos** : c'est la boucle principale qui fait
  `pan.moveBy(step.panDeg)`.

Avantages :
- testable sans matériel (on lui donne des chiffres, on regarde les chiffres) ;
- possible de faire un mode « à blanc » qui affiche les commandes sans bouger ;
- le contrôleur ne dépend pas de `bigbrother_hardware`. Il a sa propre
  bibliothèque CMake, `bigbrother_control`, qui ne dépend que d'OpenCV
  (pour `cv::Point2f` et `cv::Size`).

### Détails C++

- **`PanTilt`** : une petite `struct` de deux `double`, utilisée à la fois
  pour les angles actuels et pour les pas. `return {};` renvoie un `PanTilt`
  à zéro (« ne bouge pas »).
- **`std::optional<PanTilt> smoothedError_`** : vide = « pas d'historique »
  (première image, ou visage perdu). Évite un `bool` séparé qui pourrait se
  désynchroniser.
- **La lambda `axisStep`** : la même suite d'opérations (zone morte, Kp,
  limite, × dt) pour les deux axes, écrite une seule fois. `[&]` signifie
  qu'elle a accès, par référence, aux variables autour (`config_`, `dtS`).
- **`std::clamp(v, min, max)`** : borne une valeur ; utilisé pour la limite
  de vitesse et pour le retour au centre (« avancer vers 0, d'au plus
  `maxStep` »).
- **`std::exp`** : l'exponentielle, pour calculer α.
- La validation dans le constructeur refuse les réglages absurdes (FOV nul,
  gain négatif…) avec `std::invalid_argument`, comme les autres modules.

---

## 8. Simulation de vérification

Une simulation jetable (hors du dépôt) place un visage **immobile** à 10° à
droite et 5° en haut, et fait tourner le contrôleur à 30 puis 60 fps :

```
 fps 30: t=0.23 pan=5.04 | t=0.47 pan=7.46 | t=0.70 pan=8.28 | t=0.93 pan=8.48 | ... pan=8.51
 fps 60: t=0.25 pan=5.28 | t=0.50 pan=7.64 | t=0.75 pan=8.34 | t=1.00 pan=8.50 | ... pan=8.51
```

- **30 et 60 fps donnent la même trajectoire** : c'est l'effet de `dt`.
- Le bras s'arrête à **8,5°** (et non 10°) : c'est la **zone morte** de 1,5°.
- Visage perdu : immobile pendant 3 s, puis retour au centre (8,5° à
  20 °/s ≈ 0,4 s).

---

## 9. Les réglages (`ControllerConfig`)

| Réglage | Valeur | Effet si on l'augmente |
|---|---|---|
| `horizontalFovDeg` / `verticalFovDeg` | 53,5 / 41,4 | convertit plus de degrés par pixel (à mesurer si le suivi est imprécis) |
| `gainPerSecond` (Kp) | 6 /s (au départ 3) | suit mieux une cible qui bouge, mais dépasse plus la cible |
| `smoothingTimeS` (τ) | 0,04 s (au départ 0,1) | plus calme, mais plus en retard, et dépassements plus forts |
| `deadZoneDeg` | 1° (au départ 1,5) | plus stable, mais centrage moins précis |
| `maxSpeedDegPerS` | 90 °/s | mouvements plus brusques autorisés |
| `returnHomeAfterS` | 3 s | attend plus longtemps avant de revenir au centre |
| `returnHomeSpeedDegPerS` | 20 °/s | retour au centre plus rapide |

Ils iront dans le fichier TOML.

---

## 10. Premier essai sur le vrai bras : « beaucoup trop mou »

Les valeurs du départ (Kp = 3, τ = 0,1 s, zone morte 1,5°) étaient trop
prudentes. Une simulation **avec retard** (l'image montre la position du bras
d'il y a 2 images) explique pourquoi.

### Le P seul traîne derrière une cible qui bouge

Pour un visage qui se déplace à vitesse constante, le bras finit par aller à
la même vitesse, mais **avec un retard constant** :

```
 retard ≈ vitesse du visage / Kp   (+ la zone morte)
```

Logique : pour tourner à 20 °/s, le P a besoin d'un écart de 20 / Kp degrés.
Sans écart, pas de mouvement.

```
 visage à 20 °/s :   Kp = 3, τ = 0,1  →  6,3° de retard (38 px)
                     Kp = 6, τ = 0,04 →  2,5° de retard (15 px)
                     Kp = 8, τ = 0,04 →  1,6° de retard (10 px)
```

C'est ce « bras qui traîne » qui donne l'impression de mollesse.

### Mais trop de Kp fait dépasser la cible

Saut brusque de 15° (visage qui apparaît sur le côté) :

```
 Kp = 3, τ = 0,1   →  dépasse de 0,7°
 Kp = 6, τ = 0,1   →  dépasse de 4,9°    ← le lissage aggrave tout
 Kp = 6, τ = 0,04  →  dépasse de 1,9°
 Kp = 8, τ = 0,04  →  dépasse de 3,6°
```

Le **lissage est lui-même un retard** : avec τ = 0,1 s, il en ajoute plus que
la caméra et la détection réunies. En le réduisant à 0,04 s, on peut monter
Kp sans trop dépasser.

### Pourquoi la règle « Kp × retard < 0,3 » était trop prudente

Elle vise un bras qui ne dépasse **jamais**. En acceptant un petit
dépassement, la limite d'oscillation réelle est bien plus haute (plusieurs
dizaines de /s pour ~70 ms de retard). Le vrai compromis est donc :

```
 Kp faible : traîne derrière une cible en mouvement
 Kp fort   : dépasse la cible sur un mouvement brusque, puis oscille
```

### Nouveaux réglages

**Kp = 6 /s, τ = 0,04 s, zone morte 1°** : environ 2,5× moins de retard,
pour un dépassement modéré. Si c'est encore mou, essayer Kp = 8. Si le bras
traîne toujours sur une personne qui marche alors qu'un Kp plus fort le fait
osciller, c'est le moment d'ajouter un terme **I** (§3), qui sert
exactement à rattraper ce retard constant.
