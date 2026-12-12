#ifndef SHM_MANAGER_H
#define SHM_MANAGER_H

/*
Every function returns 0 on success and -1 on failure.
A message describing the problem is then printed on stderr.
*/

int shm_create(void);
void shm_destroy(void);

int shm_get(const char *variable_name, void *value);
int shm_set(const char *variable_name, const void *new_value);

#endif
