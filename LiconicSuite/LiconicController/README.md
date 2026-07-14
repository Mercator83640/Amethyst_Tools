# LiCONiC StoreX Controller – Qt 5.12 / MSVC 2019

Application Qt Widget pour piloter un incubateur LiCONiC StoreX via RS-232,
d'après le protocole **Remote Operation V073** (LiCONiC AG, 2004).

---

## Prérequis

| Composant | Version |
|-----------|---------|
| Qt        | 5.12.x  |
| Compilateur | MSVC 2019 (x64 recommandé) |
| Module Qt | `Qt Serial Port` (inclus dans Qt 5.12) |

---

## Compilation

### Avec Qt Creator
1. Ouvrir `LiconicController.pro` dans Qt Creator
2. Sélectionner le kit **Desktop Qt 5.12.x MSVC2019 64bit**
3. Ctrl+B → Build → Run

### En ligne de commande (Developer Command Prompt MSVC 2019)
```bat
cd liconic_app
qmake LiconicController.pro
nmake release
```

---

## Architecture des fichiers

```
liconic_app/
├── LiconicController.pro   Fichier projet Qt
├── main.cpp                Point d'entrée
├── mainwindow.h/.cpp       Fenêtre principale (UI complète)
├── mainwindow.ui           Form Qt (squelette, UI construite par code)
├── liconiccomm.h/.cpp      Couche RS-232 / protocole LiCONiC
└── logwidget.h/.cpp        Journal RS-232 coloré
```

---

## Protocole implémenté (V073)

### Connexion physique (section 1.1)
- **9600 baud / 8 data bits / Parité paire / 1 stop bit**
- **Full duplex, ASCII**
- PC → StoreX : délimiteur **CR** (0x0D)
- StoreX → PC : délimiteur **CR,LF** (0x0D,0x0A)

### Séquence d'ouverture (section 1.2.3)
```
PC  →  CR       (Communication Request)
STX →  CC\r\n   (Communication Clear = OK)
...commandes...
PC  →  CQ       (Communication Quit)
STX →  CF\r\n   (Communication Finished)
```

### Ready Polling (section 1.2.5)
Avant chaque commande : attendre `RD 1915 → 1` (prêt).
- Délai minimum après commande : **200 ms**
- Intervalle entre polls : **100–200 ms**

### Commandes couvertes
| Groupe | Commandes |
|--------|-----------|
| Système | Reset (ST 1900), Activer/Désactiver handling (ST/RS 1801) |
| Porte | Ouvrir (ST 1901), Fermer (ST 1902), Terminer accès (ST 1903) |
| Plaques | Import (1904), Export (1905), Set/Get Xfer (1906/1907), Pick/Place (1908/1909) |
| Capteurs | Pelle (1812), Xfer (1813), Position swap (1912) |
| Environnement | Température (DM982/890), Humidité (DM983/893), CO₂ (DM984/894), N₂ (DM985/895) |
| Accès court | Import n (WR DM10 n), Export n (WR DM15 n) |
| Agitateur | ON (ST 1913), OFF (RS 1913) |
| Erreurs | Flag (1814), Code (DM200) |

### Erreurs PLC (section 1.2.4)
| Code | Signification |
|------|--------------|
| E0   | Relay Error – flag/DM invalide |
| E1   | Command Error – commande non reconnue |
| E2   | Program Error – firmware perdu |
| E3   | Hardware Error – remplacer contrôleur |
| E4   | Write Protected |
| E5   | Base Unit Error |

---

## Interface utilisateur

### Onglet « Handling »
- Sélection slot (1-9) et niveau (1-n) + bouton **Appliquer position**
- Boutons **Reset**, **Activer**, **Désactiver** le système de handling
- Gestion porte : Ouvrir / Fermer / Terminer accès
- Commandes plaques : Import, Export, Pick, Place, Set/Get Xfer, BCR
- Agitateur ON/OFF
- Accès court numéroté (WR DM10/DM15)

### Onglet « Environnement »
- Lecture valeur actuelle + modification consigne pour :
  - Température (°C, résolution 0.1°C)
  - Humidité relative (% RH, résolution 0.1%)
  - CO₂ (% vol, résolution 0.01%)
  - N₂ (% vol, résolution 0.1%)

### Onglet « Statut »
- Lecture des drapeaux : Ready, Error, Handling actif, capteurs pelle/xfer, Plate-Ready, Swap
- Lecture du code erreur DM200

### Polling automatique
Case à cocher **"Polling auto (2 s)"** : toutes les 2 secondes, lit le Ready-Bit
et met à jour les valeurs environnementales dans la barre de statut.

### Journal RS-232
Panneau bas (redimensionnable) avec horodatage et code couleur :
- 🔵 **TX** : bleu – commandes envoyées
- 🟢 **RX** : vert – réponses reçues
- 🔴 **Erreurs** : rouge

---

## Points d'extension courants

1. **Polling rapide en thread** : déplacer `LiconicComm` dans un `QThread` dédié
   pour ne pas bloquer l'UI pendant `waitReady()`.
2. **Base de données de plaques** : ajouter un modèle `QAbstractTableModel`
   qui mappe numéro logique ↔ slot/niveau.
3. **Recettes** : sauvegarder des séquences de commandes dans des fichiers `.ini` ou JSON.
4. **Alarmes** : surveiller le flag d'erreur (1814) en continu et émettre une notification.
