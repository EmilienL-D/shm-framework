#ifndef SHM_MANAGER_H
#define SHM_MANAGER_H

#include <stddef.h>

/*
Every function returns 0 on success and -1 on failure.
After a failure, shm_last_error() returns a message describing the problem.
*/

int shm_initialize(void);
int shm_read(const char *variable, void *buffer, size_t buffer_size, size_t *size);
int shm_write(const char *variable, const void *data, size_t size);
void shm_close_all(void);
int shm_unlink_all(void);

const char *shm_last_error(void);

#endif
