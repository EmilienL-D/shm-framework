#include <inttypes.h>
#include <stdio.h>

#include "shm.h"

int main(void)
{
    SHM shm = SHM_INITIALIZER;
    SHMValue counter;
    SHMValue message;
    SHMValue status = SHM_STRING("read by program 2");

    printf("[PROG 2] Connecting to SHM 'demo'...\n");
    if (SHM_connect(&shm, "demo") != 0) return 1;

    if (shm.get(&shm, "counter", &counter) != 0 ||
        shm.get(&shm, "message", &message) != 0 ||
        counter.type != SHM_TYPE_INT ||
        message.type != SHM_TYPE_STRING) {
        shm.close(&shm);
        return 1;
    }

    printf("[PROG 2] counter = %" PRId64 "\n", counter.as.integer);
    printf("[PROG 2] message = %s\n", message.as.string);

    if (shm.set(&shm, "status", &status) != 0) {
        shm.close(&shm);
        return 1;
    }
    return shm.close(&shm) != 0;
}
