
#include "shm_config.h"


/* Everything here is for illustrative purposes. */

const SharedVariable SHARED_VARIABLES[] = {
    {
        "variable_1",
        SHM_TEXT("1"),
        DEFAULT_SHM_SIZE,
    },

    {
        "variable_2",
        SHM_TEXT("two"),
        DEFAULT_SHM_SIZE,
    },

    {
        "variable_4",
        SHM_TEXT("{\"key\": \"value\"}"),
        DEFAULT_SHM_SIZE,
    },

    {
        "variable_3",
        SHM_TEXT("[1, \"a\"]"),
        DEFAULT_SHM_SIZE,
    },
};

const size_t SHARED_VARIABLES_COUNT = sizeof(SHARED_VARIABLES) / sizeof(SHARED_VARIABLES[0]);

/* Compilation fails here if there are more variables than MAX_SHARED_VARIABLES. */
typedef char shared_variables_limit[(sizeof(SHARED_VARIABLES) / sizeof(SHARED_VARIABLES[0]) <= MAX_SHARED_VARIABLES) ? 1 : -1];
