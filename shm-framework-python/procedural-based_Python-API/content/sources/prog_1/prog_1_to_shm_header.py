
"""
prog_1_to_shm_header.py

Communication interface between programs.

The variables below are EXAMPLES.
Each program must declare its own global variables here, intended to be shared with other programs.

Later, only the functions at the bottom of this file will need to be modified
to communicate with shared memory (SHM).
"""


# SECTION 0 : SHM INTERFACE IMPORT

from shm.shm_manager import _read, _write


# SECTION 1 : VARIABLES TO BE SHARED (declare them here as global variables)

__variable_1__ = 20.0
__variable_2__ = "two"
__variable_3__ = [1, "a"]
__variable_4__ = {"key": "value"}


# SECTION 2 : ACCESS FUNCTIONS (currently local, later connected to SHM)

def get(variable_name):
    """Return the value of a global variable."""

    if variable_name not in globals():
        raise NameError(f"Unknown variable: {variable_name}")

    return globals()[variable_name]  # only during the local development phase
    # return _read(variable_name)  # later to connect to shared memory


def set(variable_name, new_value):
    """Modify the value of a global variable."""

    if variable_name not in globals():
        raise NameError(f"Unknown variable: {variable_name}")

    globals()[variable_name] = new_value  # only during the local development phase
    # _write(variable_name, new_value)  # later to connect to shared memory
