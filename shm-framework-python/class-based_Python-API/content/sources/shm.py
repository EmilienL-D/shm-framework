"""
Oject-oriented shared-memory framework.

Public API:
    from shm import SHM

    owner = SHM.create("camera", {
        "image": {"value": None, "size": 10 * 1024 * 1024},
        "fps": {"value": 0.0},
    })

    client = SHM("camera")  # connect to an existing namespace
    client.set("fps", 30.0)
    value = client.get("fps")
    client.close()

The creator calls destroy() after all clients have stopped.
Only the SHM class is defined in this module; implementation helpers and
configuration are encapsulated as class attributes and private methods.
"""

import hashlib
import inspect
import os
import pickle
import struct
import tempfile
from multiprocessing import shared_memory

from filelock import FileLock


class SHM:
    """Handle to one named shared-memory namespace."""

    # Configuration
    DEFAULT_SHM_SIZE = 1024 * 1024
    METADATA_SIZE = 64 * 1024
    SHM_PREFIX = "shm_space"
    HEADER_SIZE = 8
    LOCK_DIRECTORY = os.path.join(tempfile.gettempdir(), "physproj_locks")

    # Process-local connection cache
    _connections = {}
    _current_pid = os.getpid()

    def __init__(self, identifier):
        """Connect to an already-created namespace."""
        self._validate_identifier(identifier)
        self.identifier = identifier
        self._metadata = self._connect_namespace(identifier)
        self._owner = False
        self._closed = False

    @classmethod
    def create(cls, identifier, variables):
        """Create a namespace and return its owner handle."""
        cls._validate_identifier(identifier)
        cls._create_namespace(identifier, variables)

        instance = cls.__new__(cls)
        instance.identifier = identifier
        instance._metadata = cls._connect_namespace(identifier)
        instance._owner = True
        instance._closed = False
        return instance

    @classmethod
    def connect(cls, identifier):
        """Connect to an existing namespace (equivalent to SHM(identifier))."""
        return cls(identifier)

    @property
    def name(self):
        return self.identifier

    @property
    def variables(self):
        self._ensure_open()
        self._metadata = self._connect_namespace(self.identifier)
        return tuple(self._metadata["variables"].keys())

    def get(self, variable):
        """Read and deserialize a shared variable."""
        self._ensure_open()
        return self._read_value(self.identifier, variable)

    def set(self, variable, value):
        """Serialize and write a shared variable."""
        self._ensure_open()
        self._write_value(self.identifier, variable, value)

    def add(self, variable, value=None, size=DEFAULT_SHM_SIZE):
        """Add a variable to an existing namespace."""
        self._ensure_open()
        self._add_variable(self.identifier, variable, value, size)
        self._metadata = self._connect_namespace(self.identifier)

    def close(self):
        """Close this process's local handles without unlinking shared memory."""
        if not self._closed:
            self._close_namespace(self.identifier)
            self._closed = True

    def destroy(self):
        """Permanently unlink this namespace; creator-only operation."""
        self._ensure_open()
        if not self._owner:
            raise PermissionError(
                "Only the SHM creator may destroy this namespace."
            )
        self._destroy_namespace(self.identifier)
        self._closed = True

    def _ensure_open(self):
        if self._closed:
            raise RuntimeError(f"SHM '{self.identifier}' is closed.")

    def __enter__(self):
        self._ensure_open()
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.close()

    def __repr__(self):
        return f"SHM({self.identifier!r})"

    # Internal implementation — deliberately kept inside the SHM class.

    @classmethod
    def _validate_identifier(cls, identifier):
        if not isinstance(identifier, str) or not identifier.strip():
            raise ValueError("SHM identifier must be a non-empty string.")

    @classmethod
    def _open_shared_memory(cls, **kwargs):
        if "track" in inspect.signature(shared_memory.SharedMemory).parameters:
            kwargs["track"] = False
        return shared_memory.SharedMemory(**kwargs)

    @staticmethod
    def _digest(text):
        return hashlib.sha256(text.encode("utf-8")).hexdigest()

    @classmethod
    def _meta_name(cls, shm_id):
        return cls.SHM_PREFIX + cls._digest("namespace:" + shm_id)[:16] + "_meta"

    @classmethod
    def _segment_name(cls, shm_id, variable):
        return cls.SHM_PREFIX + cls._digest(shm_id + ":" + variable)[:16]

    @classmethod
    def _lock(cls, shm_id, variable):
        os.makedirs(cls.LOCK_DIRECTORY, exist_ok=True)
        digest = cls._digest(shm_id + ":" + variable)
        return FileLock(os.path.join(cls.LOCK_DIRECTORY, digest + ".lock"))

    @classmethod
    def _check_process(cls):
        pid = os.getpid()
        if pid != cls._current_pid:
            for shm in list(cls._connections.values()):
                try:
                    shm.close()
                except Exception:
                    pass
            cls._connections.clear()
            cls._current_pid = pid

    @classmethod
    def _attach(cls, name):
        cls._check_process()
        if name not in cls._connections:
            cls._connections[name] = cls._open_shared_memory(
                name=name, create=False
            )
        return cls._connections[name]

    @classmethod
    def _close_name(cls, name):
        cls._check_process()
        shm = cls._connections.pop(name, None)
        if shm is not None:
            shm.close()

    @classmethod
    def _write_payload(cls, shm, value):
        data = pickle.dumps(value, protocol=pickle.HIGHEST_PROTOCOL)
        required = len(data) + cls.HEADER_SIZE
        if required > shm.size:
            raise ValueError(
                f"Data too large. Required: {required} bytes; "
                f"available: {shm.size} bytes."
            )
        shm.buf[cls.HEADER_SIZE:required] = data
        shm.buf[:cls.HEADER_SIZE] = struct.pack("<Q", len(data))

    @classmethod
    def _read_payload(cls, shm):
        size = struct.unpack("<Q", shm.buf[:cls.HEADER_SIZE])[0]
        if size > shm.size - cls.HEADER_SIZE:
            raise RuntimeError("Invalid shared-memory data size.")
        return pickle.loads(
            bytes(shm.buf[cls.HEADER_SIZE:cls.HEADER_SIZE + size])
        )

    @classmethod
    def _read_metadata(cls, shm_id):
        with cls._lock(shm_id, "__metadata__"):
            shm = cls._attach(cls._meta_name(shm_id))
            return cls._read_payload(shm)

    @classmethod
    def _create_namespace(cls, shm_id, variables):
        """Create metadata and variable segments with rollback on failure."""
        if not isinstance(variables, dict) or not variables:
            raise ValueError("variables must be a non-empty dictionary.")

        created = []
        normalized = {}
        meta_name = cls._meta_name(shm_id)

        try:
            with cls._lock(shm_id, "__metadata__"):
                try:
                    meta = cls._open_shared_memory(
                        name=meta_name, create=True, size=cls.METADATA_SIZE
                    )
                except FileExistsError:
                    raise RuntimeError(f"SHM '{shm_id}' already exists.")

                cls._connections[meta_name] = meta
                created.append(meta_name)

                for variable, config in variables.items():
                    if not isinstance(variable, str) or not variable:
                        raise ValueError(
                            "Variable names must be non-empty strings."
                        )
                    if not isinstance(config, dict) or "value" not in config:
                        raise ValueError(
                            f"Invalid configuration for variable '{variable}'."
                        )

                    size = int(config.get("size", cls.DEFAULT_SHM_SIZE))
                    if size <= cls.HEADER_SIZE:
                        raise ValueError(
                            f"Invalid capacity for variable '{variable}'."
                        )

                    name = cls._segment_name(shm_id, variable)
                    try:
                        segment = cls._open_shared_memory(
                            name=name, create=True, size=size
                        )
                    except FileExistsError:
                        raise RuntimeError(
                            f"Segment for '{shm_id}.{variable}' already exists."
                        )

                    cls._connections[name] = segment
                    created.append(name)
                    cls._write_payload(segment, config["value"])
                    normalized[variable] = {"size": size}

                cls._write_payload(
                    meta,
                    {"id": shm_id, "variables": normalized, "version": 1},
                )
        except Exception:
            for name in reversed(created):
                shm = cls._connections.pop(name, None)
                if shm is not None:
                    try:
                        shm.unlink()
                    finally:
                        shm.close()
            raise

        return normalized

    @classmethod
    def _connect_namespace(cls, shm_id):
        metadata = cls._read_metadata(shm_id)
        if metadata.get("id") != shm_id:
            raise RuntimeError("SHM metadata identifier mismatch.")
        return metadata

    @classmethod
    def _read_value(cls, shm_id, variable):
        metadata = cls._read_metadata(shm_id)
        if variable not in metadata["variables"]:
            raise KeyError(
                f"Variable '{variable}' is not declared in SHM '{shm_id}'."
            )
        with cls._lock(shm_id, variable):
            return cls._read_payload(
                cls._attach(cls._segment_name(shm_id, variable))
            )

    @classmethod
    def _write_value(cls, shm_id, variable, value):
        metadata = cls._read_metadata(shm_id)
        if variable not in metadata["variables"]:
            raise KeyError(
                f"Variable '{variable}' is not declared in SHM '{shm_id}'."
            )
        with cls._lock(shm_id, variable):
            cls._write_payload(
                cls._attach(cls._segment_name(shm_id, variable)), value
            )

    @classmethod
    def _add_variable(cls, shm_id, variable, value, size=DEFAULT_SHM_SIZE):
        if not isinstance(variable, str) or not variable:
            raise ValueError("Variable name must be a non-empty string.")
        size = int(size)
        if size <= cls.HEADER_SIZE:
            raise ValueError(
                "Variable capacity must be greater than the header size."
            )

        with cls._lock(shm_id, "__metadata__"):
            meta = cls._attach(cls._meta_name(shm_id))
            metadata = cls._read_payload(meta)
            if variable in metadata["variables"]:
                raise KeyError(
                    f"Variable '{variable}' already exists in SHM '{shm_id}'."
                )

            name = cls._segment_name(shm_id, variable)
            segment = cls._open_shared_memory(
                name=name, create=True, size=size
            )
            cls._connections[name] = segment
            try:
                cls._write_payload(segment, value)
                metadata["variables"][variable] = {"size": size}
                cls._write_payload(meta, metadata)
            except Exception:
                cls._connections.pop(name, None)
                segment.unlink()
                segment.close()
                raise

    @classmethod
    def _close_namespace(cls, shm_id):
        cls._check_process()
        names = [cls._meta_name(shm_id)]
        try:
            metadata = cls._read_metadata(shm_id)
        except FileNotFoundError:
            metadata = None

        if metadata:
            names.extend(
                cls._segment_name(shm_id, variable)
                for variable in metadata["variables"]
            )

        for name in names:
            cls._close_name(name)

    @classmethod
    def _destroy_namespace(cls, shm_id):
        """Unlink all segments. Client processes should stop before this."""
        metadata = cls._read_metadata(shm_id)

        for variable in metadata["variables"]:
            name = cls._segment_name(shm_id, variable)
            with cls._lock(shm_id, variable):
                shm = cls._connections.get(name)
                temporary = shm is None
                if temporary:
                    shm = cls._open_shared_memory(name=name, create=False)
                try:
                    shm.unlink()
                finally:
                    if temporary:
                        shm.close()
                    else:
                        cls._close_name(name)

        with cls._lock(shm_id, "__metadata__"):
            name = cls._meta_name(shm_id)
            shm = cls._connections.get(name)
            temporary = shm is None
            if temporary:
                shm = cls._open_shared_memory(name=name, create=False)
            try:
                shm.unlink()
            finally:
                if temporary:
                    shm.close()
                else:
                    cls._close_name(name)
