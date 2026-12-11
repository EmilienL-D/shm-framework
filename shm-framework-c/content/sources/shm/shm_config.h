#ifndef SHM_CONFIG_H
#define SHM_CONFIG_H

#include <stddef.h>

#define DEFAULT_SHM_SIZE (1024 * 1024)  /* 1 Mo */

#define SHM_PREFIX "shm_space"

/* Maximum number of variables that can be declared in SHARED_VARIABLES. */
#define MAX_SHARED_VARIABLES 64

/*
Values are stored as raw bytes.
SHM_TEXT() gives a text value and its size (including the '\0' terminator).
*/
#define SHM_TEXT(text) (text), sizeof(text)

typedef struct {
    const char *name;
    const void *value;
    size_t value_size;
    size_t size;
} SharedVariable;

extern const SharedVariable SHARED_VARIABLES[];
extern const size_t SHARED_VARIABLES_COUNT;

#endif
