#include <inttypes.h>
#include <stdio.h>

#include "shm.h"

int main(void)
{
    SHM shm = SHM_INITIALIZER;
    SHMValue value;
    SHMValue message = SHM_STRING("Updated by program 1");

    printf("[PROG 1] Connecting to SHM 'demo'...\n");
    if (SHM_connect(&shm, "demo") != 0) return 1;

    if (shm.get(&shm, "counter", &value) != 0 ||
        value.type != SHM_TYPE_INT) {
        shm.close(&shm);
        return 1;
    }

    value.as.integer++;
    if (shm.set(&shm, "counter", &value) != 0 ||
        shm.set(&shm, "message", &message) != 0) {
        shm.close(&shm);
        return 1;
    }

    printf("[PROG 1] counter = %" PRId64 "\n", value.as.integer);
    printf("[PROG 1] message updated.\n");
    return shm.close(&shm) != 0;
}
