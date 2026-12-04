# Le bus I2C

> Document d'apprentissage du projet BigBrother. Il explique ce qui se passe
> entre le Raspberry Pi et le driver de servos PCA9685, et comment le code
> (`src/hardware/i2c_device.cpp`) s'en sert.
> Suite : [pca9685.md](pca9685.md).

---

## 1. À quoi sert l'I2C ?

L'I2C (prononcé « I-deux-C » ou « I-squared-C ») est un **moyen de
communication entre puces**, sur une même carte ou entre cartes proches. Dans
notre projet, c'est la ligne de dialogue entre le Raspberry Pi et le PCA9685 :

```
 ┌──────────────┐        I2C         ┌──────────┐   impulsions   ┌────────┐
 │ Raspberry Pi │ ─────────────────► │ PCA9685  │ ─────────────► │ Servos │
 │  (le code)   │  "canal 0 → 1,5ms" │ (driver) │   (PWM 50 Hz)  │        │
 └──────────────┘                    └──────────┘                └────────┘
```

Le Pi **n'envoie pas** lui-même les impulsions aux servos : il envoie des
**consignes** au PCA9685 via l'I2C, et c'est le PCA9685 qui fabrique les
impulsions, en continu, tout seul.

---

## 2. Le câblage : 2 fils partagés

```
                 +3,3 V
                   │  │
                  ┌┴┐┌┴┐  résistances de tirage (« pull-up »)
                  └┬┘└┬┘
   SDA ────────────┴──┼──────────┬───────────────┬──────────  (données)
   SCL ───────────────┴──────┬───┼───────────┬───┼──────────  (horloge)
                             │   │           │   │
                       ┌─────┴───┴──┐   ┌────┴───┴────┐
   Raspberry Pi        │  PCA9685   │   │  PCA9685 #2 │   ...
   (MAÎTRE)            │  adr 0x40  │   │  adr 0x41   │
                       └────────────┘   └─────────────┘
                          (ESCLAVES)
   + un fil GND commun à tout le monde
```

- **SDA** (*Serial DAta*) : les bits de données, dans les deux sens.
- **SCL** (*Serial CLock*) : l'horloge, toujours donnée par le **maître** (le
  Pi). Chaque impulsion d'horloge = « un bit est prêt, lis-le ».
- **GND** : la masse commune, la référence de tension (sans elle, « 3,3 V »
  ne veut rien dire).

### Pourquoi les lignes sont « tirées » vers le haut

Aucune puce n'a le droit de *pousser* une ligne à 3,3 V. Les résistances de
pull-up maintiennent les lignes **hautes par défaut**, et chaque puce peut
seulement les **tirer vers le bas** (à 0 V). On appelle ça « collecteur
ouvert » (*open-drain*).

Avantage : si deux puces parlent en même temps, il n'y a jamais de
court-circuit (aucune ne pousse contre l'autre), et n'importe qui peut forcer
un 0. C'est ce qui permet de **mettre plusieurs puces sur les mêmes fils**.

---

## 3. Plusieurs drivers sur le même bus ? Oui.

Si tu avais besoin de plus de 16 servos, tu brancherais un 2ᵉ PCA9685 **sur
les mêmes fils SDA et SCL** (en parallèle, comme sur le schéma ci-dessus). Les
cartes PCA9685 ont d'ailleurs souvent des connecteurs des deux côtés pour les
chaîner.

La seule condition : **chaque puce doit avoir une adresse différente.**

---

## 4. L'adresse, concrètement

### C'est quoi ?

Une adresse I2C est un **numéro sur 7 bits** (0 à 127) propre à chaque puce
du bus. Tout le monde entend tous les messages (ils sont sur les mêmes
fils), mais chaque message **commence par l'adresse du destinataire**. Chaque
puce compare ce numéro au sien :

- c'est le sien → elle écoute et répond ;
- ce n'est pas le sien → elle ignore le reste du message.

Analogie : un couloir d'immeuble où le facteur crie « appartement 40 ! » —
tout le monde entend, seul le 40 ouvre la porte.

### D'où vient l'adresse du PCA9685 ?

Elle est en partie **gravée dans la puce**, en partie **choisie par
câblage** grâce à 6 broches, A0 à A5 (sur les cartes, ce sont de petits
ponts à souder) :

```
 bit :      6    5    4    3    2    1    0
          ┌────┬────┬────┬────┬────┬────┬────┐
          │ 1  │ A5 │ A4 │ A3 │ A2 │ A1 │ A0 │
          └────┴────┴────┴────┴────┴────┴────┘
            ↑    └──────── broches : 0 = reliée à GND (défaut), 1 = reliée à VCC
          fixé par le fabricant

 Tous les ponts ouverts : 1 000000 = 0x40   ← ta carte
 Pont A0 soudé          : 1 000001 = 0x41   ← un 2ᵉ driver
 Pont A1 soudé          : 1 000010 = 0x42   ← un 3ᵉ
 ...
```

On peut donc avoir jusqu'à 62 PCA9685 sur un seul bus (certaines adresses
sont réservées), soit près de 1000 servos.

L'adresse **0x70** que tu vois dans `i2cdetect` est l'adresse « *All Call* » :
**tous** les PCA9685 du bus y répondent en même temps (pour les commander
tous d'un coup). On ne s'en sert pas, et le code la désactive.

### Sur le fil, l'adresse est suivie d'un bit « sens »

Le premier octet d'un message = **7 bits d'adresse + 1 bit qui dit si le
maître veut écrire (0) ou lire (1)** :

```
          adresse 0x40 (7 bits)    R/W
          ┌───────────────────────┬───┐
 écrire : │ 1  0  0  0  0  0  0   │ 0 │ = 0x80
 lire   : │ 1  0  0  0  0  0  0   │ 1 │ = 0x81
          └───────────────────────┴───┘
```

Dans le code on ne manipule jamais ce bit : on donne `0x40` et le noyau Linux
ajoute le bit de sens selon qu'on appelle `write()` ou `read()`.

---

## 5. Ce qui passe sur les fils : bits, START, STOP, ACK

### Un bit

Le maître fait battre SCL. Pendant que SCL est **haut**, SDA doit rester
stable : c'est le moment où le bit est lu. SDA ne change que quand SCL est
**bas**.

```
 SCL  ‾‾\__/‾‾\__/‾‾\__/‾‾\__/‾‾
 SDA  ___/‾‾‾‾‾‾\_____/‾‾‾‾‾‾‾‾‾
          1     1   0    1          (lu pendant chaque « bosse » de SCL)
```

### START et STOP

Deux cas spéciaux, qui « violent » volontairement la règle ci-dessus
(SDA change *pendant* que SCL est haut) — c'est ce qui les rend
reconnaissables :

```
              START                        STOP
 SCL  ‾‾‾‾‾‾‾‾‾‾‾‾‾\____ ...      ____/‾‾‾‾‾‾‾‾‾‾‾‾
 SDA  ‾‾‾‾‾‾‾\__________ ...      _________/‾‾‾‾‾‾‾
             ↑                             ↑
   SDA descend, SCL haut          SDA monte, SCL haut
   « attention, message ! »       « fin du message »
```

Au repos, les deux lignes sont hautes (grâce aux pull-up).

### ACK : ce n'est pas un octet, c'est 1 bit

Chaque octet (8 bits) est suivi d'un **9ᵉ coup d'horloge** réservé à la
réponse. Pendant ce 9ᵉ coup, le maître relâche SDA, et **celui qui vient de
recevoir l'octet** tire SDA vers le bas :

```
 coup d'horloge :  1   2   3   4   5   6   7   8 │ 9
 SDA            :  b7  b6  b5  b4  b3  b2  b1  b0 │ 0 = ACK  (« bien reçu »)
                   ←── envoyés par l'émetteur ──→ │ 1 = NACK (personne n'a répondu,
                                                  │           ou « stop, ça suffit »)
```

- Quand le **Pi écrit**, c'est le **PCA9685 qui envoie l'ACK**.
- Quand le **Pi lit**, c'est le **Pi qui envoie l'ACK** (et un NACK sur le
  dernier octet pour dire « j'ai fini »).

Si on appelle une adresse où il n'y a aucune puce, personne ne tire SDA : la
ligne reste haute = NACK. Le noyau le détecte, `write()` échoue, et notre code
lève une exception. C'est aussi comme ça que `i2cdetect` trouve les puces : il
essaie toutes les adresses et note celles qui répondent ACK.

---

## 6. Les messages ne font pas toujours 3 octets

La longueur dépend de ce qu'on envoie. La règle du PCA9685 (et de la plupart
des puces à registres) :

> **Après l'adresse, le 1ᵉʳ octet reçu = le numéro du registre visé.**
> **Les octets suivants = les valeurs à écrire à partir de ce registre.**

### Écrire 1 registre : 3 octets

`writeRegister(0xFE, 121)` — régler le diviseur de fréquence :

```
 START │ 0x80        │ACK│ 0xFE              │ACK│ 0x79 (121)   │ACK│ STOP
       │ 0x40+écrire │   │ n° de registre    │   │ valeur       │   │
       │             │   │ (PRE_SCALE)       │   │              │   │
```

### Écrire 4 registres d'un coup : 6 octets

`setPulseWidth(0, 1558.3)` — une impulsion de 1558 µs sur le canal 0 (le calcul des valeurs
est expliqué dans [pca9685.md](pca9685.md)) :

```
 START │ 0x80 │ACK│ 0x06 │ACK│ 0x00 │ACK│ 0x00 │ACK│ 0x3F │ACK│ 0x01 │ACK│ STOP
       │adr+W │   │ reg  │   │ON_L  │   │ON_H  │   │OFF_L │   │OFF_H │   │
```

Grâce à l'**auto-increment** (une option du PCA9685 que le code active), la
puce avance automatiquement d'un registre après chaque octet reçu :

```
 octets reçus :  [0x06]  [0x00]  [0x00]  [0x3F]  [0x01]
                   │        ↓       ↓       ↓       ↓
                   │      0x06    0x07    0x08    0x09   ← registres écrits
                   └─ point de départ
```

### Ce que fait notre code, et ce que fait Linux

```
 Notre code :   write(fd, [0x06, 0x00, 0x00, 0x3F, 0x01], 5)
                          ← on ne fournit QUE le n° de registre et les données
                    │
 Noyau Linux :      ▼  ajoute START, l'octet d'adresse (0x40 + écrire),
                       vérifie chaque ACK, ajoute STOP
                    │
 Contrôleur I2C     ▼  fait basculer électriquement SDA et SCL
 du Pi :
```

C'est pour ça que, dans `writeRegisters`, le tampon envoyé est simplement :

```
 buffer = [ startReg | valeur 0 | valeur 1 | ... ]
```

### Durée d'un message

Le Pi utilise par défaut un bus à **100 kHz** (100 000 coups d'horloge par
seconde). Un octet = 9 coups (8 bits + ACK). Notre message de 6 octets :
6 × 9 + START/STOP ≈ 56 coups ≈ **0,56 ms**. Négligeable devant les ~25 ms de
la détection de visage.

---

## 7. Lire un registre : on envoie le numéro, sans valeur

Oui : pour lire, on **écrit seulement le numéro du registre** (sans valeur),
puis on fait une **lecture**, pendant laquelle c'est la puce qui envoie
l'octet stocké.

`readRegister(0x00)` — lire MODE1 :

```
 1) écriture : START │ 0x80 (adr+W) │ACK│ 0x00 (n° registre) │ACK│ STOP
                       « je vais m'intéresser au registre 0x00 »

 2) lecture  : START │ 0x81 (adr+R) │ACK│ 0x21 ◄── envoyé par le PCA9685 │NACK│ STOP
                                          valeur de MODE1      le Pi : « j'ai fini »
```

Dans le code, c'est littéralement un `write()` d'un octet puis un `read()`
d'un octet.

> Détail : la norme permet d'enchaîner les deux sans STOP au milieu (un
> « repeated START »). Le PCA9685 accepte les deux façons ; on utilise la plus
> simple.

---

## 8. Côté Linux : `/dev/i2c-1`, `open` et `ioctl`

Sous Linux, le bus I2C n° 1 du Pi (broches GPIO2/GPIO3) est représenté par un
fichier spécial, `/dev/i2c-1`. Ce n'est pas un vrai fichier sur le disque :
c'est une **porte vers le pilote I2C du noyau**.

```cpp
fd = open("/dev/i2c-1", O_RDWR);   // 1. ouvrir le bus → on reçoit un numéro (fd)
ioctl(fd, I2C_SLAVE, 0x40);        // 2. "les prochains read/write sur ce fd
                                   //     sont pour l'esclave 0x40"
write(fd, ...);                    // 3. messages vers 0x40
read(fd, ...);
close(fd);                         // 4. fermer (fait par le destructeur)
```

`ioctl` (*input/output control*) est un appel système fourre-tout pour
envoyer des **commandes de réglage** à un périphérique — ici, choisir
l'esclave.

### Et avec plusieurs drivers ?

Deux façons de faire :

**(a) Un seul `fd`, et on change d'adresse à chaque fois** :
```cpp
ioctl(fd, I2C_SLAVE, 0x40);  write(fd, ...);   // driver 1
ioctl(fd, I2C_SLAVE, 0x41);  write(fd, ...);   // driver 2
ioctl(fd, I2C_SLAVE, 0x40);  write(fd, ...);   // driver 1 de nouveau
```
Fonctionne, mais il est facile d'oublier un `ioctl` et d'écrire au mauvais
driver.

**(b) Un `fd` par driver** — c'est ce que fait notre architecture :
```cpp
Pca9685 driver1("/dev/i2c-1", 0x40);   // son propre I2cDevice → son propre fd
Pca9685 driver2("/dev/i2c-1", 0x41);   // un autre fd, réglé une fois sur 0x41
```
Chaque objet `I2cDevice` ouvre le bus **pour lui** et fait son `ioctl` **une
seule fois**, dans son constructeur. Ensuite, impossible de se tromper de
destinataire : `driver2` parle toujours à 0x41. Les deux `fd` partagent le même
bus physique ; c'est le noyau qui s'occupe de ne pas mélanger les messages.

---

## 9. Récapitulatif

| Question | Réponse |
|---|---|
| L'I2C relie quoi ? | Le Pi (maître) et une ou plusieurs puces (esclaves), via SDA + SCL + GND |
| Plusieurs drivers ? | Oui, sur les mêmes fils, chacun avec une adresse différente (ponts A0–A5) |
| L'adresse ? | Numéro sur 7 bits au début de chaque message ; seule la puce concernée répond |
| Taille d'un message ? | Variable : adresse + n° de registre + autant d'octets de données que nécessaire |
| ACK ? | 1 bit (9ᵉ coup d'horloge) : le récepteur tire SDA à 0 pour dire « reçu » |
| Lire ? | Écrire le n° de registre seul, puis lire : la puce renvoie la valeur |
| Qui gère START/STOP/ACK ? | Le noyau Linux ; notre code ne fournit que les octets utiles |
