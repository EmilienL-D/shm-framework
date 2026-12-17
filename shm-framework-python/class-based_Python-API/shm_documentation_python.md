# SHM Framework — Single-file Object-Oriented API

The complete SHM implementation is contained in one file:

```text
content/sources/shm.py
```

That module defines one public class, `SHM`. There is no separate manager,
configuration module, package initializer, or module-level helper function.
Imports are the only module-level statements; constants, cache state, public
methods and private implementation methods are encapsulated in the class.

## Terminology

The former interface was a **procedural API**. This version is an
**object-oriented API** (also called a class-based API).

## Install and run

```bash
pip install filelock
python main.py
```

Python 3.8+.

## Create a namespace

```python
from shm import SHM

camera = SHM.create(
    "camera",
    {
        "image": {"value": None, "size": 10 * 1024 * 1024},
        "fps": {"value": 0.0},
    },
)
```

## Connect from another independent process

```python
from shm import SHM

camera = SHM("camera")  # same as SHM.connect("camera")
camera.set("fps", 30.0)
image = camera.get("image")
camera.close()
```

## Multiple independent namespaces

```python
camera = SHM("camera")
robot = SHM("robot")

camera.set("status", "ready")
robot.set("position", [1.0, 2.0, 3.0])
```

The shared-memory segment identity is derived from both the namespace identifier
and variable name. `camera.position` and `robot.position` therefore use distinct
segments.

## Public API

| API | Meaning |
|---|---|
| `SHM.create(identifier, variables)` | Create namespace and initialize variables |
| `SHM.connect(identifier)` / `SHM(identifier)` | Connect to an existing namespace |
| `shm.get(name)` | Read and deserialize a value |
| `shm.set(name, value)` | Serialize and write a value |
| `shm.add(name, value, size=...)` | Add a variable dynamically |
| `shm.variables` | Tuple of declared variable names |
| `shm.close()` | Close local connections only |
| `shm.destroy()` | Unlink the namespace; creator only |

A variable declaration is `{"value": initial_value, "size": capacity_in_bytes}`.
The default capacity is 1 MiB. Capacity includes the 8-byte header and Pickle
payload.

`close()` and `destroy()` are intentionally different. Every client process
should close its local handle. The creator calls `destroy()` only after all
client processes have stopped. A connected non-creator handle cannot destroy
the namespace.

Context managers close local connections automatically:

```python
with SHM("camera") as camera:
    frame_rate = camera.get("fps")
```

## Preserved mechanisms

- One shared-memory segment per variable, plus one metadata segment per namespace.
- Pickle serialization and deserialization.
- 8-byte unsigned little-endian payload-length header.
- Independent blocking `FileLock` per namespace/variable pair.
- Process-ID detection and cache reset after a fork.
- `track=False` when supported (Python 3.13+), with explicit lifecycle management.
- Capacity validation and rollback of partially created namespaces.
- Separate local close and shared unlink operations.
- Multiple namespaces with colliding variable names remain isolated.

## Errors and security

- `KeyError`: unknown variable or duplicate variable in `add`.
- `FileNotFoundError`: namespace or segment does not exist.
- `RuntimeError`: namespace already exists or metadata is invalid.
- `ValueError`: invalid declaration or payload too large.
- `PermissionError`: a non-creator attempts `destroy()`.

Only exchange Pickle data between trusted processes: unpickling untrusted data
can execute arbitrary code.

## Example project

`main.py` creates the `demo` namespace. The three example programs independently
connect to it using `SHM("demo")`. Edit `links.txt` to choose which programs run.
