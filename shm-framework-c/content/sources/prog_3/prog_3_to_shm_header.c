/*
prog_3_to_shm_header.c

Communication interface between programs.

The variables below are EXAMPLES.
Each program must declare its own global variables here, intended to be shared with other programs.

Later, only the functions at the bottom of this file will need to be modified
to communicate with shared memory (SHM).
*/


/* SECTION 0 : SHM INTERFACE IMPORT */

#include <stdio.h>
#include <string.h>

#include "prog_3_to_shm_header.h"
#include "shm/shm_manager.h"


/* SECTION 1 : VARIABLES TO BE SHARED (declare them here as global variables) */

#define VARIABLE_SIZE 256

typedef struct {
    const char *name;
    char value[VARIABLE_SIZE];
    size_t size;
} Variable;

/* A value is stored as raw bytes. TEXT_VARIABLE() declares a text (with its '\0' terminator). */
#define TEXT_VARIABLE(name, text) { (name), text, sizeof(text) }

static Variable variables[] = {
    TEXT_VARIABLE("variable_1", "20.0"),
    TEXT_VARIABLE("variable_2", "two"),
    TEXT_VARIABLE("variable_3", "[1, \"a\"]"),
    TEXT_VARIABLE("variable_4", "{\"key\": \"value\"}"),
};


/* SECTION 2 : ACCESS FUNCTIONS (currently local, later connected to SHM) */

static Variable *find_variable(const char *variable_name)
{
    size_t i;

    for (i = 0; i < sizeof(variables) / sizeof(variables[0]); i++) {

        if (strcmp(variables[i].name, variable_name) == 0) {
            return &variables[i];
        }
    }

    return NULL;
}


static int get_local(const Variable *variable, void *buffer, size_t buffer_size, size_t *size)
{
    if (variable->size > buffer_size) {
        fprintf(stderr, "Buffer too small for: %s\n", variable->name);
        return -1;
    }

    memcpy(buffer, variable->value, variable->size);

    if (size != NULL) {
        *size = variable->size;
    }

    return 0;
}


static int set_local(Variable *variable, const void *new_value, size_t size)
{
    if (size > VARIABLE_SIZE) {
        fprintf(stderr, "Value too large for: %s\n", variable->name);
        return -1;
    }

    memcpy(variable->value, new_value, size);
    variable->size = size;

    return 0;
}


int get(const char *variable_name, void *buffer, size_t buffer_size, size_t *size)
{
    /* Return the value of a global variable. */

    Variable *variable = find_variable(variable_name);

    if (variable == NULL) {
        fprintf(stderr, "Unknown variable: %s\n", variable_name);
        return -1;
    }

    return get_local(variable, buffer, buffer_size, size);  /* only during the local development phase */
    /* return shm_read(variable_name, buffer, buffer_size, size); */  /* later to connect to shared memory */
}


int set(const char *variable_name, const void *new_value, size_t size)
{
    /* Modify the value of a global variable. */

    Variable *variable = find_variable(variable_name);

    if (variable == NULL) {
        fprintf(stderr, "Unknown variable: %s\n", variable_name);
        return -1;
    }

    return set_local(variable, new_value, size);  /* only during the local development phase */
    /* return shm_write(variable_name, new_value, size); */  /* later to connect to shared memory */
}
