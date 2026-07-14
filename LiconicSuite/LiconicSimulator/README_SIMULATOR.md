# LiCONiC StoreX Simulateur – Qt 5.12 / MSVC 2019

Simulateur logiciel d'un incubateur LiCONiC StoreX, à utiliser avec
**Virtual Serial Port Driver** (VSPD) pour tester l'application de contrôle
sans matériel réel.

---

## Mise en place avec Virtual Serial Port Driver

1. Lancer **VSPD** (ou tout équivalent : com0com, HHD Virtual Serial Port, etc.)
2. Créer une **paire de ports virtuels** liés :  
   exemple → `COM5` ↔ `COM6`
3. Lancer le **Simulateur** → sélectionner `COM5` → cliquer **Démarrer**
4. Lancer le **Contrôleur** (`LiconicController`) → sélectionner `COM6` → Connecter

Les deux applications communiquent comme si elles étaient câblées en RS-232.

```
LiconicController          LiconicSimulator
  (COM6)        ←──────→     (COM5)
         Virtual Serial Port Driver
```

---

## Compilation

Mêmes prérequis que le contrôleur : Qt 5.12, MSVC 2019, module `Qt Serial Port`.

```bat
cd liconic_sim
qmake LiconicSimulator.pro
nmake release
```

---

## Comportement simulé

### Protocole (fidèle V073)
| Commande PC | Réponse simulateur |
|-------------|--------------------|
| `CR`        | `CC\r\n`           |
| `CQ`        | `CF\r\n`           |
| `ST 1900`   | `OK\r\n`  (reset)  |
| `ST 1801`   | `OK\r\n`  puis busy 3 s |
| `ST 1904`   | `OK\r\n`  puis busy 4 s (import) |
| `ST 1905`   | `OK\r\n`  puis busy 3.5 s (export) |
| `RD 1915`   | `0\r\n` (busy) ou `1\r\n` (ready) |
| `WR DM0 2`  | `OK\r\n`  (sélection slot 2) |
| `WR DM5 10` | `OK\r\n`  (sélection niveau 10) |
| `RD DM982`  | `00370\r\n`  (37.0°C) |
| `WR DM890 380` | `OK\r\n` (consigne 38.0°C) |
| commande inconnue | `E1\r\n` |
| session non ouverte | `E1\r\n` |

### Ready-bit (flag 1915)
- **`1`** au repos (prêt à recevoir des commandes)
- **`0`** pendant la durée d'une opération mécanique simulée :

| Opération | Durée simulée |
|-----------|--------------|
| Initialisation (ST 1801) | 3 s |
| Import plaque (ST 1904)  | 4 s |
| Export plaque (ST 1905)  | 3.5 s |
| Pick/Place stacker       | 2.5 s |
| Set/Get Xfer station     | 2 s |
| Ouverture/Fermeture porte| 0.8 s |
| Position BCR             | 1.5 s |

### Injection d'erreurs
Le panneau **"Simulation d'erreurs"** permet de :
- Entrer un code DM200 (voir tableau section 1.4 du doc V073)
- Cliquer **"Injecter erreur"** → le flag 1814 passe à `1`, le Ready-bit reste à `0`
- Le contrôleur doit envoyer `ST 1900` (Reset) pour récupérer
- **"Forcer Ready = 1"** remet le simulateur en état prêt sans passer par le Reset

Codes d'erreur courants à tester :
```
 1  = General Handling Error
 7  = Gate Open Error
 8  = Gate Close Error
 9  = General Lift Positioning Error
15  = Plate on Shovel Detection (chargement sur pelle déjà occupée)
16  = No Plate on Shovel Detection
100 = Import – Carousel Positioning Error
200 = Export – Carousel Positioning Error
```

### Environnement
- Valeurs initiales : 37.0°C / 90.0% RH / 5.00% CO2 / 0.0% N2
- Modifiables directement depuis l'UI du simulateur (champ Consigne)
- Les valeurs "actual" (DM982/983/984/985) suivent les consignes
  (DM890/893/894/895) lorsqu'elles sont écrites via `WR DM`

---

## Journal (code couleur)
| Couleur | Signification |
|---------|---------------|
| Bleu    | RX – commande reçue du contrôleur |
| Vert    | TX – réponse envoyée au contrôleur |
| Orange  | Événements internes du simulateur |
| Rouge   | Erreurs |
