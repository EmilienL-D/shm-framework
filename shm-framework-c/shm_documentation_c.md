# Technical documentation - SHM (C version)
**Framework: shm-framework**

# 0. Why use SHM?

Several independent programs often need to exchange data in real time without depending directly on each other.

**Shared Memory (SHM)** provides a memory area common to several processes. Each process can then read and write the data it needs.

### Advantages

- **Centralized communication:** all the processes use the same source of data.
- **Low latency:** the data is accessed directly from the shared memory, without any network exchange or message passing.
- **Exchange of large data:** images and other arrays of data can be transmitted.
- **Decoupled modules:** each program uses the SHM without needing to know the internal implementation of the other programs.
- **Synchronization:** a lock controls the concurrent accesses to the shared variables.

**Technical choice:** the shared memory is a plain C structure. The variables are typed and accessed by their name, without any conversion of the data.

## 1. Project structure

### 1.1 File organization

| File | Function |
|---|---|
| `shm_config.h` / `shm_config.c` | Shared structure, initial values and table of the variables |
| `shm_manager.h` / `shm_manager.c` | Creation of, access to and removal of the shared memory |
| `prog_X_to_shm_header.h` / `.c` | SHM interface of program X (`get` and `set`) |
| `main_prog_X.c` | Program X |
| `main.c` | Initialization, launching of the processes and cleanup |
| `links.txt` | List of the programs launched by `main` |
| `CMakeLists.txt` | Build on Linux, macOS and Windows |

### 1.2 Architecture

- `main.c` creates the shared memory.
- Each program accesses it with `get` and `set`, through its interface file.
- The main process is responsible for removing the shared memory.

### 1.3 Build and running

```text
cmake -S . -B build
cmake --build build --config Release
./build/bin/main
```

All the executables are placed in `build/bin`. On Windows, the main program is `build\bin\main.exe`.

The programs launched by `main` are listed in `links.txt` (one executable name per line, without extension). Each program is launched as an independent process.

---

## 2. Configuration - `shm_config`

### 2.1 The `SharedData` structure

The shared memory is a single structure, declared in `shm_config.h`:

```c
typedef struct {
    int variable_1;
    char variable_2[32];
    double variable_3[3];
    struct {
        double x;
        double y;
    } variable_4;
} SharedData;
```

Each variable has its own type. Its size is fixed at compilation: an array must therefore be sized for the maximum volume of data to store.

The `SHM_NAME` constant (also in `shm_config.h`) gives the name of the shared memory.

**Warning:** all the programs must be compiled with the same definition of `SharedData`.

### 2.2 Initial values

The values written when the shared memory is created are defined in `shm_config.c`:

```c
const SharedData INITIAL_VALUES = {
    .variable_1 = 1,
    .variable_2 = "two",
};
```

The variables that are not given start at 0.

### 2.3 Table of the variables

The `VARIABLES` table links the name of each variable to its position in the structure:

```c
const Variable VARIABLES[] = {
    VARIABLE(variable_1),
    VARIABLE(variable_2),
};
```

| Field | Description |
|---|---|
| `name` | Name of the variable, used with `get` and `set` |
| `offset` | Position of the variable in the structure (in bytes) |
| `size` | Size of the variable (in bytes) |

The `VARIABLE(name)` macro computes `offset` and `size` with `offsetof` and `sizeof`: there is no index to write by hand.

### 2.4 Adding a variable

1. Add the field in `SharedData` (`shm_config.h`).
2. Add its initial value in `INITIAL_VALUES` (`shm_config.c`), if needed.
3. Add `VARIABLE(name)` in `VARIABLES` (`shm_config.c`).

---

## 3. Manager - `shm_manager`

### 3.1 Dependencies

| Element | Use |
|---|---|
| `shm_open` + `mmap` (Linux, macOS) | Creation of and access to the shared memory |
| `CreateFileMapping` + `MapViewOfFile` (Windows) | Creation of and access to the shared memory |
| `sem_open` (Linux, macOS) | Lock |
| `CreateMutex` (Windows) | Lock |

The code specific to each system is isolated with `#ifdef _WIN32`.

### 3.2 Segment and lock

There is only one segment, which contains the whole `SharedData` structure, and only one lock.

Their names are derived from `SHM_NAME`: `SHM_NAME` for the segment and `SHM_NAME_lock` for the lock.

### 3.3 Data

The data is neither serialized nor converted: it is copied as it is, with its type, at the position given by the `VARIABLES` table.

### 3.4 Synchronization

Each read and each write is protected by the lock:

```c
lock_acquire();
memcpy(...);
lock_release();
```

The lock is:
- Blocking: the process waits until it is available.
- Common to all the variables.
- Used for both reading and writing.

---

## 4. Manager functions

| Function | Role |
|---|---|
| `shm_create()` | Creates the shared memory and writes the initial values |
| `shm_destroy()` | Removes the shared memory |
| `shm_get(name, &value)` | Reads a variable |
| `shm_set(name, &value)` | Writes a variable |

The functions return `0` on success and `-1` on failure. A message is then printed on `stderr`.

### 4.1 Creation - `shm_create()`

Called once by the main process, before launching the other programs.

An error is returned if the shared memory already exists (a previous instance may still be running).

### 4.2 Reading and writing - `shm_get()` and `shm_set()`

1. Looks for the variable in `VARIABLES`.
2. Opens the shared memory if it is not already done.
3. Acquires the lock.
4. Copies `size` bytes from or to the position `offset`.
5. Releases the lock.

The type of the value is not checked: pass the address of a variable of the **same type** as the one declared in `SharedData`.

```c
int variable_1;
double variable_3[3];

get("variable_1", &variable_1);
set("variable_3", variable_3);
```

A string or an array is passed directly (without `&`).

### 4.3 Removal - `shm_destroy()`

Called only by the main process, after the child processes have terminated.

On Windows, the shared memory disappears automatically when the last process using it closes it.

---

## 5. Program interface

### 5.1 Principle

Each program has its own interface file, `prog_X_to_shm_header`.

The goal is not to expose the functions of `shm_manager` directly to the programs.

### 5.2 Access functions

It provides two functions:

| Function | Role |
|---|---|
| `get(name, &value)` | Returns the value of a variable |
| `set(name, &value)` | Modifies the value of a variable |

Example of use:

```c
#include "prog_1_to_shm_header.h"

int variable_1 = 25;

set("variable_1", &variable_1);

get("variable_1", &variable_1);
```

The names used must match those of `VARIABLES`.

---

## 6. Large data (images)

### 6.1 Principle

An image is declared as an array in `SharedData`:

```c
unsigned char image[1920 * 1080];
```

### 6.2 Sizing

The size of the array must be sufficient to contain the largest image to transmit.

For an image, the size depends in particular on:
- Its resolution.
- The compression format.
- The number of channels (grayscale, color).

---

## 7. SHM lifecycle

### 7.1 Execution order

```text
main
  |
  v
shm_create()
  |
  v
Launching of the child processes
  |
  v
Use of the SHM (get / set)
  |
  v
Stopping of the child processes
  |
  v
shm_destroy()
  |
  v
End of the program
```

### 7.2 Rules of use

- Create the shared memory before launching the child processes.
- Declare all the variables in `SharedData` and in `VARIABLES`.
- Only use `get()` and `set()` in the programs.
- Do not call `shm_destroy()` from a child process.
- Wait for the child processes to terminate before removing the shared memory.
- If `main` is stopped abruptly, the shared memory is not removed. On Linux, delete the `shm_space` and `sem.shm_space_lock` files from `/dev/shm`. On macOS, they disappear at reboot.

---

## 8. Error handling

| Message | Possible cause |
|---|---|
| `Variable '...' not declared in VARIABLES` | Variable missing from the `VARIABLES` table |
| `Shared memory already exists` | A previous instance is still running, or was not cleaned |
| `Unable to open shared memory` | The main program is not running |
