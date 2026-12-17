#include "shm_config.h"


/* Value of each variable when the shared memory is created (the others start at 0). */

const SharedData INITIAL_VALUES = {
    .variable_1 = 1,
    .variable_2 = "two",
    .variable_3 = {1.0, 2.0, 3.0},
    .variable_4 = {1.5, 2.5},
};


/* Declare here every variable of SharedData, so that it can be accessed by its name. */

#define VARIABLE(name) { #name, offsetof(SharedData, name), sizeof(((SharedData *)0)->name) }

const Variable VARIABLES[] = {
    VARIABLE(variable_1),
    VARIABLE(variable_2),
    VARIABLE(variable_3),
    VARIABLE(variable_4),
};

const size_t VARIABLES_COUNT = sizeof(VARIABLES) / sizeof(VARIABLES[0]);
