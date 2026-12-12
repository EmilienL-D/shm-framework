# shm-framework

Framework to exchange data between independent programs using **shared memory (SHM)**, available in two versions: Python and C.

Each program runs in its own process and reads and writes the shared variables by name, with `get` and `set`.

# 1. Repository content

| Folder | Content |
|---|---|
| `shm-framework-python/` | Python version |
| `shm-framework-c/` | C version (Linux, macOS and Windows) |

Both versions share the same organization:

```text
main                          Initialization, launching, monitoring, cleanup
links.txt                     List of programs to launch
CMakeLists.txt                Build (C version only)
content/sources/
  shm/
    shm_config                Declaration of the shared variables
    shm_manager               Creation, access and removal of the shared memory
    shm_documentation.md      Technical documentation of the version
  prog_1/
    main_prog_1               Program 1
    prog_1_to_shm_header      SHM interface of program 1
  prog_2/                     (same structure)
  prog_3/                     (same structure)
```

The files have the extension `.py` in the Python version, and `.c` (with a `.h` for most of them) in the C version.

# 2. How it works

- **`main`** creates the shared memory, launches the programs listed in `links.txt`, monitors them, then stops them and removes the shared memory.
- **`shm_config`** declares the shared variables and their initial values.
- **`shm_manager`** creates the shared memory and protects every read and write with a lock.
- **`prog_X_to_shm_header`** gives each program two functions, `get` and `set`, without exposing the manager.

**Note:** as soon as one program terminates, `main` stops all the others and cleans the shared memory.

For more details (structure, synchronization, lifecycle, errors), see `content/sources/shm/shm_documentation.md` in each version.

# 3. Running

### 3.1 Python version

Python 3.8 or higher is required.

```text
cd shm-framework-python
pip install filelock
python main.py
```

### 3.2 C version

A C compiler and CMake are required.

```text
cd shm-framework-c
cmake -S . -B build
cmake --build build --config Release
./build/bin/main
```

On Windows, the executable is `build\bin\main.exe`.

In both versions, `CTRL+C` stops all the programs and removes the shared memory.

# 4. Usage

### 4.1 Declare a shared variable

**Python version**

1. Add the variable in `SHARED_VARIABLES` (`shm_config.py`) with its initial value and its size.
2. Declare it as a global variable in the `prog_X_to_shm_header.py` file of each program concerned.

**C version**

1. Add the field in the `SharedData` structure (`shm_config.h`).
2. Add its initial value in `INITIAL_VALUES` (`shm_config.c`), if needed.
3. Add `VARIABLE(name)` in the `VARIABLES` table (`shm_config.c`).

### 4.2 Read and write a variable

**Python version**

```python
import prog_1_to_shm_header as shm

shm.set("variable_1", 25.5)

value = shm.get("variable_1")
```

For now, `get` and `set` work locally, on the global variables of the `prog_X_to_shm_header.py` file. To connect them to the shared memory, only these two functions at the bottom of the file need to be modified: replace the "local" line with the commented "SHM" line. The names used are then those declared in `SHARED_VARIABLES`.

**C version**

```c
#include "prog_1_to_shm_header.h"

int variable_1;
double variable_3[3];

get("variable_1", &variable_1);
set("variable_3", variable_3);
```

Pass the address of a variable of the same type as the one declared in `SharedData` (an array or a string is passed directly). The type is not checked.

### 4.3 Add a program

1. Copy the folder of an existing program (`prog_1`) and rename it.
2. Add the program to `links.txt`.
3. C version only: add its name to the `foreach(PROGRAM ...)` list in `CMakeLists.txt`.

`links.txt` contains the path of a `.py` script in Python, and the name of an executable without extension in C.

# 5. Differences between the two versions

| | Python | C |
|---|---|---|
| Data | Python objects (`pickle`) | Typed fields of a C structure |
| Shared memory | One segment per variable | One segment for the whole structure |
| Shared memory API | `multiprocessing.shared_memory` | `shm_open` + `mmap` (Linux, macOS), `CreateFileMapping` (Windows) |
| Locks | `filelock`, one per variable | Named semaphore (Linux, macOS) or mutex (Windows), only one |
| Access | `get(name)` / `set(name, value)` | `get(name, &value)` / `set(name, &value)` |
| Local phase | Yes, then connected to the SHM | No, the main program must be running |
| Errors | Exceptions | Return code `-1` and message on `stderr` |
| Launched programs | `.py` scripts | Compiled executables |

**Technical choice:** in the Python version, any picklable object can be shared. In the C version, the shared memory is a plain C structure, and the `VARIABLES` table links the name of each variable to its position in it.
