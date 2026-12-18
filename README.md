# shm-framework

Examples of inter-process communication with shared memory (SHM), implemented
as four independent APIs: procedural and object-oriented versions in C and
Python.

Each API has its own schema, memory layout, naming rules and lifecycle. Programs
must use the same API implementation to communicate; SHM segments are not
interoperable between these four variants.

## Implementations

| API | Schema and values | Synchronization | Documentation |
|---|---|---|---|
| [C procedural](shm-framework-c/procedural-based_C-API/) | One compile-time `SharedData` structure; native C fields | One lock shared by all variables | [Technical guide](shm-framework-c/procedural-based_C-API/shm_documentation_c.md) |
| [C object-oriented](shm-framework-c/oriented-based_C-API/) | Fixed schema per named SHM; `int64_t`, `double`, bool, strings and capacity-bounded binary data; up to 64 variables | One lock per variable | [API guide](shm-framework-c/oriented-based_C-API/README.md) |
| [Python procedural](shm-framework-python/procedural-based_Python-API/) | `SHARED_VARIABLES`; picklable Python values | One lock per variable | [Technical guide](shm-framework-python/procedural-based_Python-API/shm_documentation_python.md) |
| [Python class-based](shm-framework-python/class-based_Python-API/) | Named namespaces; picklable values; variables can be added dynamically | One lock per namespace and variable | [API guide](shm-framework-python/class-based_Python-API/shm_documentation_python.md) |

The procedural APIs are illustrative templates: their sample programs mostly
print status messages. The Python procedural interfaces currently use local
variables by default; their guides explain how to switch `get` and `set` to the
shared-memory manager. The class-based Python and object-oriented C examples
exercise shared reads and writes.

## Requirements

- **C:** C99 compiler and CMake. The C APIs use the operating system's native
  shared-memory and synchronization facilities.
- **Python:** Python 3.8+ and the `filelock` package.

Install the Python dependency with:

```sh
python -m pip install filelock
```

## Build and run

Each implementation is a standalone project. Run these commands from the
repository root.

### C procedural API

```sh
cmake -S shm-framework-c/procedural-based_C-API \
      -B shm-framework-c/procedural-based_C-API/build
cmake --build shm-framework-c/procedural-based_C-API/build --config Release
shm-framework-c/procedural-based_C-API/build/bin/main
```

### C object-oriented API

```sh
cmake -S shm-framework-c/oriented-based_C-API \
      -B shm-framework-c/oriented-based_C-API/build
cmake --build shm-framework-c/oriented-based_C-API/build --config Release
ctest --test-dir shm-framework-c/oriented-based_C-API/build --output-on-failure
shm-framework-c/oriented-based_C-API/build/bin/main
```

On Windows, run the generated `main.exe` from the corresponding `build/bin`
directory.

### Python procedural API

```sh
cd shm-framework-python/procedural-based_Python-API
python main.py
```

### Python class-based API

```sh
cd shm-framework-python/class-based_Python-API
python main.py
```

Each `main` reads the programs to launch from that implementation's `links.txt`.
The managers create the SHM before launching children and clean it up after
stopping them. See the implementation-specific guide for its exact shutdown
behavior and lifecycle rules.
