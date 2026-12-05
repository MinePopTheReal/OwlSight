# Détection et suivi de visage (YuNet)

Ce document explique comment le programme trouve les visages dans une image
(`src/vision/face_detector.{hpp,cpp}`), puis comment il choisit celui à suivre
(`src/vision/face_tracker.{hpp,cpp}`).

---

## 0. Lexique

| Terme | Ce que c'est concrètement |
|---|---|
| **Réseau de neurones** | Une énorme formule mathématique : des millions de multiplications-additions dont les coefficients (les **poids**) ont été réglés automatiquement en lui montrant des milliers d'images annotées. Il ne « comprend » rien : il calcule. |
| **CNN** (réseau convolutif) | Un réseau spécialisé dans les images : il fait glisser de petits filtres sur l'image (bords, coins, puis yeux, nez, puis visages entiers). |
| **Modèle** | Le fichier qui contient le réseau et ses poids : `model/face_detection_yunet_2023mar.onnx` (232 Ko). |
| **ONNX** | Un format de fichier standard pour les modèles. OpenCV sait le lire. |
| **Inférence** | Un passage d'une image dans le réseau, pour obtenir un résultat. Chez nous : ~24 ms. |
| **fp32 / int8** | La précision des nombres du modèle : flottants 32 bits, ou entiers 8 bits (plus petits, parfois plus rapides). Sur le Pi, même vitesse, donc on garde fp32. |
| **Candidat** | Une « proposition » de visage faite par le réseau, avant tri. |
| **Score** (confiance) | Entre 0 et 1 : à quel point le réseau pense que le candidat est un visage. |
| **Cadre** (*bounding box*) | Le rectangle autour du visage : `x, y` (coin haut-gauche), `largeur, hauteur`. |
| **Points du visage** (*landmarks*) | 5 points : œil droit, œil gauche, nez, coin droit et coin gauche de la bouche. |
| **IoU** | *Intersection over Union* : à quel point deux cadres se recouvrent (0 = pas du tout, 1 = identiques). |
| **NMS** | *Non-Maximum Suppression* : le tri qui supprime les doublons (voir §3). |
| **Détection** | Trouver les visages dans **une** image. Aucune mémoire. |
| **Suivi** (*tracking*) | Relier les détections d'une image à l'autre pour rester sur la **même** personne. |

---

## 1. Le trajet d'une image

```
 Camera ──BGR 320×240──▶ FaceDetector ──tous les visages──▶ FaceTracker ──le visage à suivre──▶ (Controller)
                          (YuNet, sans mémoire)              (avec mémoire)
```

Deux classes, deux responsabilités :
- **`FaceDetector`** répond à « où sont les visages dans cette image ? ».
  Même image, même réponse.
- **`FaceTracker`** répond à « lequel est **notre** personne ? ». Il se
  souvient de l'image précédente.

---

## 2. Ce que renvoie YuNet

Pour chaque visage, OpenCV renvoie une ligne de **15 nombres** (des `float`) :

```
 colonne :  0   1   2   3 │ 4   5 │ 6   7 │ 8   9 │ 10  11 │ 12  13 │ 14
            x   y   w   h │ œil D │ œil G │  nez  │ bouche │ bouche │ score
            └── cadre ──┘ │   (x,y) de chaque point du visage        │
```

Toutes les lignes forment une matrice `cv::Mat` de N lignes × 15 colonnes.
Avec 2 visages :

```
 ┌──────────────────────────────────────────────────────────────┐
 │ 118  64  71  92 │ 140 101 │ 173 100 │ 157 120 │ ... │ 0.92   │  ← visage 1
 │  12  80  40  51 │  22 101 │  38 100 │  30 112 │ ... │ 0.81   │  ← visage 2
 └──────────────────────────────────────────────────────────────┘
```

`parseRow()` transforme chaque ligne en un `Face` lisible : `face.box`,
`face.center`, `face.score`, `face.landmarks[Face::Nose]`, etc.

### Le cadre qui déborde

Si un visage est coupé par le bord, YuNet peut renvoyer `x = -12` :

```
      image (320 px de large)
  ┌──────────────────────────┐
┌─┼──────┐                   │
│ │ cadre│  ← x = -12 : le cadre sort de l'image
│ │  ×   │     × = centre du cadre BRUT (encore dans l'image)
└─┼──────┘                   │
  └──────────────────────────┘
```

- **`box`** est **borné** à l'image, avec `rawBox & imageArea` : en OpenCV,
  `&` entre deux rectangles donne leur **intersection** (la partie commune).
  Il sert à dessiner et à comparer les tailles.
- **`center`** est calculé sur le cadre **brut**. C'est la meilleure
  estimation du vrai centre du visage : le centre du cadre borné serait
  décalé vers l'intérieur de l'image, et le bras tournerait moins qu'il ne
  faut.

---

## 3. Les deux filtres : seuil de score et NMS

Avant la sortie, le réseau produit des **centaines de candidats**. Deux
filtres les trient.

### Filtre 1 : le seuil de score (0,75)

```
 candidat A : score 0.93  ✔ gardé
 candidat B : score 0.88  ✔ gardé
 candidat C : score 0.41  ✘ jeté (un rideau qui ressemble vaguement à un visage)
```

Plus le seuil est haut, moins il y a de fausses détections, mais plus on
risque de rater un vrai visage (de profil, mal éclairé).

### Filtre 2 : la NMS (*Non-Maximum Suppression*)

**Le problème** : le réseau regarde l'image par petits morceaux qui se
chevauchent. Un même visage est donc vu **plusieurs fois**, avec des cadres
presque identiques :

```
 avant NMS                         après NMS
 ┌───────────────┐                 ┌───────────────┐
 │ ┌┄┄┄┄┄┄┄┐     │                 │ ┌───────┐     │
 │ ┊┌───────┐    │                 │ │       │     │
 │ ┊│ ┌┄┄┄┄┄┼┐   │                 │ │ 0.93  │     │
 │ └┼┄┼┄┄┄┄┄┘┊   │      ──▶        │ └───────┘     │
 │  │ ┊ 0.93 │┊   │                 │               │
 │  └─┼──────┘┊   │                 │               │
 │    └┄┄┄┄┄┄┄┘   │                 │               │
 └───────────────┘                 └───────────────┘
 3 cadres : 0.93, 0.90, 0.86       1 seul cadre : le meilleur
 sur le MÊME visage
```

Sans NMS, on croirait voir 3 personnes.

**Mesurer le recouvrement : l'IoU.**

```
  ┌────────┐
  │   A  ┌─┼──────┐        IoU = surface de la partie commune
  │      │▓│      │              ─────────────────────────────
  └──────┼─┘  B   │              surface totale couverte par A et B
         └────────┘
```

- deux cadres identiques : IoU = 1 ;
- deux cadres qui ne se touchent pas : IoU = 0.

**L'algorithme**, en mots :
1. trier les candidats du meilleur score au moins bon ;
2. prendre le meilleur : il est **gardé** ;
3. supprimer tous ceux qui le recouvrent avec une IoU > **0,3** (ce sont des
   doublons du même visage) ;
4. recommencer avec le meilleur restant, jusqu'à épuisement.

« Non-Maximum Suppression » veut dire littéralement « supprimer ce qui n'est
pas le maximum » : dans chaque groupe de cadres qui se chevauchent, seul le
meilleur score survit.

Deux **personnes différentes**, côte à côte, ont des cadres qui se recouvrent
peu (IoU < 0,3) : elles sont gardées toutes les deux.

---

## 4. Le choix du visage à suivre (`FaceTracker`)

Règle choisie :

```
 pas encore de visage suivi ?  ──▶  prendre le plus GROS (la personne la plus proche)
 déjà un visage suivi ?        ──▶  prendre celui le plus PROCHE de sa position précédente
```

Exemple, avec deux personnes et le visage suivi précédemment en `+` :

```
 ┌──────────────────────────────┐
 │                              │
 │   ┌────┐  +          ┌──────┐│
 │   │ P1 │             │  P2  ││   P2 est plus gros, mais P1 est plus près
 │   └────┘             │      ││   de « + » : on reste sur P1.
 │                      └──────┘│   Le bras ne saute pas d'une personne à l'autre.
 └──────────────────────────────┘
```

### La perte momentanée

Si **aucun** visage n'est vu (clignement, tête tournée, flou), le suivi n'est
pas oublié tout de suite : il est gardé pendant **`forgetAfter` = 500 ms**.
Passé ce délai, on repart de zéro (le plus gros visage). On compte en
**temps**, pas en nombre d'images, pour que le comportement ne dépende pas des
fps : c'est le défaut de l'ancienne version qu'on veut éviter.

### Détails C++

- `std::optional<Face>` : « un `Face`, ou rien ». `update()` renvoie
  `std::nullopt` quand il n'y a pas de visage. On teste avec `if (tracked)`,
  et on lit avec `*tracked` ou `tracked->center`.
- `std::ranges::min_element(faces, {}, projection)` : renvoie l'élément pour
  lequel la **projection** (une lambda qui calcule une valeur par visage) est
  la plus petite. Ici, la projection est la distance à la position précédente.
  Le `{}` du milieu veut dire « comparer avec `<` normal ».
- **La distance au carré** : on compare `dx² + dy²` sans prendre la racine
  carrée. Si `a² < b²`, alors `a < b` (pour des distances positives). On
  économise un calcul inutile.

---

## 5. Les réglages (`FaceDetectorConfig`, `FaceTrackerConfig`)

| Réglage | Valeur | Effet |
|---|---|---|
| `modelPath` | `model/face_detection_yunet_2023mar.onnx` | relatif : lancer depuis la racine du dépôt |
| `scoreThreshold` | 0.75 | confiance minimale |
| `nmsThreshold` | 0.3 | IoU au-delà de laquelle deux cadres sont des doublons |
| `threads` | 4 | cœurs du Pi utilisés par le réseau (réglage **global** à OpenCV) |
| `forgetAfter` | 500 ms | durée de perte avant d'oublier la personne suivie |

Ils iront dans le fichier TOML.

La taille d'entrée du réseau s'adapte toute seule à l'image reçue :
`setInputSize()` n'est appelé que si la taille **change**, car c'est une
opération coûteuse.

---

## 6. Tester

```bash
./build/face_test            # 10 s, image annotée dans build/face_test.jpg
./build/face_test 20 moi.jpg # 20 s, autre fichier
```

Une ligne par seconde :

```
 31.9 fps | detect 24.2 ms | 1 face(s) | tracked center (171,118) error ( +11,  -2) score 0.91
```

- **error** est l'écart entre le centre du visage et le centre de l'image (en
  pixels), c'est-à-dire exactement ce que le futur contrôleur devra annuler.
  `+x` = visage à droite, `+y` = visage **en bas** (en image, y descend).
- Dans l'image enregistrée : le visage suivi est en **vert**, les autres en
  **gris**, et une **croix rouge** marque le centre de l'image.
