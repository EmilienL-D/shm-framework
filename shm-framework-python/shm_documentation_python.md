# Technical documentation - SHM (Python version)
**Framework: shm-framework**

# 0. Why use SHM?

Several independent programs often need to exchange data in real time without depending directly on each other.

**Shared Memory (SHM)** provides a memory area common to several processes. Each process can then read and write the data it needs.

### Advantages

- **Centralized communication:** all the processes use the same source of data.
- **Low latency:** the data is accessed directly from the shared memory, without any network exchange or message passing.
- **Exchange of large data:** images and other binary data can be transmitted.
- **Decoupled modules:** each program uses the SHM without needing to know the internal implementation of the other programs.
- **Synchronization:** locks control the concurrent accesses to the shared variables.

**Technical choice:** shared memory was chosen to centralize the exchanges between processes, limit the communication costs and make the independent integration of the different modules easier.

## 1. Project structure

### 1.1 File organization

| File | Function |
|---|---|
| `shm_config.py` | Configuration of the shared variables |
| `shm_manager.py` | Management of the shared memory segments |
| `prog_X_to_shm_header.py` | SHM interface of program X (`get` and `set`) |
| `main_prog_X.py` | Program X |
| `main.py` | Initialization, launching of the processes and cleanup |
| `links.txt` | List of the programs launched by `main.py` |

### 1.2 Architecture

- `main.py` initializes the shared memory.
- `shm_manager.py` creates and manages the segments.
- Each program uses its own interface file to access the shared variables.
- The main process is responsible for removing the segments.

### 1.3 Running

```text
pip install filelock
python main.py
```

Python 3.8 or higher is required.

The programs launched by `main.py` are listed in `links.txt` (one script path per line, relative to the project folder). Each program is launched as an independent process, with the same Python interpreter.

---

## 2. Configuration - `shm_config.py`

### 2.1 Declaring the variables

The shared variables are defined in the `SHARED_VARIABLES` dictionary.

Structure of a declaration:

```python
SHARED_VARIABLES = {
    "variable_name": {
        "value": None,
        "size": DEFAULT_SHM_SIZE,
    },
}
```

| Parameter | Description |
|---|---|
| `variable_name` | Identifier of the shared variable |
| `value` | Value written during the initialization |
| `size` | Capacity of the segment in bytes |

Two constants complete the file:

| Constant | Description |
|---|---|
| `DEFAULT_SHM_SIZE` | Default size of a segment (1 Mo) |
| `SHM_PREFIX` | Prefix of the segment names |

### 2.2 Example

```python
SHARED_VARIABLES = {
    "temperature": {
        "value": 0.0,
        "size": DEFAULT_SHM_SIZE,
    },
    "image": {
        "value": None,
        "size": 10 * DEFAULT_SHM_SIZE,
    },
}
```

The size must be adapted to the maximum volume of data to store.

**Warning:** the size of the segment must include the 8-byte header and the possible extra bytes added by the serialization.

### 2.3 Adding a variable

1. Add the variable in `SHARED_VARIABLES` (`shm_config.py`).
2. Declare it as a global variable in the `prog_X_to_shm_header.py` file of each program concerned.

---

## 3. Manager - `shm_manager.py`

### 3.1 Dependencies

| Module | Use |
|---|---|
| `multiprocessing.shared_memory` | Creation of and access to the SHM segments |
| `pickle` | Serialization and deserialization of the data |
| `struct` | Encoding of the data size |
| `hashlib` | Generation of the segment names and of the lock files |
| `filelock` | Synchronization of the accesses |
| `os`, `tempfile` | Management of the processes and of the temporary files |
| `inspect` | Detection of the `track` parameter (Python 3.13+) |

### 3.2 Naming the segments

Each variable has its own SHM segment.

The name is generated from the name of the variable:

```python
digest = hashlib.sha256(variable.encode("utf-8")).hexdigest()[:16]

name = SHM_PREFIX + digest
```

This gives a deterministic segment name, without using the name of the variable directly.

### 3.3 Serialization

The data is converted to bytes with `pickle` before being written.

```python
data = pickle.dumps(value, protocol=pickle.HIGHEST_PROTOCOL)
```

When reading, the bytes are converted back to a Python object:

```python
value = pickle.loads(data)
```

The manager can then store different types of Python objects, provided that they can be serialized and that their size respects the capacity of the segment.

### 3.4 Structure of a segment

Each segment is organized as follows:

| Area | Size | Content |
|---|---:|---|
| Header | 8 bytes | Size of the serialized data |
| Data | Variable | Object serialized with `pickle` |

The constant used is:

```python
HEADER_SIZE = 8
```

The header uses an unsigned 64-bit integer, encoded in little-endian:

```python
struct.pack("<Q", len(data))
struct.unpack("<Q", shm.buf[:HEADER_SIZE])
```

The stored size lets the reading process know exactly how many bytes to retrieve.

### 3.5 Synchronization

Each variable has its own lock file.

The files are stored in:

```python
LOCK_DIRECTORY = os.path.join(tempfile.gettempdir(), "physproj_locks")
```

The read and write operations are protected by `FileLock`.

```python
with _lock(variable):
    # SHM operation
```

The lock is:
- Blocking: the process waits until it is available.
- Specific to a variable: the operations on different variables can be done independently.
- Used for both reading and writing.

### 3.6 Process management

The PID of the current process is stored:

```python
_current_pid = os.getpid()
```

The `_check_process()` function checks whether the process has changed.

If it has, in particular after a `fork`, the inherited SHM connections are closed and the local cache is reset.

This avoids reusing connections opened by another process.

### 3.7 Segment tracking (Python 3.13+)

Since Python 3.13, `SharedMemory` accepts the `track` parameter.

It is disabled, because the removal of the segments is managed explicitly by the main process.

---

## 4. Manager functions

The internal functions of the manager are the following:

| Function | Role |
|---|---|
| `_initialize()` | Creates and initializes all the declared segments |
| `_attach(variable)` | Opens a connection to an existing segment |
| `_read(variable)` | Reads and deserializes a variable |
| `_write(variable, value)` | Serializes and writes a variable |
| `_close_all()` | Closes the local connections |
| `_unlink_all()` | Removes the segments created by the main process |

### 4.1 Initialization - `_initialize()`

- Checks the state of the manager.
- Creates the lock folder.
- Creates a segment for each declared variable.
- Serializes and writes the initial value.
- Records the created segments so that they can be removed later.

An error during the initialization cleans the segments created during this attempt.

### 4.2 Reading - `_read(variable)`

1. Checks that the variable is declared.
2. Acquires its lock.
3. Opens the segment if needed.
4. Reads the size from the header.
5. Checks that this size is valid.
6. Retrieves the data.
7. Deserializes and returns the value.

### 4.3 Writing - `_write(variable, value)`

1. Checks that the variable is declared.
2. Serializes the value.
3. Acquires the lock.
4. Opens the segment if needed.
5. Checks that the data fits in the segment.
6. Writes the data.
7. Updates the header with the new size.

### 4.4 Closing and removing

Two distinct operations are used:

| Operation | Function | Effect |
|---|---|---|
| Closing | `_close_all()` | Closes the connections of the process |
| Removing | `_unlink_all()` | Removes the SHM segments |

`_close_all()` does not remove the segments.

`_unlink_all()` must only be called by the main process, after the child processes have terminated.

---

## 5. Program interface

### 5.1 Principle

Each program has its own interface file, `prog_X_to_shm_header.py`.

These files provide simplified functions to access the shared variables.

The goal is not to expose the internal functions of `shm_manager.py` directly to the programs.

### 5.2 Access functions

The interface relies on two operations:

| Function | Role |
|---|---|
| `get(variable)` | Returns the value of a variable |
| `set(variable, value)` | Modifies the value of a variable |

Example of use:

```python
import prog_1_to_shm_header as shm

shm.set("temperature", 25.5)

temperature = shm.get("temperature")
```

The variable names used must match those declared in `SHARED_VARIABLES`.

### 5.3 Local phase and connection to the SHM

At first, `get` and `set` work locally, on the global variables declared in the interface file. The name used is then the one of the global variable.

To connect them to the shared memory, only the two functions at the bottom of the file need to be modified: replace the "local" line with the commented "SHM" line.

```python
# return globals()[variable_name]  # only during the local development phase
return _read(variable_name)  # later to connect to shared memory
```

The name used is then the one declared in `SHARED_VARIABLES`.

---

## 6. Large data (images)

### 6.1 Principle

Binary data, such as an image, is stored as bytes. It is serialized like any other value.

An image must first be encoded to bytes (for example in JPEG format).

### 6.2 Writing

```python
shm.set("image", image_bytes)
```

### 6.3 Reading

```python
image_bytes = shm.get("image")
```

### 6.4 Sizing

The capacity of the segment must be sufficient to contain the serialized data.

For an image, the size depends in particular on:
- Its resolution.
- The compression format.
- Its content.

A `ValueError` is raised when the data exceeds the available capacity.

---

## 7. SHM lifecycle

### 7.1 Execution order

```text
main.py
  |
  v
_initialize()
  |
  v
Launching of the child processes
  |
  v
Use of the SHM
  |
  v
Stopping of the child processes
  |
  v
_unlink_all()
  |
  v
End of the program
```

### 7.2 Rules of use

- Initialize the SHM before launching the child processes.
- Declare all the variables in `SHARED_VARIABLES`.
- Do not create segments manually from the programs.
- Use the `get()` and `set()` functions of the interfaces.
- Do not call `_unlink_all()` from a child process.
- Wait for the child processes to terminate before removing the segments.
- If `main.py` is stopped abruptly, the segments are not removed. On Linux, delete the `shm_space...` files from `/dev/shm`.

---

## 8. Error handling

| Error | Possible cause |
|---|---|
| `KeyError` | Variable not declared in `SHARED_VARIABLES` |
| `RuntimeError` | Segment already existing (previous instance), SHM already initialized or invalid data size |
| `ValueError` | Data too large for the segment |
| `FileNotFoundError` | SHM segment not found when connecting (`main.py` not running) |

**Note:** the objects stored with `pickle` must come from trusted processes. Deserializing untrusted data can execute arbitrary code.
