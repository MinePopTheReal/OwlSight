# L'affichage : voir ce que voit la caméra

Ce document explique comment le programme montre l'image de la caméra, avec
les visages dessinés dessus, dans une fenêtre sur ton PC
(`src/display/`), et pourquoi c'est construit autour d'une **interface**.

---

## 0. Lexique

| Terme | Ce que c'est concrètement |
|---|---|
| **X11** (ou « X ») | Un vieux protocole d'affichage Linux : un programme envoie des ordres de dessin (« affiche ces pixels dans une fenêtre ») à un **serveur X**, qui dessine à l'écran. |
| **Serveur X** | Le programme qui possède l'écran et affiche les fenêtres. Sur ton PC (Hyprland, donc Wayland), c'est **XWayland** qui joue ce rôle pour les programmes X11. |
| **X11 forwarding** | `ssh -X` : les ordres de dessin d'un programme qui tourne sur le Pi passent dans le tunnel SSH et sont exécutés par le serveur X de ton PC. |
| **`$DISPLAY`** | Variable d'environnement qui dit aux programmes graphiques où est le serveur X. `ssh -X` la remplit (ex. `localhost:10.0`) ; un `ssh` normal la laisse vide. |
| **Boucle d'événements** | Une fenêtre doit régulièrement traiter ses « événements » (se redessiner, lire les touches...). Avec OpenCV, c'est `cv::waitKey()` qui le fait. |
| **Overlay** (superposition) | Ce qu'on dessine **par-dessus** l'image : cadres, croix, texte. |
| **Classe abstraite** | Une classe qui décrit ce qu'un objet **sait faire**, sans le faire elle-même. On ne peut pas en créer directement. |
| **Fonction virtuelle** | Une fonction dont la version réellement exécutée dépend du **vrai type** de l'objet, connu seulement à l'exécution. |
| **Polymorphisme** | Utiliser des objets de types différents à travers la même interface. |
| **MJPEG** | *Motion JPEG* : une suite d'images JPEG envoyées l'une après l'autre sur une connexion web. Alternative possible à X11 (§7). |

---

## 1. Le trajet de l'image jusqu'à ton écran

```
  Raspberry Pi                                          Ton PC (Omarchy)
 ┌────────────────────────┐   tunnel SSH (chiffré)     ┌───────────────────────┐
 │ bigbrother             │                            │ XWayland (serveur X)  │
 │   cv::imshow(image) ───┼──▶ « dessine ces pixels » ─┼──▶ fenêtre à l'écran   │
 │   (OpenCV → Qt → X11)  │ ◀── touches, clics ────────┼──                     │
 └────────────────────────┘                            └───────────────────────┘
```

Le programme tourne **entièrement sur le Pi** : seule la fenêtre est sur ton
PC. Sans `ssh -X`, il n'y a nulle part où ouvrir une fenêtre : le programme
s'arrête avec un message clair au lieu d'une erreur Qt obscure.

### Le coût sur le réseau

X11 envoie l'image **brute**, sans compression vidéo :

```
 320 × 240 pixels × 3 octets (B, G, R)  = 230 400 octets ≈ 230 Ko par image
 × 30 images/s                          ≈ 7 Mo/s ≈ 55 Mbit/s

 avec scale = 2 : 640 × 480 × 3 = 920 Ko par image → 4× plus : ~28 Mo/s
```

Ça passe en réseau local filaire ; en Wi-Fi, ça peut saturer, d'où les deux
réglages `max_fps` et `scale` (§5).

Astuce : `ssh -X -C` active la **compression** SSH. Elle réduit le volume,
mais coûte du processeur au Pi : à essayer si la fenêtre saccade.

---

## 2. `cv::waitKey` : la fenêtre doit « respirer »

```cpp
cv::imshow(name_, image);    // prépare l'image à afficher
const int key = cv::waitKey(1);
```

`waitKey(1)` fait deux choses :

1. **traite les événements de la fenêtre** pendant 1 ms : la dessiner
   vraiment, la redimensionner, gérer les clics. Sans cet appel à chaque
   tour, la fenêtre reste grise et figée ;
2. **renvoie la touche** appuyée pendant ce temps (−1 si aucune).

D'où les touches : **`q`** ou **Échap** → `quitRequested()` devient vrai, la
boucle s'arrête, le bras est rangé, comme avec Ctrl+C. Fermer la fenêtre
avec sa croix fait pareil (`WND_PROP_VISIBLE` passe à 0).

---

## 3. Une interface : la classe abstraite `Display`

On veut pouvoir changer **plus tard** la façon d'afficher (fenêtre X11
aujourd'hui, flux web MJPEG peut-être demain) **sans toucher à la boucle**.

```cpp
class Display {                                  // display.hpp
public:
    virtual ~Display() = default;
    virtual void show(const cv::Mat& image) = 0;
    virtual bool quitRequested() const { return false; }
};

class WindowDisplay final : public Display {     // window_display.hpp
public:
    void show(const cv::Mat& image) override;    // la version « fenêtre X11 »
    bool quitRequested() const override;
};
```

```
                 ┌───────────────────┐
  la boucle ───▶ │  Display          │  « sait afficher une image »
  ne connaît     │  show() = 0       │
  que ça         └─────────▲─────────┘
                           │ hérite de
             ┌─────────────┴──────────────┐
   ┌─────────┴─────────┐        ┌─────────┴─────────┐
   │ WindowDisplay     │        │ MjpegDisplay      │
   │ show(): imshow    │        │ show(): encode    │
   │ (aujourd'hui)     │        │ JPEG, envoie HTTP │
   └───────────────────┘        │ (peut-être un     │
                                │  jour)            │
                                └───────────────────┘
```

Les mots-clés, un par un :

- **`virtual`** : quand la boucle appelle `display->show(image)`, C++ regarde
  le **vrai type** de l'objet pointé (ici `WindowDisplay`) et appelle **sa**
  version de `show`. C'est le polymorphisme.
- **`= 0`** : fonction **virtuelle pure**, sans code dans `Display`. Chaque
  type concret **doit** la fournir. Une classe qui en contient est
  **abstraite** : on ne peut pas créer un `Display` tout seul.
- **`override`** : « cette fonction remplace celle du parent ». Si on se
  trompe dans la signature (une faute de frappe, un `const` oublié), le
  compilateur refuse, au lieu de créer silencieusement une **autre**
  fonction qui ne serait jamais appelée.
- **`final`** : personne ne peut hériter de `WindowDisplay`.
- **Le destructeur virtuel** : la boucle tient un `std::unique_ptr<Display>`
  qui pointe vers un `WindowDisplay`. À sa destruction, il faut exécuter
  `~WindowDisplay()` (qui ferme la fenêtre). Sans `virtual` sur le
  destructeur de `Display`, seul `~Display()` serait appelé : la fenêtre ne
  serait jamais fermée (et c'est un comportement indéfini en C++).
- **Constructeur `protected`** : seuls les enfants peuvent construire la
  partie `Display` d'un objet.

Dans la boucle :

```cpp
std::unique_ptr<Display> display;                         // vide = pas d'affichage
if (showDisplay) {
    display = std::make_unique<WindowDisplay>(config.display);
}
...
if (display) {                                            // seulement si demandé
    display->show(annotated);
}
```

Par défaut, le pointeur est **vide** : le programme reste entièrement sans
écran, comme exigé (il doit tourner sur le Pi sans personne connecté).

---

## 4. Le dessin, séparé de l'affichage : `drawOverlay`

Ce qu'on dessine ne dépend pas de **où** part l'image. Le dessin est donc
dans une fonction à part (`overlay.{hpp,cpp}`), réutilisable par n'importe
quel `Display`, et par `face_test`.

```
 ┌──────────────────────────────────────┐
 │        0.91                          │
 │       ┌───────┐   ← visage SUIVI (vert) : cadre, 5 points, score
 │       │ •   • │
 │  ┌──┐ │   •   │
 │  │  │ │ •   • │   ← autre visage (gris)
 │  └──┘ └───────┘
 │          ╱       ← ligne verte : centre de l'image → centre du visage
 │       ┌┼┐       = l'écart que le contrôleur veut annuler
 │       └┼┘  ← croix rouge (centre) dans le rectangle jaune (zone morte)
 │                                      │
 │ 31 fps  tracking  pan +4.2  tilt -1.0│ ← état
 └──────────────────────────────────────┘
```

**Le rectangle jaune** est la zone morte (`dead_zone_deg`) convertie en
pixels par le contrôleur (`Controller::deadZonePixels()`). Quand le centre
du visage est dedans, le bras ne bouge plus. Pratique pour régler : avec
1°, il fait environ ±6 pixels.

### Pourquoi dessiner sur une copie

```cpp
frame.copyTo(annotated);        // copie (~0,1 ms pour 230 Ko)
drawOverlay(annotated, ...);
```

`frame` **partage sa mémoire** avec la boîte aux lettres de la caméra
(`camera.md` §6). Dessiner directement dessus modifierait une image qui ne
nous appartient pas entièrement. La copie dans `annotated` (réutilisée à
chaque tour, sans nouvelle allocation) évite ce piège.

---

## 5. Les réglages (`[display]` dans le TOML) et la ligne de commande

```bash
./build/bigbrother --display              # suivi + fenêtre
./build/bigbrother --display --dry-run    # fenêtre, servos immobiles
```

| Clé | Défaut | Rôle |
|---|---|---|
| `max_fps` | 0 | images affichées par seconde au maximum ; **0 = toutes** (le plus fluide) |
| `scale` | 1,0 | taille de la fenêtre = 320×240 × scale |

`--display` est une option de ligne de commande, pas un réglage du fichier :
elle dépend de **comment tu t'es connecté** ce jour-là (avec ou sans `-X`).

### Le coût, mesuré en direct

Avec `--display`, la ligne d'état du terminal indique le temps passé à
afficher :

```
 31.9 fps | detect 24.3 ms | ... | tracking | display 3.1 ms (32 fps)
```

Le temps d'affichage est pris **dans la boucle**, donc sur le suivi : la
détection prend ~24 ms et une image arrive toutes les ~31 ms. Si
`detect + display` dépasse la période d'une image, les fps du suivi
baissent. Dans ce cas : baisser `max_fps` (ex. 15) pour n'afficher qu'une
image sur deux, sans ralentir le suivi.

---

## 6. Pourquoi l'affichage reste dans la boucle unique

On a choisi **une seule boucle** (pas de threads en plus) tant que les
mesures ne montrent pas de problème. Si l'affichage ralentit trop le suivi,
même avec `max_fps` bas, la solution suivante serait de le déplacer dans un
**thread** à part, qui afficherait la dernière image annotée pendant que la
boucle continue. On ne le fera que si les chiffres le justifient.

---

## 7. L'alternative : MJPEG (pour plus tard)

```
  Raspberry Pi                                     N'importe quel navigateur
 ┌──────────────────────────┐   HTTP (réseau)     ┌──────────────────────────┐
 │ bigbrother               │                     │ http://<pi>:8080         │
 │  image → JPEG (~10 Ko) ──┼──▶ JPEG, JPEG, ... ─┼──▶ <img> qui se met à    │
 │  petit serveur web       │                     │    jour en continu       │
 └──────────────────────────┘                     └──────────────────────────┘
```

| | X11 forwarding (actuel) | MJPEG |
|---|---|---|
| Réseau | ~230 Ko par image (brut) | ~10–20 Ko par image (JPEG compressé) |
| Côté Pi | presque rien | compression JPEG (~2–4 ms par image) |
| Côté PC | `ssh -X` obligatoire | un navigateur, même un téléphone |
| Touches (q, Échap) | oui | non (il faudrait des boutons web) |
| Plusieurs spectateurs | non | oui |
| Code à écrire | presque rien (OpenCV) | un petit serveur HTTP (sockets) |

Grâce à l'interface `Display`, ce serait une nouvelle classe
`MjpegDisplay`, sans rien changer à la boucle.
