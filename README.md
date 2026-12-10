<div align="center">

# 🎮 GameHub — PS5 Engine

### Le moteur natif Remote Play de GameHub

**Connexion · Décodage · Rendu · Contrôles**

![Statut](https://img.shields.io/badge/Statut-En%20d%C3%A9veloppement-06B6D4?style=for-the-badge)
![PlayStation](https://img.shields.io/badge/PlayStation%205-0070D1?style=for-the-badge&logo=playstation&logoColor=white)
![IPC](https://img.shields.io/badge/IPC-v1-6366F1?style=for-the-badge)

![C](https://img.shields.io/badge/C-A8B9CC?style=flat-square&logo=c&logoColor=black)
![C++](https://img.shields.io/badge/C%2B%2B-00599C?style=flat-square&logo=cplusplus&logoColor=white)
![Qt](https://img.shields.io/badge/Qt%206-41CD52?style=flat-square&logo=qt&logoColor=white)
![CMake](https://img.shields.io/badge/CMake-064F8C?style=flat-square&logo=cmake&logoColor=white)
![FFmpeg](https://img.shields.io/badge/FFmpeg-007808?style=flat-square&logo=ffmpeg&logoColor=white)
![Vulkan](https://img.shields.io/badge/Vulkan-AC162C?style=flat-square&logo=vulkan&logoColor=white)

[Présentation](#-présentation) · [Fonctionnalités](#-fonctionnalités) · [Architecture](#-architecture) · [Développement](#-développement) · [Roadmap](#-roadmap)

</div>

---

> [!IMPORTANT]
> **État du moteur — 10 décembre 2026**
> Le moteur natif prend en charge les sessions PS5 locales et distantes et est intégré à GameHub. La connexion Internet a été testée sur un partage de connexion 4G. Le prochain chantier concerne l'optimisation des performances et les profils de qualité. La distribution autonome Windows reste à finaliser.

## 🌌 Présentation

**GameHub-PS5-Engine** est le moteur natif spécialisé dans la lecture à distance de la PlayStation 5 pour le projet [GameHub](https://github.com/Redcroow/GameHub).

Dérivé de Chiaki-ng, il est adapté aux besoins de GameHub : fonctionner comme un processus supervisé, exposer des commandes et des événements natifs via IPC, et fournir une expérience de streaming intégrée à l'application principale.

Ce dépôt ne constitue pas un second frontend GameHub. Il regroupe la couche technique responsable de la connexion à la console, du transport Remote Play, du décodage et du rendu audiovisuel, des entrées de jeu ainsi que de la fenêtre et de l'overlay de streaming.

## ✨ Fonctionnalités

### Connexion et sessions PS5

- Découverte des consoles sur le réseau local et notifications d'état.
- Authentification PSN, renouvellement sécurisé des identifiants et association Remote Play.
- Réveil de la console, sessions LAN et sessions distantes via PSN.
- Découverte distante asynchrone, vérification de l'identité de la console et rejet des candidats ambigus.
- Négociation réseau distante, annulation et libération contrôlée des ressources.
- Sessions persistantes : le processus reste disponible entre deux connexions normales.
- Notifications réactives de session et de disponibilité vidéo, distinctes de la seule connexion réseau.

La sélection LAN / Internet est orchestrée par GameHub. Le moteur expose les capacités de connexion correspondantes et réalise la négociation. L'état d'alimentation à distance n'est pas annoncé comme connu à partir de la seule liste PSN.

### Pipeline de streaming

| Couche | Fonction |
| :--- | :--- |
| Transport Remote Play | Session locale ou distante, contrôle de congestion et réception des flux |
| Vidéo | Décodage FFmpeg, H.264 / HEVC, accélération matérielle selon disponibilité |
| Rendu | libplacebo, Vulkan en priorité, OpenGL en compatibilité |
| Qualité d'image | Mise à l'échelle, HDR selon compatibilité, réglages d'affichage |
| Audio | Lecture audio et gestion du microphone |
| Entrées | SDL, contrôleurs et commandes de jeu |
| Interface native | Fenêtre de streaming et overlay GameHub en Qt/QML |

Le moteur dispose de profils vidéo configurables, notamment des résolutions de 360p à 1080p et des fréquences de 30 / 60 FPS. Le débit réellement reçu dépend de la console, du réseau et de la négociation. Le rendu peut mettre l'image à l'échelle pour un écran de résolution supérieure ; cela ne signifie pas que le flux Remote Play est nativement en 4K.

### Expérience intégrée

- Fenêtre de streaming gérée en plein écran, avec transfert de premier plan sous Windows.
- Préparation en arrière-plan et ouverture au premier frame réel décodé ; pas d'écran de chargement dédié dans le parcours normal.
- Traitement des demandes de code PIN et des erreurs de session.
- Overlay accessible via **L1 + R1 + L3 + R3** (LB + RB + LS + RS sur une manette Xbox compatible).
- Catégories Audio, Micro, Affichage, Connexion et Quitter.
- Statistiques du flux : débit mesuré, pertes de paquets, images perdues, profondeur de file et âge des images en attente.
- Déconnexion normale ou mise en mode repos de la console, puis retour à GameHub.

## 🏗️ Architecture

```mermaid
flowchart TD
    APP["GameHub · Electron Main"]
    IPC["IPC JSON v1 · stdin / stdout"]
    SVC["Gestion native · découverte / PSN / sessions"]
    RP["Bibliothèque Remote Play"]
    PS5["PlayStation 5"]
    VIDEO["FFmpeg · décodage"]
    RENDER["libplacebo · Vulkan / OpenGL"]
    UI["Qt/QML · streaming et overlay"]
    INPUT["SDL · entrées"]
    APP <--> IPC
    IPC <--> SVC
    SVC <--> RP
    RP <-->|"LAN / Internet"| PS5
    RP --> VIDEO --> RENDER --> UI
    INPUT --> RP
    INPUT --> IPC
```

### Contrat avec GameHub

Le moteur échange des messages JSON délimités par des fins de ligne avec le processus principal de GameHub. Les commandes et notifications sont validées ; les événements transportent des états publics strictement définis. Le protocole est conçu pour la supervision par l'application, et non comme une API réseau publique.

| Domaine | Exemples de commandes / événements |
| :--- | :--- |
| Session | `session.start`, `session.start.remote`, `session.changed` |
| Découverte distante | `remote.refresh`, `remote.status` |
| Entrées | `input.subscribe`, `input.unsubscribe`, `input.changed` |
| Disponibilité vidéo | `videoReady` dans l'état de session connecté |
| Premier plan | Activation locale / distante sous contrôle du processus principal |

Les états des manettes sont suspendus pendant la session de jeu afin de préserver l'exclusivité des entrées. Après la déconnexion, le moteur reprend la publication des commandes de navigation sans redémarrage normal du processus.

### Sécurité et robustesse

- Identifiants PSN stockés par le moteur via le mécanisme natif sécurisé ; pas de transmission des secrets au renderer Electron.
- Vérification de l'identité attendue de la PS5 avant d'utiliser les nouvelles clés issues de l'association distante.
- Délais monotones, annulation des négociations et traitement des réponses négatives.
- Validation et filtrage des échanges IPC et des journaux.
- Décodage matériel avec solutions de repli selon les capacités disponibles.
- En cas d'erreur Vulkan identifiée, signalement au superviseur GameHub, qui peut redémarrer le moteur une fois en OpenGL. Un blocage complet du pilote empêchant la sortie du processus n'est pas couvert par cette seule récupération.

## 📁 Organisation du projet

```text
GameHub-PS5-Engine/
├── gui/
│   ├── include/            # Interfaces C++ du moteur
│   ├── src/                # IPC, PSN, sessions, rendu et entrées
│   │   └── qml/            # Fenêtre et overlay natifs
│   ├── tests/              # Tests natifs et IPC
│   └── CMakeLists.txt
├── lib/
│   ├── include/chiaki/     # Interfaces de la bibliothèque Remote Play
│   └── src/                # Protocole, transport, décodage et logique native
│       └── remote/         # Négociation distante
├── test/                   # Tests de la bibliothèque
├── CMakeLists.txt
└── README.md
```

### Points d'entrée GameHub

| Fichier | Responsabilité |
| :--- | :--- |
| `gui/src/gamehubipc.cpp` | Contrat IPC et orchestration native des sessions gérées |
| `gui/src/psnauthservice.cpp` | Authentification PSN |
| `gui/src/ps5registrationservice.cpp` | Association de la console |
| `gui/src/psnremotediscovery.cpp` | Découverte distante et candidats PSN |
| `gui/src/qmlbackend.cpp` | Gestion des sessions et liaison avec Qt/QML |
| `gui/src/streamsession.cpp` | Session de streaming, audio et entrées |
| `gui/src/qmlmainwindow.cpp` | Pipeline de présentation vidéo et fenêtre native |
| `gui/src/qml/GameHubStreamMenu.qml` | Overlay de streaming |
| `lib/src/remote/holepunch.c` | Négociation réseau distante |
| `lib/src/session.c` | Session Remote Play et validation d'identité |

## 🛠️ Développement

### Environnement de référence

Le développement et les validations actuelles sont réalisés sur Windows, avec Git Bash, MSYS2 / MinGW64, CMake / Ninja, Qt 6, FFmpeg, libplacebo, SDL et les autres dépendances natives déclarées par le projet. Vulkan est la voie principale et OpenGL la voie de compatibilité.

### Récupérer les sources

```bash
git clone --branch develop --recurse-submodules https://github.com/Redcroow/GameHub-PS5-Engine.git
cd GameHub-PS5-Engine
```

### Compiler et tester

Dans un environnement MSYS2 MinGW64 déjà préparé, le cycle de validation courant utilise le répertoire CMake `build` configuré pour le moteur :

```bash
export PATH="/c/msys64/mingw64/bin:$PATH"

cmake --build build --parallel 4
ctest --test-dir build --output-on-failure --no-tests=error
```

> [!NOTE]
> Ces commandes supposent que les dépendances et la configuration CMake initiale sont déjà présentes. L'installation reproductible sur une machine vierge et le packaging des dépendances restent des travaux de finalisation. Il ne s'agit pas encore d'une procédure d'installation complète.

### Utiliser le moteur avec GameHub

La compilation produit actuellement l'exécutable natif `build/gui/chiaki.exe` sous Windows. Ce nom historique est conservé pour la compatibilité avec la supervision existante. Il ne définit pas l'identité du projet.

Dans le dépôt de l'application principale, configurer le chemin du moteur compilé et celui des bibliothèques MinGW64 :

```bash
export GAMEHUB_PS5_ENGINE_ROOT="D:/Code/GameHub-PS5-POC/engine-development/chiaki-ng-gamehub"
export GAMEHUB_PS5_MINGW_BIN="C:/msys64/mingw64/bin"

npm run dev
```

Adapter les chemins à l'installation locale. GameHub lance le moteur, établit l'IPC et gère son arrêt. Les tests PSN réels nécessitent un compte et une console associée ; ne pas publier de jetons, clés, profils utilisateur ou journaux contenant des identifiants sensibles.

### Dernière validation de référence

| Contrôle | Résultat au 10/12/2026 |
| :--- | :--- |
| Compilation native Windows | Réussie |
| CTest natif | 18 / 18 |
| Tests automatisés de l'application associée | 378 / 378 |
| Connexion distante sur réseau 4G | Essai réel réussi |
| Réveil distant | Observé en conditions réelles |
| Premier plan et démarrage intégré | Validés sur les essais utilisateur réalisés |
| CI native GitHub Actions | À mettre en place |

Les tests automatisés couvrent notamment le stockage sécurisé, le PSN, la découverte, la validation d'identité, les délais de négociation et le repli de décodeur. Les résultats d'intégration Electron couvrent également la supervision et le contrat IPC. Les chiffres ci-dessus constituent un bilan daté et non un indicateur temps réel.

## 🗺️ Roadmap

### Intégration native PS5

- [x] Moteur indépendant et protocole IPC v1.
- [x] Découverte, authentification PSN et association.
- [x] Réveil, sessions persistantes et streaming LAN.
- [x] Entrées natives SDL, overlay et gestion des fenêtres.
- [x] Décodage et rendu avec solutions de compatibilité.
- [x] Streaming Internet et contrôle d'identité distant.
- [x] Disponibilité vidéo et transition transparente au démarrage.

### Performances et distribution

- [ ] Audit des profils vidéo, du débit et du contrôle de congestion.
- [ ] Mesures de référence sur réseau local et distant.
- [ ] Optimisation du décodage, du rendu, des files vidéo et de la latence.
- [ ] Support des profils de qualité configurables depuis GameHub.
- [ ] Étude de l'ajustement dynamique du débit en session, selon les capacités réelles du protocole.
- [ ] Validation des performances et de la stabilité.
- [ ] Packaging Windows avec les dépendances natives nécessaires.
- [ ] CI native et documentation de compilation reproductible.
- [ ] Portage Linux étudié séparément.

L'objectif est de maximiser la qualité d'image et la fluidité sans dégrader la réactivité. Les débits élevés seront évalués expérimentalement ; aucun plafond ou niveau de qualité définitif n'est annoncé avant mesure.

## 🌿 Gestion des branches

| Branche | Rôle |
| :--- | :--- |
| `main` | Référence stable du dépôt |
| `develop` | Intégration des chantiers GameHub validés |
| `feature/*` | Développement isolé, fusion après validation |
| `archive/chiaki-ng-main` | Référence historique du code amont conservée |

L'intégration de référence du streaming PS5 sur `develop` est le merge `c291a371`. Les fonctionnalités décrites ici correspondent à cette branche et pas nécessairement à `main`.

## 📜 Origine, crédits et licences

GameHub-PS5-Engine est un moteur adapté à GameHub à partir de [Chiaki-ng](https://github.com/streetpea/chiaki-ng), lui-même issu du projet Chiaki de thestr4ng3r. Merci aux auteurs, mainteneurs et contributeurs des projets d'origine ainsi qu'aux communautés des bibliothèques utilisées, notamment Qt, FFmpeg, libplacebo et SDL.

Ce README présente le projet GameHub et ne remplace ni les notices de copyright ni les conditions de licence applicables au code hérité et aux dépendances. Les fichiers sources conservent leurs identifiants de licence (notamment `LicenseRef-AGPL-3.0-only-OpenSSL` pour des fichiers hérités). Consulter les textes de licence et notices du dépôt pour leurs conditions exactes. L'archive `archive/chiaki-ng-main` conserve la référence historique de l'amont.

GameHub-PS5-Engine est un projet indépendant, non affilié à Sony Interactive Entertainment. PlayStation et les marques citées restent la propriété de leurs titulaires respectifs.

---

<div align="center">

**GameHub-PS5-Engine — La couche native qui donne vie au streaming PS5 de GameHub.**

[Application GameHub](https://github.com/Redcroow/GameHub) · [Redcroow](https://github.com/Redcroow)

</div>
