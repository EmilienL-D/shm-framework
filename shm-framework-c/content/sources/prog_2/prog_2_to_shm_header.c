/*
prog_2_to_shm_header.c

Communication interface between programs.

The variables are declared in shm/shm_config.c and are shared by all the programs.
Access them with get(variable_name, &value) and set(variable_name, &new_value).
*/


/* SECTION 0 : SHM INTERFACE IMPORT */

#include "prog_2_to_shm_header.h"
#include "shm/shm_manager.h"


/* SECTION 1 : ACCESS FUNCTIONS */

int get(const char *variable_name, void *value)
{
    /* Return the value of a shared variable. */

    return shm_get(variable_name, value);
}


int set(const char *variable_name, const void *new_value)
{
    /* Modify the value of a shared variable. */

    return shm_set(variable_name, new_value);
}
