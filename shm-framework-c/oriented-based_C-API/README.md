# API C orientée objet pour la mémoire partagée

Cette API fournit un objet `SHM` par mémoire partagée. Chaque objet gère son
propre espace nommé et son schéma : plusieurs SHM indépendants peuvent donc
coexister avec des variables différentes. Elle n'utilise que les API natives
de mémoire partagée et de synchronisation du système.

## Utilisation

```c
#include "shm.h"
#include <stdio.h>

int main(void)
{
    const SHMVariable schema[] = {
        SHM_VARIABLE("counter", SHM_INT(0)),
        SHM_VARIABLE("temperature", SHM_DOUBLE(20.5)),
        SHM_VARIABLE("ready", SHM_BOOL(0)),
        SHM_VARIABLE("label", SHM_STRING("starting"))
    };
    SHM shm = SHM_INITIALIZER;
    SHMValue value;
    SHMValue counter = SHM_INT(12);

    if (SHM_create(&shm, "sensor", schema, 4) != 0) return 1;
    if (shm.set(&shm, "counter", counter) != 0) {
        shm.destroy(&shm);
        return 1;
    }
    value = shm.get(&shm, "counter");
    if (value.type != SHM_TYPE_INT) {
        shm.destroy(&shm);
        return 1;
    }
    printf("%lld\n", (long long)value.as.integer);
    return shm.destroy(&shm) != 0;
}
```

Le processus propriétaire appelle `SHM_create` une fois avec le schéma complet.
Ce schéma reste fixe pendant toute la durée de vie du SHM. Les autres processus
appellent `SHM_connect` avec le même identifiant, puis utilisent `get` et `set` :

```c
SHM client = SHM_INITIALIZER;
SHMValue value;
SHMValue counter = SHM_INT(13);

if (SHM_connect(&client, "sensor") != 0) return 1;
value = client.get(&client, "counter");
if (value.type != SHM_TYPE_INT) {
    client.close(&client);
    return 1;
}
if (client.set(&client, "counter", counter) != 0) {
    client.close(&client);
    return 1;
}
client.close(&client);
```

En C, l'objet doit être passé explicitement à ses méthodes avec `&shm`.
`get` retourne un `SHMValue` : contrôlez son champ `type` avant de lire sa
valeur (`as.integer`, `as.real`, `as.boolean` ou `as.string`). En cas d'erreur,
son type est `SHM_TYPE_ERROR`. `set` reçoit un `SHMValue` par valeur et renvoie
0 en cas de succès ou -1 en cas d'erreur.

`set` n'autorise pas de changer le type déclaré et aucune variable ne peut être
ajoutée ou supprimée après la création. Chaque variable possède son propre
verrou : les opérations sur des variables distinctes du même SHM ne se
bloquent donc pas mutuellement. Les accès concurrents à la même variable sont
sérialisés. Le tableau accepte jusqu'à 64 variables, des noms de 63 caractères
au plus et des chaînes de 255 octets au plus. Les types pris en charge sont
`int64_t`, `double`, booléen, chaîne C et données binaires. Les identifiants
SHM contiennent uniquement des lettres, chiffres, `_` et `-`.

## Images et données binaires

Déclarez une capacité maximale en octets pour chaque variable binaire. Les
octets sont stockés dans un segment dédié, sans agrandir les valeurs scalaires.
Une variable binaire est initialement vide.

```c
const SHMVariable schema[] = {
    SHM_BYTES_VARIABLE("image", 1920u * 1080u * 3u)
};
SHM shm = SHM_INITIALIZER;
unsigned char image[] = { 255, 0, 0, 0, 255, 0 }; /* 2 pixels RGB */
SHMValue copy;

if (SHM_create(&shm, "camera", schema, 1) != 0) return 1;
if (shm.set(&shm, "image", SHM_BYTES_VALUE(image, sizeof(image))) != 0) {
    shm.destroy(&shm);
    return 1;
}
copy = shm.get(&shm, "image");
if (copy.type != SHM_TYPE_BYTES) {
    shm.destroy(&shm);
    return 1;
}
/* Utiliser copy.as.bytes.data et copy.as.bytes.size. */
SHM_value_free(&copy);
return shm.destroy(&shm) != 0;
```

`SHM_BYTES_VALUE(pointeur, taille)` décrit un tampon existant sans en prendre
possession ; `set` copie son contenu dans le SHM. `get` alloue et retourne une
copie indépendante, accessible en lecture via `as.bytes.data` et `as.bytes.size`.
Appelez `SHM_value_free(&valeur)` après chaque lecture binaire, avant de
réaffecter la valeur. Ne copiez pas une valeur binaire possédée pour la libérer
plusieurs fois. Une variable binaire vide a une taille de 0 ; pour la vider,
utilisez `SHM_BYTES_VALUE(NULL, 0)`. Les écritures dépassant la capacité
déclarée sont refusées.

La capacité est fixée à la création ; la taille réalisable dépend de la
mémoire partagée disponible et des limites du système. Sur Linux, l'espace du
segment binaire est réservé à sa création. L'API ne connaît pas le format des
données : les programmes doivent convenir séparément du format, des dimensions
et des métadonnées de l'image. Chaque appel est protégé par le verrou de la
variable, mais une suite de plusieurs appels n'est pas une transaction.

Seul l'objet créateur peut appeler `destroy`, et seulement après l'arrêt des
clients. Un client ferme son accès avec `close`. Les erreurs sont signalées sur
`stderr` ; `set`, `close` et `destroy` renvoient -1 en cas d'échec.

## Compilation et tests

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/main
```

`main` lit les exécutables listés dans `links.txt`, crée deux SHM (`demo` et
`metrics`) avec des schémas différents, lance les trois programmes puis attend
leur fin avant de détruire les SHM. `prog_1` met à jour le compteur et le
message de `demo`, `prog_2` lit ces valeurs puis modifie son statut, et
`prog_3` met à jour les mesures et transfère un petit exemple RGB dans `metrics`.
Chaque programme se connecte explicitement à la SHM dont il a besoin.

Arborescence principale :

```text
main.c
links.txt
content/sources/
  shm/shm.h
  shm/shm.c
  prog_1/main_prog_1.c
  prog_2/main_prog_2.c
  prog_3/main_prog_3.c
tests/test_shm.c
```
