#include <stdio.h>

#include "shm.h"

int main(void)
{
    const unsigned char sample_image[] = { 0x89, 0x50, 0x4e, 0x47 };
    SHM shm = SHM_INITIALIZER;
    SHMValue temperature = SHM_DOUBLE(23.75);
    SHMValue active = SHM_BOOL(1);
    SHMValue value;
    unsigned char received_image[sizeof(sample_image)];
    size_t image_size;

    printf("[PROG 3] Connecting to SHM 'metrics'...\n");
    if (SHM_connect(&shm, "metrics") != 0) return 1;

    if (shm.set(&shm, "temperature", &temperature) != 0 ||
        shm.set(&shm, "active", &active) != 0 ||
        shm.get(&shm, "temperature", &value) != 0 ||
        value.type != SHM_TYPE_DOUBLE ||
        shm.set_bytes(&shm, "image", sample_image,
                      sizeof(sample_image)) != 0 ||
        shm.get_bytes(&shm, "image", received_image,
                      sizeof(received_image), &image_size) != 0) {
        shm.close(&shm);
        return 1;
    }

    printf("[PROG 3] temperature = %.2f\n", value.as.real);
    printf("[PROG 3] transferred %zu image bytes.\n", image_size);
    printf("[PROG 3] metrics updated in the independent 'metrics' SHM.\n");
    return shm.close(&shm) != 0;
}
