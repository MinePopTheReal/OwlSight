# La boucle principale (`src/main.cpp`)

Ce document explique comment le programme `bigbrother` assemble les modules,
mesure le temps, s'arrête proprement sur Ctrl+C, et range toujours le bras.

---

## 0. Lexique

| Terme | Ce que c'est concrètement |
|---|---|
| **Signal** | Une notification envoyée par le noyau Linux à un processus, qui peut arriver **à n'importe quel moment**. Ctrl+C envoie `SIGINT`, `kill` envoie `SIGTERM`. |
| **Gestionnaire de signal** (*signal handler*) | La fonction que le noyau appelle à la place du comportement par défaut (« tuer le processus »). |
| **Async-signal-safe** | « Sûr en contexte de signal » : les rares opérations qu'on a le droit de faire dans un gestionnaire. |
| **Atomique** (`std::atomic`) | Une variable qu'on peut lire et écrire depuis plusieurs contextes sans risque de lecture « à moitié écrite ». |
| **`steady_clock`** | Un chronomètre qui ne fait qu'avancer, régulièrement. Pour mesurer des durées. |
| **Déroulement de pile** (*stack unwinding*) | Quand une exception remonte, C++ détruit un par un les objets locaux des fonctions qu'elle traverse (leurs destructeurs s'exécutent). |
| **Garde RAII** | Un objet dont le seul rôle est de faire une action dans son destructeur (ici : ranger le bras). |
| **Mode à blanc** (*dry run*) | Tout fonctionne, sauf l'action réelle : les servos ne bougent pas. |

---

## 1. Le trajet d'une image dans la boucle

```
 while (!gStopRequested) {
     waitForFrame (≤ 200 ms)         ── pas d'image ? on reboucle (et on revérifie le drapeau)
          │
     now = steady_clock::now()       ── dt = now − image précédente
          │
     detector.detect(frame)          ── tous les visages          (~24 ms)
          │
     tracker.update(faces, now)      ── le visage à suivre, ou rien
          │
     controller.update(centre, dt, angles actuels)  ── le pas (pan, tilt)
          │
     arm.moveBy(pas)                 ── servos (ou simulation en --dry-run)
          │
     status.maybePrint(...)          ── une ligne par seconde
 }
```

Ordre de construction dans `run()` : **logiciel d'abord, matériel ensuite**.
Si la caméra ou le modèle échoue, le bras n'a pas encore bougé.

---

## 2. Arrêter proprement : les signaux

### Le problème

Par défaut, Ctrl+C **tue net** le programme : aucun destructeur ne
s'exécute. Le bras reste figé, servos sous tension, la caméra n'est pas
rendue proprement.

### La solution : un gestionnaire qui lève un drapeau

```
 boucle principale                           gestionnaire de signal
 ─────────────────                           ──────────────────────
 while (!gStopRequested) {         Ctrl+C ─▶  gStopRequested = true;   (et c'est tout)
     image, détection, servos...
 }
 → sortie normale de la boucle :
   le bras est rangé, les destructeurs s'exécutent
```

### Pourquoi le gestionnaire ne fait **que** ça

Le signal interrompt le programme **n'importe où** : au milieu d'un
`std::cout`, d'une allocation mémoire, d'une écriture I2C… Si le gestionnaire
refaisait la même chose, il tomberait sur un travail à moitié fini :

```
 thread principal : écrit l'octet 1 du message I2C... ⚡ SIGNAL
 gestionnaire     : écrit un autre message I2C        → le PCA9685 reçoit un mélange
```

D'où la règle : dans un gestionnaire, **seulement des opérations
async-signal-safe**. Écrire dans un `std::atomic<bool>` sans verrou en fait
partie ; afficher, allouer, prendre un mutex ou parler à l'I2C, non.

### Pourquoi `std::atomic<bool>` et pas `bool`

- Avec un `bool` simple, le compilateur peut constater que la boucle ne
  modifie jamais la variable, et la lire **une seule fois** avant la boucle :
  le Ctrl+C ne serait jamais vu.
- Le signal peut être reçu par **n'importe quel thread**, y compris un thread
  de libcamera. `std::atomic` garantit que l'écriture dans un thread est vue
  correctement par la lecture dans un autre.
- `static_assert(std::atomic<bool>::is_always_lock_free)` vérifie **à la
  compilation** que cette atomique n'utilise pas de verrou caché (sinon elle
  ne serait pas sûre dans un gestionnaire).

### `sigaction` et `extern "C"`

```cpp
struct sigaction action {};
action.sa_handler = onStopSignal;
::sigaction(SIGINT, &action, nullptr);
::sigaction(SIGTERM, &action, nullptr);
```

- `sigaction` est la fonction POSIX pour installer un gestionnaire. Elle est
  préférée à `std::signal`, dont le comportement varie selon les systèmes.
- `extern "C"` : le noyau appelle le gestionnaire comme une fonction C. Ce
  mot-clé demande au compilateur de la rendre appelable « à la C ».
- On gère aussi `SIGTERM`, envoyé par `kill` ou par l'arrêt du Pi.

### Le délai de réaction

`waitForFrame(frame, 200ms)` ne bloque jamais plus de 200 ms. Le drapeau est
donc vérifié au moins 5 fois par seconde : le programme s'arrête en moins de
0,2 s après Ctrl+C (plus 1 s de rangement du bras).

---

## 3. Mesurer `dt` : `steady_clock`

| Horloge | Ce qu'elle mesure | Utilisable pour `dt` ? |
|---|---|---|
| `system_clock` | l'heure « murale » ; peut **sauter** (synchronisation NTP au démarrage du Pi, changement d'heure) | non : un saut en arrière donnerait un `dt` négatif |
| `steady_clock` | un chronomètre qui ne fait qu'avancer | **oui** |

```cpp
const auto now = Clock::now();
const double dtS = previous ? std::chrono::duration<double>(now - *previous).count() : 0.0;
previous = now;
```

- `previous` est un `std::optional<Clock::time_point>` : vide pour la
  première image, qui reçoit `dt = 0` (le contrôleur ne bouge pas).
- `std::chrono::duration<double>(...)` convertit l'écart en **secondes**,
  avec décimales (`.count()` donne le nombre).
- `now` sert aussi d'horodatage pour `FaceTracker` (délai d'oubli de 0,5 s).

---

## 4. Ranger le bras dans tous les cas : la classe `Arm`

Il y a trois façons de sortir de la boucle :

```
 1. fin normale
 2. Ctrl+C          → la boucle se termine normalement grâce au drapeau
 3. une exception   → erreur I2C, caméra débranchée...
```

Un `park()` écrit à la fin de `run()` raterait le cas 3. On utilise donc une
**garde RAII** : `Arm` range le bras **dans son destructeur**, et C++
garantit que ce destructeur s'exécute dans les trois cas. Pour le cas 3,
c'est le **déroulement de pile** : l'exception remonte de `run()` vers le
`catch` de `main()`, et en chemin tous les objets locaux de `run()` sont
détruits, dont `arm`.

```
 run()  { Camera camera; ... Arm arm; ... throw ... }
                                         │
              exception ─────────────────┘
              en remontant : ~Arm() (range le bras), ~Controller(), ..., ~Camera()
                                         │
 main() { try { run(); } catch (...) { affiche l'erreur } }
```

Le rangement : centrer, attendre 1 s, endormir le PCA9685 (servos relâchés).

### Détails

- **Le destructeur ne doit jamais lever d'exception.** S'il le faisait pendant
  un déroulement de pile, le programme serait arrêté brutalement
  (`std::terminate`). D'où le `try/catch` dans `~Arm()`, qui affiche juste un
  avertissement.
- **`std::optional<Pca9685>` et `emplace()`** : en mode à blanc, on ne veut
  **aucun** matériel. Les objets sont donc « optionnels ». Comme `Pca9685` et
  `Servo` ne peuvent être ni copiés ni déplacés, on les construit
  **directement à l'intérieur** de l'optional avec `emplace(...)`.
- **L'ordre des membres** : les servos gardent une référence au PCA9685, il
  est donc déclaré en premier (construit en premier, détruit en dernier).

---

## 5. Le mode à blanc (`--dry-run`)

```bash
./build/bigbrother --dry-run
```

Toute la chaîne tourne (caméra, détection, suivi, contrôleur), mais
`Arm` **ne touche pas au matériel** : il n'ouvre même pas `/dev/i2c-1`. Il
garde des angles **simulés**, en appliquant les mêmes limites que `Servo`.

C'est l'outil pour vérifier les signes **sans risque** :

```
 visage à droite de l'image  → error x positif → pan doit AUGMENTER
 visage en haut de l'image   → error y négatif → tilt doit AUGMENTER
```

Attention : en mode à blanc, la caméra ne bouge pas réellement. L'écart ne
diminue donc jamais, et les angles simulés continuent de grimper jusqu'à la
butée tant que le visage reste décentré. C'est normal.

---

## 6. La ligne d'état

Une ligne par seconde :

```
 31.9 fps | detect 24.3 ms | face error ( +11,  -2) px | pan   +4.2° tilt   -1.0° | tracking
```

| Champ | Sens |
|---|---|
| fps | images traitées par seconde |
| detect | temps moyen de détection |
| face error | centre du visage − centre de l'image, en pixels (`none` si pas de visage) |
| pan / tilt | angles actuels des servos (simulés en `--dry-run`) |
| mode | `tracking` : suit un visage · `holding` : visage perdu depuis moins de 3 s, immobile · `returning` : retour au centre |

Le mode vient de `Controller::mode()`, une `enum class` qui dit ce que le
contrôleur a fait à la dernière image.

---

## 7. La configuration

Tous les réglages (calibration des servos, Kp, caméra…) sont lus **une
fois** au démarrage dans `config/bigbrother.toml` (voir `docs/config.md`).
`run()` charge le fichier, affiche les avertissements éventuels, puis passe
à chaque module **sa** structure : `config.camera` à `Camera`,
`config.controller` à `Controller`, etc.

---

## 8. Utilisation

```bash
./build/bigbrother --dry-run   # 1. vérifier les signes, servos immobiles
./build/bigbrother             # 2. suivi réel (alimentation des servos allumée)
./build/bigbrother --config autre.toml   # un autre fichier de config
./build/bigbrother --help
```

Ctrl+C pour arrêter : « Stop requested. », puis « Arm parked, servos
released. »
