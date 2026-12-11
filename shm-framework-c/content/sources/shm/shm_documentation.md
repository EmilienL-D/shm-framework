# Documentation technique - SHM
**Projet : Auto-Pos**

# 0. Pourquoi utiliser du SHM dans le projet ?

Le projet Auto-Pos repose sur plusieurs processus indépendants, notamment :
- Le traitement des images de la caméra.
- Le contrôle des steppers.
- La gestion de l'interface utilisateur.

Ces processus doivent pouvoir échanger des données en temps réel sans être directement dépendants les uns des autres.

Le **Shared Memory (SHM)** permet de mettre à disposition une zone mémoire commune à plusieurs processus. Chaque processus peut ainsi lire et écrire les données nécessaires à son fonctionnement.

### Avantages dans le projet

- **Communication centralisée :** tous les processus utilisent une même source de données.
- **Faible latence :** les données sont accessibles directement depuis la mémoire partagée, sans passer par un échange réseau ou une communication par messages.
- **Échange de données volumineuses :** possibilité de transmettre des images ou d'autres données binaires.
- **Découplage des modules :** chaque programme utilise le SHM sans avoir besoin de connaître l'implémentation interne des autres programmes.
- **Synchronisation :** les verrous permettent de contrôler les accès concurrents aux variables partagées.

**Choix technique :** la mémoire partagée a été retenue pour centraliser les échanges interprocessus, limiter les coûts de communication et faciliter l'intégration indépendante des différents modules.

## 1. Structure du projet

### 1.1 Organisation des fichiers

| Fichier | Fonction |
|---|---|
| `shm_config.h` / `shm_config.c` | Configuration des variables partagées |
| `shm_manager.h` / `shm_manager.c` | Gestion des segments de mémoire partagée |
| `camera_to_shm_header.h` / `.c` | Interface SHM de la caméra |
| `stepper_to_shm_header.h` / `.c` | Interface SHM des steppers |
| `interface_to_shm_header.h` / `.c` | Interface SHM de l'interface |
| `main.c` | Initialisation, lancement des processus et nettoyage |
| `CMakeLists.txt` | Compilation sous Linux, macOS et Windows |

### 1.2 Architecture

- `main.c` initialise la mémoire partagée.
- `shm_manager.c` crée et gère les segments.
- Chaque module utilise son propre fichier d'interface pour accéder aux variables partagées.
- Le processus principal est responsable de la suppression des segments.

### 1.3 Compilation

```text
cmake -S . -B build
cmake --build build --config Release
```

Tous les exécutables sont placés dans `build/bin`. Les programmes lancés par `main` sont listés dans `links.txt` (un nom d'exécutable par ligne, sans extension).

---

## 2. Configuration - `shm_config.c`

### 2.1 Déclaration des variables

Les variables partagées sont définies dans le tableau `SHARED_VARIABLES`.

Structure d'une déclaration :

```c
const SharedVariable SHARED_VARIABLES[] = {
    {
        "variable_name",
        SHM_TEXT("initial value"),
        DEFAULT_SHM_SIZE,
    },
};
```

| Paramètre | Description |
|---|---|
| `variable_name` | Identifiant de la variable partagée |
| `value` | Valeur écrite lors de l'initialisation (octets) |
| `value_size` | Taille de la valeur initiale en octets |
| `size` | Capacité du segment en octets |

`SHM_TEXT("texte")` fournit à la fois la valeur et sa taille (le caractère de fin `'\0'` est inclus).

Le nombre de variables est limité par `MAX_SHARED_VARIABLES` (défini dans `shm_config.h`). Un dépassement est détecté à la compilation.

### 2.2 Exemple

```c
const SharedVariable SHARED_VARIABLES[] = {
    {
        "temperature",
        SHM_TEXT("0.0"),
        DEFAULT_SHM_SIZE,
    },
    {
        "camera_image",
        SHM_TEXT(""),
        10 * DEFAULT_SHM_SIZE,
    },
};
```

La taille doit être adaptée au volume maximal des données à stocker.

**Attention :** la taille du segment doit inclure l'en-tête de 8 octets.

---

## 3. Gestionnaire - `shm_manager.c`

### 3.1 Dépendances

| Élément | Utilisation |
|---|---|
| `shm_open` + `mmap` (Linux, macOS) | Création et accès aux segments SHM |
| `CreateFileMapping` + `MapViewOfFile` (Windows) | Création et accès aux segments SHM |
| `flock` (Linux, macOS) | Synchronisation des accès |
| `LockFileEx` (Windows) | Synchronisation des accès |
| `stdint.h` | Encodage de la taille des données |
| `getenv`, `GetTempPath` | Dossier temporaire des fichiers de verrouillage |

Le code propre à chaque système est isolé par `#ifdef _WIN32`.

### 3.2 Nommage des segments

Chaque variable possède un segment SHM distinct.

Le nom est généré à partir du nom de la variable (hash FNV-1a 64 bits, écrit sur 16 caractères hexadécimaux) :

```c
hash_name(variable, digest);

snprintf(name, name_size, "%s%s", SHM_PREFIX, digest);
```

Cela permet d'obtenir un nom de segment déterministe, sans utiliser directement le nom de la variable.

### 3.3 Représentation des données

Les données sont des **octets bruts**. Le gestionnaire ne connaît ni leur type ni leur structure : il copie simplement le nombre d'octets demandé.

```c
shm_write("temperature", data, size);

shm_read("temperature", buffer, buffer_size, &size);
```

Chaque module décide de la manière d'interpréter ces octets (texte, nombre, structure, image encodée...). La taille de la donnée doit respecter la capacité du segment.

### 3.4 Structure d'un segment

Chaque segment est organisé de la manière suivante :

| Zone | Taille | Contenu |
|---|---|---|
| En-tête | 8 octets | Taille des données |
| Données | Variable | Octets bruts |

La constante utilisée est :

```c
#define HEADER_SIZE 8
```

L'en-tête utilise un entier non signé de 64 bits, encodé en little-endian quel que soit le système :

```c
write_size(memory, size);
size = read_size(memory);
```

La taille enregistrée permet au processus lecteur de déterminer précisément le nombre d'octets à récupérer.

### 3.5 Synchronisation

Chaque variable possède son propre fichier de verrouillage.

Les fichiers sont stockés dans le dossier temporaire du système, sous `physproj_locks`.

Les opérations de lecture et d'écriture sont protégées par ce verrou :

```c
lock_acquire(variable, &lock);
/* SHM operation */
lock_release(&lock);
```

Le verrou est :
- Bloquant : le processus attend sa disponibilité.
- Spécifique à une variable : les opérations sur des variables différentes peuvent s'effectuer indépendamment.
- Utilisé aussi bien en lecture qu'en écriture.

### 3.6 Gestion des processus

Le PID du processus courant est mémorisé :

```c
static unsigned long current_pid = 0;
```

La fonction `check_process()` vérifie si le processus a changé.

En cas de changement, notamment après un `fork`, les connexions SHM héritées sont fermées et le cache local est réinitialisé.

Cela évite de réutiliser des connexions ouvertes par un autre processus.

---

## 4. Fonctions du gestionnaire

Les fonctions publiques du gestionnaire sont les suivantes :

| Fonction | Rôle |
|---|---|
| `shm_initialize()` | Crée et initialise tous les segments déclarés |
| `shm_read(variable, buffer, buffer_size, &size)` | Lit une variable |
| `shm_write(variable, data, size)` | Écrit une variable |
| `shm_close_all()` | Ferme les connexions locales |
| `shm_unlink_all()` | Supprime les segments créés par le processus principal |
| `shm_last_error()` | Retourne le message de la dernière erreur |

Toutes les fonctions retournent `0` en cas de succès et `-1` en cas d'échec (sauf `shm_close_all()` et `shm_last_error()`).

### 4.1 Initialisation - `shm_initialize()`

- Vérifie l'état du gestionnaire.
- Crée le dossier des verrous.
- Crée un segment pour chaque variable déclarée.
- Écrit la valeur initiale.
- Enregistre les segments créés pour permettre leur suppression ultérieure.

Une erreur pendant l'initialisation entraîne le nettoyage des segments créés pendant cette tentative.

### 4.2 Lecture - `shm_read()`

1. Vérifie que la variable est déclarée.
2. Acquiert son verrou.
3. Ouvre le segment si nécessaire.
4. Lit la taille depuis l'en-tête.
5. Vérifie que cette taille est valide et tient dans le buffer fourni.
6. Copie les données dans le buffer.
7. Libère le verrou et retourne la taille lue.

### 4.3 Écriture - `shm_write()`

1. Vérifie que la variable est déclarée.
2. Acquiert le verrou.
3. Ouvre le segment si nécessaire.
4. Vérifie que la donnée tient dans le segment.
5. Écrit les données.
6. Met à jour l'en-tête avec la nouvelle taille.
7. Libère le verrou.

### 4.4 Fermeture et suppression

Deux opérations distinctes sont utilisées :

| Opération | Fonction | Effet |
|---|---|---|
| Fermeture | `shm_close_all()` | Ferme les connexions du processus |
| Suppression | `shm_unlink_all()` | Supprime les segments SHM |

`shm_close_all()` ne supprime pas les segments.

`shm_unlink_all()` doit être appelé uniquement par le processus principal, après la terminaison des processus enfants.

Sous Windows, un segment disparaît automatiquement lorsque le dernier processus qui l'utilise le ferme.

---

## 5. Interface des modules

### 5.1 Principe

Chaque module dispose d'un fichier d'interface dédié.

Ces fichiers fournissent des fonctions simplifiées pour accéder aux variables partagées.

L'objectif est de ne pas exposer directement les fonctions de `shm_manager.c` aux programmes utilisateurs.

### 5.2 Fonctions d'accès

L'interface repose sur deux opérations :

| Fonction | Rôle |
|---|---|
| `get(variable, buffer, buffer_size, &size)` | Récupère la valeur d'une variable |
| `set(variable, value, size)` | Modifie la valeur d'une variable |

Exemple d'utilisation :

```c
#include "camera_to_shm_header.h"

char temperature[32];
size_t size;

set("temperature", "25.5", sizeof("25.5"));

get("temperature", temperature, sizeof(temperature), &size);
```

Les noms de variables utilisés doivent correspondre à ceux déclarés dans `SHARED_VARIABLES`.

---

## 6. Gestion des images

### 6.1 Principe

Les images sont stockées sous forme d'octets, comme toutes les autres données.

Une image est généralement encodée (par exemple au format JPEG) avant d'être écrite dans le SHM.

### 6.2 Écriture

```c
/* encoded_image / encoded_size : image déjà encodée (JPEG...) */
set("camera_image", encoded_image, encoded_size);
```

### 6.3 Lecture

```c
unsigned char image_data[10 * 1024 * 1024];
size_t image_size;

get("camera_image", image_data, sizeof(image_data), &image_size);
```

### 6.4 Dimensionnement

La capacité du segment doit être suffisante pour contenir les données.

Pour une image, la taille dépend notamment :
- De sa résolution.
- Du format de compression.
- De son contenu.

Une erreur est retournée (`-1`) lorsque les données dépassent la capacité disponible.

---

## 7. Cycle de vie du SHM

### 7.1 Ordre d'exécution

```text
main
  |
  v
shm_initialize()
  |
  v
Lancement des processus enfants
  |
  v
Utilisation du SHM
  |
  v
Arrêt des processus enfants
  |
  v
shm_unlink_all()
  |
  v
Fin du programme
```

### 7.2 Règles d'utilisation

- Initialiser le SHM avant de lancer les processus enfants.
- Déclarer toutes les variables dans `SHARED_VARIABLES`.
- Ne pas créer manuellement de segments depuis les modules utilisateurs.
- Utiliser les fonctions `get()` et `set()` des interfaces.
- Ne pas appeler `shm_unlink_all()` depuis un processus enfant.
- Attendre la terminaison des processus enfants avant de supprimer les segments.

---

## 8. Gestion des erreurs

Les erreurs sont signalées par un code de retour `-1`. Le message correspondant est disponible avec `shm_last_error()`.

| Erreur | Cause possible |
|---|---|
| `Variable '...' not declared` | Variable non déclarée dans `SHARED_VARIABLES` |
| `Shared memory segment '...' already exists` | Segment portant déjà le nom attendu |
| `Shared memory is already initialized` | Segments déjà initialisés par ce processus |
| `Invalid data size` | Taille invalide dans l'en-tête du segment |
| `Data too large` | Donnée trop volumineuse pour le segment |
| `Buffer too small` | Buffer de lecture trop petit pour la donnée |
| `Unable to open shared memory segment` | Segment SHM inexistant lors de la connexion |

**Remarque :** les données sont copiées telles quelles. Un processus qui lit une variable doit connaître son format et vérifier la taille reçue avant de l'interpréter.
