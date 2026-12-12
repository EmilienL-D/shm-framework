#ifndef SHM_CONFIG_H
#define SHM_CONFIG_H

#include <stddef.h>

#define SHM_NAME "shm_space"


/* Everything here is for illustrative purposes. */

/*
Structure stored in shared memory.
Declare here every variable shared between programs.
*/
typedef struct {
    int variable_1;
    char variable_2[32];
    double variable_3[3];
    struct {
        double x;
        double y;
    } variable_4;
} SharedData;

/* Association between the name of a variable and its place in SharedData. */
typedef struct {
    const char *name;
    size_t offset;
    size_t size;
} Variable;

extern const SharedData INITIAL_VALUES;
extern const Variable VARIABLES[];
extern const size_t VARIABLES_COUNT;

#endif
