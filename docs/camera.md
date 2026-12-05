# La caméra avec libcamera

> Document d'apprentissage du projet BigBrother. Il explique comment une
> image va du capteur jusqu'à notre boucle principale, et comment fonctionne
> `src/vision/camera.cpp`.

---

## 0. Lexique

| Mot | Définition simple |
|---|---|
| **Capteur** | La puce qui capte la lumière (ici un OmniVision **OV5647**, 5 mégapixels). Il ne voit pas en couleur : il mesure seulement une quantité de lumière par pixel. |
| **Bayer** | Le damier de petits filtres rouges, verts et bleus posé sur le capteur. Chaque pixel ne voit qu'**une** couleur. La sortie brute est une mosaïque. |
| **ISP** | *Image Signal Processor*. Un circuit spécialisé de la puce du Pi (**pas le CPU**) qui transforme la mosaïque Bayer en vraie image couleur, règle l'exposition et réduit la taille. |
| **Mode capteur** | Une façon de lire le capteur proposée par son pilote (taille et vitesse max). Pour du 320×240, libcamera choisit le mode 640×480 à 58,9 fps, puis l'ISP réduit. |
| **Exposition** | Le temps pendant lequel le capteur accumule la lumière pour une image. Plus long = image plus claire, mais moins d'images par seconde possibles. |
| **fps** | *Frames per second*, images par seconde. |
| **Buffer** | Une zone mémoire qui contient **une** image. |
| **Stride** | Le nombre d'octets d'une ligne de l'image **en mémoire**. Il peut être plus grand que `largeur × 3` (lignes alignées pour le matériel). |
| **BGR** | L'ordre des 3 octets d'un pixel : Bleu, Vert, Rouge. C'est l'ordre qu'utilise OpenCV. |
| **Requête** (*Request*) | Un « bon de commande » : « remplis ce buffer avec la prochaine image ». |
| **Callback** | Une fonction qu'on donne à quelqu'un, pour que **lui** l'appelle plus tard (ici : libcamera nous appelle quand une image est prête). |
| **Asynchrone** | On passe une commande et on continue, au lieu d'attendre la réponse sur place. La réponse arrive plus tard, par un callback. |
| **Thread** | Un fil d'exécution. Un programme peut en avoir plusieurs, qui tournent **en même temps**. |
| **Mutex** | Un verrou : un seul thread à la fois peut le tenir. Sert à protéger des données partagées. |
| **Variable de condition** | Une « sonnette » : un thread dort en attendant, un autre le réveille quand il y a du nouveau. |
| **mmap** | Appel système qui rend une zone mémoire (ici, un buffer du noyau) lisible par notre programme, comme si c'était un simple tableau. |

---

## 1. Le trajet d'une image

```
 ┌──────────┐  mosaïque Bayer   ┌────────────────────────┐  image BGR    ┌─────────────┐
 │ Capteur  │ ────────────────► │ ISP (puce du Pi)       │ ────────────► │ Buffer en   │
 │ OV5647   │  10 bits/pixel    │ - couleurs (dématriçage│  320×240      │ mémoire     │
 │          │  via le câble CSI │ - exposition auto      │               │ (noyau)     │
 └──────────┘                   │ - balance des blancs   │               └──────┬──────┘
                                │ - réduction de taille  │                      │ mmap
                                └────────────────────────┘                      ▼
                                                                         notre programme
```

Tout le travail lourd (couleurs, réduction) est fait par l'ISP, un circuit
dédié. Le CPU ne fait que **copier** l'image finie (~0,1 ms).

---

## 2. Les objets de libcamera

| Objet | Rôle | Analogie |
|---|---|---|
| `CameraManager` | Point d'entrée : liste les caméras. Doit vivre plus longtemps que tout le reste. | L'accueil du magasin |
| `Camera` | Une caméra. On la **réserve** (`acquire`) pour l'usage exclusif. | Le guichet qu'on réserve |
| `CameraConfiguration` | Ce qu'on veut : taille, format, nombre de buffers. `validate()` **corrige** ce qui est impossible. | Le formulaire de commande |
| `Stream` | Un flux d'images en sortie de l'ISP (on en utilise un seul). | Un tapis roulant |
| `FrameBufferAllocator` | Crée les buffers d'un stream. | Le magasin de plateaux |
| `FrameBuffer` | Un buffer = la mémoire d'une image. | Un plateau |
| `Request` | Un bon de commande, attaché à un buffer. | Un ticket agrafé à un plateau |
| `ControlList` | Des réglages (ici : la plage d'images par seconde). | Les options de la commande |

---

## 3. Le démarrage, étape par étape (constructeur de `Camera`)

```
 1. CameraManager::start()      → libcamera liste les caméras
 2. camera->acquire()           → on réserve la 1ʳᵉ caméra
 3. generateConfiguration()     → formulaire pré-rempli pour un usage « viseur »
    + taille 320×240, format RGB888 (= BGR, voir §7), 4 buffers
    + validate()                → on refuse toute modification de taille/format
    + camera->configure()
 4. FrameBufferAllocator        → 4 buffers créés, puis mmap (voir §8)
 5. createRequest() × 4         → un bon de commande par buffer
 6. requestCompleted.connect()  → « appelle onRequestCompleted() à chaque image »
 7. camera->start(réglages)     → la plage 30–60 fps (voir §9)
    + queueRequest() × 4        → les 4 bons sont envoyés
```

---

## 4. Le cycle des requêtes

```
         ┌──────────────────────────────────────────────────────────────┐
         │                                                              │
         ▼                                                              │
 ┌───────────────┐  queueRequest()  ┌────────────┐   image prête   ┌────┴─────────────┐
 │ Requête vide  │ ───────────────► │  libcamera │ ──────────────► │ onRequest-       │
 │ (+ son buffer)│                  │  + ISP     │                 │ Completed()      │
 └───────────────┘                  │  remplit   │                 │ (notre callback) │
                                    └────────────┘                 └────┬─────────────┘
                                                                        │ 1. copie l'image
                                                                        │ 2. reuse()
                                                                        └─ 3. queueRequest()
```

- Les 4 requêtes tournent en boucle : pendant qu'on lit l'une, l'ISP remplit
  la suivante.
- **Si on oubliait de remettre une requête dans la file**, libcamera finirait
  par ne plus avoir de buffer vide, et le flux s'arrêterait.
- À l'arrêt (`camera->stop()`), les requêtes encore en attente reviennent avec
  le statut `RequestCancelled` : le callback les ignore.

---

## 5. Deux threads, une boîte aux lettres

libcamera appelle notre callback **depuis son propre thread**. Il y a donc
deux threads qui touchent aux mêmes données :

```
 Thread libcamera (callback)                Thread principal (notre boucle)
 ───────────────────────────                ───────────────────────────────
 image n° 41 prête                          waitForFrame() : dort...
   copie → verrou → dépose → déverrou ──┐
   sonne 🔔 ─────────────────────────────┼──► se réveille, prend l'image 41
   rend la requête                      │    détection (≈ 25 ms)
 image n° 42 prête                      │    ...
   copie → dépose (remplace 41) ────────┤    ...
 image n° 43 prête                      │    ...
   copie → dépose (remplace 42) ────────┘    waitForFrame() → prend l'image 43
                                             (la 42 n'a jamais été lue : tant pis,
                                              seule la plus récente compte)
```

### Le danger : la *data race*

Si le callback écrit dans la boîte **pendant** que la boucle la lit, la boucle
peut récupérer un objet à moitié modifié. Ce bug est sournois : il n'arrive
qu'au mauvais moment, rarement, et jamais quand on le cherche.

### Le verrou : `std::mutex`

```cpp
{
    std::lock_guard lock(mutex_);   // prend le verrou (attend s'il est déjà pris)
    latest_ = std::move(copy);
    ++received_;
}                                   // fin du bloc : le verrou est rendu (RAII !)
```

`std::lock_guard` est encore du **RAII** : il prend le verrou à sa création
et le rend à sa destruction, même en cas d'exception. Impossible d'oublier
de déverrouiller.

**Règle** : garder le verrou le moins longtemps possible. C'est pour ça que la
copie de l'image se fait **avant** de prendre le verrou ; sous le verrou, on ne
fait qu'échanger un pointeur.

### La sonnette : `std::condition_variable`

```cpp
// Côté boucle principale (waitForFrame)
std::unique_lock lock(mutex_);
newFrame_.wait_for(lock, timeout, [this] { return received_ != delivered_; });

// Côté callback
newFrame_.notify_one();   // 🔔
```

- `wait_for` **rend le verrou et endort le thread** (0 % de CPU) jusqu'à ce que
  la sonnette retentisse ou que le délai expire. Au réveil, il reprend le
  verrou.
- La condition `[this] { return received_ != delivered_; }` est une
  **lambda** : une petite fonction écrite sur place. Elle répond à « y a-t-il
  une image que je n'ai pas encore livrée ? ». Elle est indispensable, car un
  thread peut se réveiller **sans raison** (*spurious wake-up*, un phénomène
  réel) ; on revérifie donc toujours la condition.
- `unique_lock` (au lieu de `lock_guard`) est nécessaire ici parce que
  `wait_for` doit pouvoir **rendre puis reprendre** le verrou.

---

## 6. La copie, et pourquoi elle est sûre

On a choisi l'option « copie » (A) : dans le callback, on copie l'image, puis
on rend la requête **immédiatement**. libcamera récupère toujours ses buffers
sans attendre notre détection.

```cpp
const cv::Mat view(size_, CV_8UC3, pixels, stride_); // une « vue » : pointe sur le buffer, ne copie rien
cv::Mat copy = view.clone();                         // la vraie copie (230 Ko, ~0,1 ms)
```

### `cv::Mat` partage sa mémoire

Un `cv::Mat` est une petite étiquette qui pointe sur des pixels. Copier
l'étiquette (`frame = latest_`) **ne copie pas les pixels** : les deux
étiquettes pointent sur la même mémoire, et un compteur retient combien
d'étiquettes l'utilisent. La mémoire est libérée quand la dernière étiquette
disparaît. On appelle ça le **comptage de références**.

```
 callback :  latest_ ──► [image 41]
 boucle   :  frame = latest_          →  latest_ ──► [image 41] ◄── frame   (compteur = 2)
 callback :  latest_ = image 42       →  latest_ ──► [image 42]
                                                     [image 41] ◄── frame   (compteur = 1)
```

Le point clé : le callback **ne réécrit jamais** une image existante, il en
crée toujours une **nouvelle** (`clone()`). L'image que la boucle est en train
d'analyser ne peut donc jamais changer sous ses pieds.

`std::move(copy)` « déplace » l'étiquette au lieu de la copier : `latest_`
récupère les pixels de `copy`, et `copy` devient vide. C'est plus rapide qu'une
copie d'étiquette (pas de compteur à toucher).

---

## 7. Le piège des noms de format : RGB888 = BGR

OpenCV (et YuNet) veulent les octets d'un pixel dans l'ordre **B, G, R**.
Dans libcamera, le format qui range les octets dans cet ordre s'appelle…
`RGB888`. Ce nom décrit le pixel lu comme **un nombre** de 24 bits sur un
processeur « little-endian » (le poids faible en premier), d'où l'ordre
inversé en mémoire :

```
 Format libcamera RGB888, un pixel en mémoire :
   octet 0   octet 1   octet 2
   [  B  ]   [  G  ]   [  R  ]     ← exactement le BGR d'OpenCV
```

On le demande directement à l'ISP : **aucune conversion de couleur** sur le
CPU. (L'ancienne version Python recevait du RGBA et convertissait chaque image
avec `cvtColor`.)

Vérifié par le test : les couleurs de `camera_test` sont identiques à celles
de `rpicam-still`.

---

## 8. Lire les pixels : `mmap` et le stride

Les buffers appartiennent au **noyau Linux** (mémoire partagée avec l'ISP).
Notre programme reçoit seulement un descripteur de fichier (`fd`, comme pour
l'I2C) qui désigne cette mémoire. Pour lire les pixels, on la « projette »
dans notre propre mémoire, une fois pour toutes au démarrage :

```cpp
void* address = ::mmap(nullptr, length, PROT_READ, MAP_SHARED, plane.fd.get(), 0);
//                     où ?     taille  lecture    partagée   quel buffer   depuis le début
```

Après ça, `address` est un pointeur ordinaire : lire `address[i]`, c'est lire
directement la mémoire où l'ISP a écrit l'image. On défait la projection avec
`munmap` à l'arrêt.

### Le stride

En mémoire, chaque ligne de l'image peut être suivie d'octets de remplissage
(le matériel préfère des lignes alignées sur certaines tailles) :

```
 ← largeur × 3 octets (pixels utiles) → ← remplissage →
 ┌────────────────────────────────────┬───────────────┐
 │ ligne 0                            │ ░░░░░░░░░░░░░ │
 │ ligne 1                            │ ░░░░░░░░░░░░░ │
 └────────────────────────────────────┴───────────────┘
 ←─────────────────── stride (octets par ligne) ─────→
```

On passe le stride à `cv::Mat` pour qu'OpenCV saute le remplissage. Sans ça,
l'image serait « penchée » (chaque ligne décalée un peu plus que la
précédente). En 320×240, 320 × 3 = 960 octets, déjà bien aligné : pas de
remplissage, mais le code reste correct dans tous les cas.

---

## 9. La plage d'images par seconde

Une image ne peut pas être exposée plus longtemps que l'intervalle entre deux
images :

```
 60 fps → une image toutes les 16,7 ms → exposition max ≈ 16,7 ms (image sombre si peu de lumière)
 30 fps → une image toutes les 33,3 ms → exposition max ≈ 33,3 ms (2× plus de lumière)
```

On donne à libcamera une **plage** (le réglage `FrameDurationLimits`, en
microsecondes) :

```
 durée min = 1 000 000 / 60 = 16 666 µs   (au plus 60 fps)
 durée max = 1 000 000 / 30 = 33 333 µs   (au moins 30 fps)
```

L'exposition automatique choisit seule dans cette plage : vite quand il y a de
la lumière, plus lentement quand il fait sombre.

Premier test (pièce très sombre, le 2026-12-04) : libcamera est descendu à
**31,9 fps**, et l'image restait presque noire, exactement comme avec
`rpicam-still`. C'est la pièce, pas le code.

---

## 10. L'arrêt et les erreurs

`cleanup()` défait tout, **dans l'ordre inverse** du démarrage :

```
 stop()          → les requêtes en attente reviennent « annulées »
 disconnect()    → plus de callback
 munmap()        → fin des projections mémoire
 requêtes, buffers, release(), manager->stop()
```

Il est appelé par le destructeur, **et** par le constructeur si celui-ci
échoue à mi-chemin. Rappel : si un constructeur lève une exception, le
destructeur ne s'exécute pas. Sans ce `try { ... } catch (...) { cleanup();
throw; }`, une erreur à l'étape 5 laisserait la caméra réservée, et plus aucun
programme ne pourrait l'utiliser jusqu'au redémarrage du nôtre.

`throw;` tout seul **relance la même exception** : on fait le ménage, puis on
laisse l'erreur remonter normalement jusqu'à l'appelant.

### Une course à l'arrêt (bug trouvé et corrigé)

La première version affichait parfois, à la fermeture :
`ERROR Camera ... Stopping state trying queueRequest()`. Deux threads se
croisaient :

```
 thread principal                   thread libcamera (callback)
 ────────────────                   ───────────────────────────
                                    une image se termine
 cleanup() → camera_->stop()        copie l'image...
   la caméra passe en « Stopping »
                                    queueRequest()  ← trop tard ! ERREUR
```

C'est une **race condition** (*situation de course*) : le résultat dépend de
quel thread arrive le premier. La correction est un drapeau `requeue_`,
**protégé par le même mutex** :

```
 callback :   lock ; si requeue_ → queueRequest() ; unlock
 cleanup() :  lock ; requeue_ = false ; unlock ; puis stop()
```

Comme les deux passent par le verrou, il n'y a que deux ordres possibles :
- le callback prend le verrou d'abord : la caméra tourne encore (stop() n'est
  pas encore appelé), donc la remise en file est valide ;
- `cleanup()` le prend d'abord : le callback voit `requeue_ == false` et ne
  remet rien en file.

Détail important : `cleanup()` **rend le verrou avant** d'appeler `stop()`.
`stop()` attend la fin des callbacks en cours ; si on gardait le verrou, le
callback attendrait le verrou, et `stop()` attendrait le callback. Chacun
attendrait l'autre pour toujours : c'est un **interblocage** (*deadlock*).

---

## 11. Le fichier d'en-tête ne dépend pas de libcamera

Dans `camera.hpp`, on trouve :

```cpp
namespace libcamera {
class Camera;
class Request;
...
}
```

Ce sont des **déclarations anticipées** (*forward declarations*) : on dit au
compilateur « ces classes existent », sans montrer leur contenu. Ça suffit
tant qu'on ne manipule que des **pointeurs** vers elles. Seul `camera.cpp`
inclut les vrais en-têtes de libcamera.

Conséquence, visible dans `CMakeLists.txt` :

```cmake
target_link_libraries(bigbrother_vision
    PUBLIC ${OpenCV_LIBS}          # camera.hpp utilise cv::Mat → les utilisateurs en ont besoin
    PRIVATE PkgConfig::LIBCAMERA   # caché dans camera.cpp → les utilisateurs n'en ont pas besoin
)
```

Le reste du programme compile plus vite et ne « voit » jamais libcamera.

### pkg-config

libcamera ne fournit pas de fichier pour `find_package` de CMake, mais un
fichier pour **pkg-config** : un petit outil qui répond à la question « quels
réglages de compilation faut-il pour utiliser cette librairie ? ». Tu peux
l'essayer : `pkg-config --cflags --libs libcamera`. CMake lui pose la question
avec `pkg_check_modules`, et range la réponse dans une cible
`PkgConfig::LIBCAMERA`.

---

## 12. Tester

```bash
./build/camera_test                 # 5 s de capture, image dans build/camera_test.jpg
./build/camera_test /tmp/img.jpg    # ou ailleurs
```

Il affiche les fps reçus de libcamera, les fps livrés à la boucle, la moyenne
de chaque couleur, et enregistre la dernière image.
