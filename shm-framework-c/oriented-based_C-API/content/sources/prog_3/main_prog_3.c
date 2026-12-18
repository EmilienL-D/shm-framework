#include <stdio.h>

#include "shm.h"

int main(void)
{
    const unsigned char sample_image[] = {
        255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255
    };
    SHM shm = SHM_INITIALIZER;
    SHMValue temperature = SHM_DOUBLE(23.75);
    SHMValue active = SHM_BOOL(1);
    SHMValue value;
    SHMValue image;

    printf("[PROG 3] Connecting to SHM 'metrics'...\n");
    if (SHM_connect(&shm, "metrics") != 0) return 1;

    if (shm.set(&shm, "temperature", temperature) != 0 ||
        shm.set(&shm, "active", active) != 0 ||
        shm.set(&shm, "image",
                SHM_BYTES_VALUE(sample_image, sizeof(sample_image))) != 0) {
        shm.close(&shm);
        return 1;
    }
    value = shm.get(&shm, "temperature");
    image = shm.get(&shm, "image");
    if (value.type != SHM_TYPE_DOUBLE || image.type != SHM_TYPE_BYTES) {
        SHM_value_free(&image);
        shm.close(&shm);
        return 1;
    }

    printf("[PROG 3] temperature = %.2f\n", value.as.real);
    printf("[PROG 3] transferred %zu image bytes.\n", image.as.bytes.size);
    printf("[PROG 3] metrics updated in the independent 'metrics' SHM.\n");
    SHM_value_free(&image);
    return shm.close(&shm) != 0;
}
