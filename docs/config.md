# La configuration (TOML)

Tous les réglages du programme sont dans **`config/bigbrother.toml`**. On le
modifie, on enregistre, on relance : plus besoin de recompiler pour changer
Kp ou la calibration.

Code : `src/config/config.{hpp,cpp}`.

---

## 0. Lexique

| Terme | Ce que c'est concrètement |
|---|---|
| **TOML** | *Tom's Obvious Minimal Language* : un format de fichier texte fait pour être écrit et lu par des humains. |
| **Clé / valeur** | Une ligne `gain = 8.0` : la clé `gain` a la valeur `8.0`. |
| **Table** (section) | Un groupe de clés, ouvert par `[nom]`. Ici : `[camera]`, `[controller]`… |
| **Table imbriquée** | `[servos.pan]` = la table `pan` **à l'intérieur** de la table `servos`. |
| **Parser** (analyseur) | Le code qui lit le texte et le transforme en données utilisables. Ici : la bibliothèque **toml++**. |
| **Valeur par défaut** | La valeur écrite dans le code (dans les `struct ...Config`), utilisée si la clé est absente du fichier. |
| **Avertissement** (*warning*) | Un message affiché au démarrage, qui n'empêche pas le programme de tourner. |

---

## 1. La syntaxe TOML en 2 minutes

```toml
# Un commentaire : tout ce qui suit # est ignoré.

[controller]              # une table (section)
gain = 8.0                # un nombre décimal
threads = 4               # un nombre entier
inverted = true           # un booléen : true ou false (en minuscules)
model = "model/x.onnx"    # un texte : TOUJOURS entre guillemets
pca9685_address = 0x40    # un entier écrit en hexadécimal

[servos.pan]              # table "pan" dans la table "servos"
channel = 1
```

Pièges courants :
- un texte **sans guillemets** (`model = model/x.onnx`) est une erreur de
  syntaxe ;
- `True` ou `TRUE` ne sont pas acceptés, seulement `true` ;
- une même clé deux fois dans la même table est une erreur.

### Pourquoi TOML plutôt que JSON

```
 JSON                                   TOML
 {                                      [controller]
   "controller": {                      gain = 8.0   # Kp, en 1/s
     "gain": 8.0                        dead_zone_deg = 1.0
     "dead_zone_deg": 1.0
   }                                    ← commentaires possibles, pas de
 }                                        guillemets autour des clés, pas
 ← pas de commentaires possibles,         de virgules ni d'accolades
   une virgule oubliée = erreur
```

---

## 2. Le trajet des réglages

```
 config/bigbrother.toml
        │  toml++ : texte → arbre de valeurs
        ▼
 loadConfig()  ─── le SEUL code qui connaît le TOML
        │  remplit
        ▼
 AppConfig {                     ┌──▶ Camera(config.camera)
   hardware, pan, tilt,          ├──▶ FaceDetector(config.detector)
   camera, detector,      ───────┼──▶ FaceTracker(config.tracker)
   tracker, controller           ├──▶ Controller(config.controller, ...)
 }                               └──▶ Arm(config)  → Pca9685, Servo
```

- Le fichier est lu **une seule fois**, au démarrage. Le modifier pendant que
  le programme tourne ne change rien : il faut le relancer.
- Les modules (`Camera`, `Controller`…) **n'ont pas changé** : ils reçoivent
  toujours leur `struct ...Config`, et ne savent pas qu'elle vient d'un
  fichier. On pourrait remplacer TOML par autre chose sans les toucher.
- toml++ est lié en `PRIVATE` à la bibliothèque `bigbrother_config` : seul
  `config.cpp` l'inclut, comme libcamera pour `camera.cpp`.

---

## 3. Les règles de lecture

| Situation | Exemple | Ce qui se passe |
|---|---|---|
| Clé absente | `smoothing_s` supprimée | la **valeur par défaut du code** est utilisée |
| Calibration des servos absente | pas de `[servos.tilt]` | **erreur** : aucune valeur par défaut n'est sûre |
| Clé inconnue | `gian = 8.0` (faute de frappe) | **avertissement** avec le numéro de ligne, la clé est ignorée |
| Mauvais type | `gain = "rapide"` | **erreur** avec le numéro de ligne |
| Nombre non entier là où il faut un entier | `channel = 1.5` | **erreur** |
| Valeur absurde | `channel = 300`, `center_pulse_us = 2400` | **erreur**, même en `--dry-run` |
| Erreur de syntaxe | guillemet oublié | **erreur** avec ligne et colonne |
| Fichier introuvable | | **erreur** |

Exemples réels de messages :

```
Warning: config/bigbrother.toml:53: unknown key 'controller.gian' (ignored; typo?)
Error: config/bigbrother.toml:53: 'controller.gain' must be a number
Error: config/bigbrother.toml:42:9: Error while parsing value: could not determine value type
Error: config/bigbrother.toml: [servos.tilt]: servo: angle -53.4 deg gives a 2993 us pulse, outside the safe 500-2500 us range
```

**Pourquoi un avertissement, et pas rien du tout, pour une clé inconnue ?**
Sans message, `gian = 12.0` serait ignoré sans bruit : le programme
tournerait avec Kp = 6 (la valeur par défaut), et on chercherait longtemps
pourquoi le réglage « ne marche pas ». L'avertissement donne la ligne
exacte.

**Pourquoi un entier est accepté pour un décimal ?** `gain = 8` et
`gain = 8.0` donnent la même chose : toml++ convertit quand il n'y a **aucune
perte**. L'inverse (`channel = 1.5` → 1 ?) perdrait de l'information : c'est
refusé.

---

## 4. Le code

### `SectionReader` : lire une table en notant ce qui a été lu

```cpp
SectionReader& s = section(subTable(root, "controller", ...), "controller");
s.read("gain", c.gainPerSecond);        // optionnelle : garde la valeur par défaut si absente
s.require("channel", servo.channel);    // obligatoire : erreur si absente
```

- `read` et `require` sont des **templates** : une seule écriture du code
  pour tous les types (`double`, `int`, `bool`, `std::string`…). Le
  compilateur en fabrique une version par type utilisé.
- `if constexpr` choisit **à la compilation** la bonne conversion selon le
  type demandé. Pour un `bool` ou un texte, on utilise `value_exact` (aucune
  conversion : toml++ accepterait sinon `1` comme `true`).
- Chaque `read` ou `require` note la clé comme « connue ». À la fin,
  `collectUnknownKeys` parcourt la table et signale chaque clé qui n'a
  jamais été demandée : ce sont les fautes de frappe.

### Pourquoi un `std::deque` et pas un `std::vector`

On garde tous les `SectionReader` dans une liste, pour vérifier les clés
inconnues à la fin. Et on garde des **références** vers ses éléments
(`SectionReader& s = ...`).

```
 std::vector : un seul bloc de mémoire
 [A][B][C]  + ajout de D, plus de place → nouveau bloc, tout est DÉPLACÉ
 [A][B][C][D]   (ailleurs)       → une référence vers l'ancien A pointe dans le vide

 std::deque : plusieurs blocs
 [A][B][C] [D]  → A, B, C ne bougent jamais quand on ajoute à la fin
```

Une référence qui pointe vers une mémoire libérée (*dangling reference*) est
l'un des bugs les plus sournois du C++ : le programme peut marcher par
hasard, puis planter plus tard ailleurs.

### Une validation partagée : `validateServoConfig`

La vérification de la calibration (canal 0–15, impulsions dans 500–2500 µs,
course qui contient 0°) était dans le constructeur de `Servo`. Mais en
`--dry-run`, aucun `Servo` n'est créé : une calibration fausse n'aurait été
découverte qu'au premier vrai lancement. Elle est donc sortie dans une
fonction, appelée **à la fois** par `Servo` et par `loadConfig`.

---

## 5. Tous les réglages

### `[hardware]`

| Clé | Défaut | Rôle |
|---|---|---|
| `i2c_bus` | `"/dev/i2c-1"` | le bus I2C (voir `i2c.md`) |
| `pca9685_address` | `0x40` | l'adresse du PCA9685 (`i2cdetect -y 1`) |

### `[servos.pan]` et `[servos.tilt]` (obligatoires)

| Clé | Rôle |
|---|---|
| `channel` | canal du PCA9685 (0–15) |
| `center_pulse_us` | impulsion qui pointe la caméra droit devant |
| `inverted` | `true` si une impulsion plus longue tourne à gauche / vers le bas |
| `min_angle_deg`, `max_angle_deg` | limites de course (bornage silencieux) |
| `us_per_degree` | optionnel, défaut 2000/180 ≈ 11,1 |

Ces valeurs viennent de `./build/servo_calibrate <canal>`, qui affiche
maintenant directement le bloc TOML à coller (voir `pca9685.md` §11).

### `[camera]`, `[detector]`, `[tracker]`

| Clé | Défaut | Rôle |
|---|---|---|
| `camera.width`, `camera.height` | 320, 240 | taille des images (et entrée du détecteur) |
| `camera.min_fps`, `camera.max_fps` | 30, 60 | plage d'images par seconde (`camera.md` §9) |
| `detector.model` | `"model/face_detection_yunet_2023mar.onnx"` | chemin relatif au dossier d'où on lance |
| `detector.score_threshold` | 0,75 | confiance minimale (`face_detection.md` §3) |
| `detector.nms_threshold` | 0,3 | recouvrement des doublons |
| `detector.threads` | 4 | cœurs utilisés |
| `tracker.forget_after_ms` | 500 | durée de perte avant de choisir un autre visage |

### `[controller]` (le réglage du suivi, voir `control.md`)

| Clé | Défaut | Si on augmente |
|---|---|---|
| `gain` (Kp) | 6 (8 dans le fichier) | suit plus vite, mais dépasse plus la cible |
| `smoothing_s` | 0,04 | plus calme, mais plus en retard |
| `dead_zone_deg` | 1,0 | plus stable, centrage moins précis |
| `max_speed_deg_per_s` | 90 | mouvements brusques autorisés |
| `return_home_after_s` | 3 | attend plus avant de revenir au centre |
| `return_home_speed_deg_per_s` | 20 | revient plus vite |
| `horizontal_fov_deg`, `vertical_fov_deg` | 53,5 / 41,4 | convertit plus de degrés par pixel |

---

## 6. Régler le suivi : méthode conseillée

Changer **un seul réglage à la fois**, puis relancer :

```
 1. gain : monter par pas de 2 (8 → 10 → 12...) jusqu'à voir le bras
    DÉPASSER la cible sur un mouvement brusque, puis redescendre d'un pas.
 2. Si le bras tremble autour du centre : dead_zone_deg un peu plus grand,
    ou smoothing_s un peu plus grand (0,06).
 3. Si le bras traîne derrière une personne qui marche alors qu'un gain plus
    fort le fait osciller : c'est la limite du P seul → terme I (control.md §3).
```

```bash
nano config/bigbrother.toml      # ou ton éditeur
./build/bigbrother               # relancer
./build/bigbrother --dry-run     # vérifier un fichier sans faire bouger le bras
```
