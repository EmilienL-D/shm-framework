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
        { "counter", SHM_INT(0) },
        { "temperature", SHM_DOUBLE(20.5) },
        { "ready", SHM_BOOL(0) },
        { "label", SHM_STRING("starting") }
    };
    SHM shm = SHM_INITIALIZER;
    SHMValue value;
    SHMValue counter = SHM_INT(12);

    if (SHM_create(&shm, "sensor", schema, 4) != 0) return 1;
    if (shm.set(&shm, "counter", &counter) != 0) return 1;
    if (shm.get(&shm, "counter", &value) != 0) return 1;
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
if (client.get(&client, "counter", &value) != 0) return 1;
if (client.set(&client, "counter", &counter) != 0) return 1;
client.close(&client);
```

`set` n'autorise pas de changer le type déclaré et aucune variable ne peut être
ajoutée ou supprimée après la création. Chaque variable possède son propre
verrou : les opérations sur des variables distinctes du même SHM ne se
bloquent donc pas mutuellement. Les accès concurrents à la même variable sont
sérialisés. Le tableau accepte jusqu'à 64 variables, des noms de 63 caractères
au plus et des chaînes de 255 octets au plus. Les types pris en charge sont
`int64_t`, `double`, booléen et chaîne C. Les identifiants SHM contiennent
uniquement des lettres, chiffres, `_` et `-`.

Seul l'objet créateur peut appeler `destroy`, et seulement après l'arrêt des
clients. Un client ferme son accès avec `close`. Les méthodes renvoient 0 en
cas de succès et -1 en cas d'erreur, également signalée sur `stderr`.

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
`prog_3` met à jour les mesures dans `metrics`. Chaque programme se connecte
explicitement à la SHM dont il a besoin.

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
