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
- **Échange de données volumineuses :** possibilité de transmettre des images ou d'autres tableaux de données.
- **Découplage des modules :** chaque programme utilise le SHM sans avoir besoin de connaître l'implémentation interne des autres programmes.
- **Synchronisation :** un verrou contrôle les accès concurrents aux variables partagées.

**Choix technique :** la mémoire partagée est une simple structure C. Les variables sont typées et accessibles par leur nom, sans conversion des données.

## 1. Structure du projet

### 1.1 Organisation des fichiers

| Fichier | Fonction |
|---|---|
| `shm_config.h` / `shm_config.c` | Structure partagée, valeurs initiales et table des variables |
| `shm_manager.h` / `shm_manager.c` | Création, accès et suppression de la mémoire partagée |
| `prog_X_to_shm_header.h` / `.c` | Interface SHM du programme X (`get` et `set`) |
| `main.c` | Initialisation, lancement des processus et nettoyage |
| `CMakeLists.txt` | Compilation sous Linux, macOS et Windows |

### 1.2 Architecture

- `main.c` crée la mémoire partagée.
- Chaque programme y accède avec `get` et `set` via son fichier d'interface.
- Le processus principal est responsable de la suppression de la mémoire partagée.

### 1.3 Compilation

```text
cmake -S . -B build
cmake --build build --config Release
```

Tous les exécutables sont placés dans `build/bin`. Les programmes lancés par `main` sont listés dans `links.txt` (un nom d'exécutable par ligne, sans extension).

---

## 2. Configuration - `shm_config`

### 2.1 La structure `SharedData`

La mémoire partagée est une seule structure, déclarée dans `shm_config.h` :

```c
typedef struct {
    int variable_1;
    char variable_2[32];
    double variable_3[3];
    struct {
        double x;
        double y;
    } variable_4;
} SharedData;
```

Chaque variable a son propre type. Sa taille est fixée à la compilation : un tableau doit donc être dimensionné pour le volume maximal des données à stocker.

**Attention :** tous les programmes doivent être compilés avec la même définition de `SharedData`.

### 2.2 Valeurs initiales

Les valeurs écrites à la création de la mémoire partagée sont définies dans `shm_config.c` :

```c
const SharedData INITIAL_VALUES = {
    .variable_1 = 1,
    .variable_2 = "two",
};
```

Les variables non renseignées valent 0.

### 2.3 Table des variables

La table `VARIABLES` associe le nom de chaque variable à sa position dans la structure :

```c
const Variable VARIABLES[] = {
    VARIABLE(variable_1),
    VARIABLE(variable_2),
};
```

| Champ | Description |
|---|---|
| `name` | Nom de la variable, utilisé avec `get` et `set` |
| `offset` | Position de la variable dans la structure (en octets) |
| `size` | Taille de la variable (en octets) |

La macro `VARIABLE(nom)` calcule `offset` et `size` avec `offsetof` et `sizeof` : il n'y a aucun indice à écrire à la main.

### 2.4 Ajouter une variable

1. Ajouter le champ dans `SharedData` (`shm_config.h`).
2. Ajouter sa valeur initiale dans `INITIAL_VALUES` (`shm_config.c`), si besoin.
3. Ajouter `VARIABLE(nom)` dans `VARIABLES` (`shm_config.c`).

---

## 3. Gestionnaire - `shm_manager`

### 3.1 Dépendances

| Élément | Utilisation |
|---|---|
| `shm_open` + `mmap` (Linux, macOS) | Création et accès à la mémoire partagée |
| `CreateFileMapping` + `MapViewOfFile` (Windows) | Création et accès à la mémoire partagée |
| `sem_open` (Linux, macOS) | Verrou |
| `CreateMutex` (Windows) | Verrou |

Le code propre à chaque système est isolé par `#ifdef _WIN32`.

### 3.2 Segment et verrou

Il n'y a qu'un seul segment, qui contient toute la structure `SharedData`, et un seul verrou.

Leurs noms sont déduits de `SHM_NAME` (défini dans `shm_config.h`) : `SHM_NAME` pour le segment et `SHM_NAME_lock` pour le verrou.

### 3.3 Synchronisation

Chaque lecture et chaque écriture est protégée par le verrou :

```c
lock_acquire();
memcpy(...);
lock_release();
```

Le verrou est bloquant : le processus attend sa disponibilité.

---

## 4. Fonctions du gestionnaire

| Fonction | Rôle |
|---|---|
| `shm_create()` | Crée la mémoire partagée et écrit les valeurs initiales |
| `shm_destroy()` | Supprime la mémoire partagée |
| `shm_get(nom, &valeur)` | Lit une variable |
| `shm_set(nom, &valeur)` | Écrit une variable |

Les fonctions retournent `0` en cas de succès et `-1` en cas d'échec. Un message est alors affiché sur `stderr`.

### 4.1 Création - `shm_create()`

Appelée une seule fois par le processus principal, avant le lancement des autres programmes.

Une erreur est retournée si la mémoire partagée existe déjà (une instance précédente est peut-être encore active).

### 4.2 Lecture et écriture - `shm_get()` et `shm_set()`

1. Recherche la variable dans `VARIABLES`.
2. Ouvre la mémoire partagée si ce n'est pas déjà fait.
3. Acquiert le verrou.
4. Copie `size` octets depuis ou vers la position `offset`.
5. Libère le verrou.

Le type de la valeur n'est pas vérifié : il faut passer l'adresse d'une variable du **même type** que celui déclaré dans `SharedData`.

```c
int variable_1;
double variable_3[3];

get("variable_1", &variable_1);
set("variable_3", variable_3);
```

Une chaîne de caractères ou un tableau est passé directement (sans `&`).

### 4.3 Suppression - `shm_destroy()`

Appelée uniquement par le processus principal, après la terminaison des processus enfants.

Sous Windows, la mémoire partagée disparaît automatiquement lorsque le dernier processus qui l'utilise la ferme.

---

## 5. Interface des programmes

Chaque programme dispose de son fichier `prog_X_to_shm_header`.

Il fournit deux fonctions :

| Fonction | Rôle |
|---|---|
| `get(nom, &valeur)` | Récupère la valeur d'une variable |
| `set(nom, &valeur)` | Modifie la valeur d'une variable |

Les noms utilisés doivent correspondre à ceux de `VARIABLES`.

---

## 6. Gestion des images

Une image se déclare comme un tableau dans `SharedData` :

```c
unsigned char camera_image[1920 * 1080];
```

Sa taille doit être suffisante pour contenir la plus grande image à transmettre.

---

## 7. Cycle de vie du SHM

```text
main
  |
  v
shm_create()
  |
  v
Lancement des processus enfants
  |
  v
Utilisation du SHM (get / set)
  |
  v
Arrêt des processus enfants
  |
  v
shm_destroy()
  |
  v
Fin du programme
```

### Règles d'utilisation

- Créer la mémoire partagée avant de lancer les processus enfants.
- Déclarer toutes les variables dans `SharedData` et dans `VARIABLES`.
- Utiliser uniquement `get` et `set` dans les programmes.
- Ne pas appeler `shm_destroy()` depuis un processus enfant.
- Si le processus principal est arrêté brutalement, la mémoire partagée n'est pas supprimée. Sous Linux, supprimer les fichiers `shm_space` et `sem.shm_space_lock` de `/dev/shm`.

---

## 8. Gestion des erreurs

| Erreur | Cause possible |
|---|---|
| `Variable '...' not declared` | Variable absente de `VARIABLES` |
| `Shared memory already exists` | Une instance précédente est encore active, ou n'a pas été nettoyée |
| `Unable to open shared memory` | Le programme principal n'est pas lancé |
