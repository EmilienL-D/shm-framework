
DEFAULT_SHM_SIZE = 1024 * 1024  # 1 Mo

SHM_PREFIX = "shm_space"

# Everything here is for illustrative purposes.

SHARED_VARIABLES = {
    "variable_1": {
        "value": 1,
        "size": DEFAULT_SHM_SIZE,
    },

    "variable_2": {
        "value": "two",
        "size": DEFAULT_SHM_SIZE,
    },

    "variable_4": {
        "value": {"key": "value"},
        "size": DEFAULT_SHM_SIZE,
    },

    "variable_3": {
        "value": [1, "a"],
        "size": DEFAULT_SHM_SIZE,
    },
}
