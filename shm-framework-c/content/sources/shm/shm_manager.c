
/* Expose the POSIX functions (shm_open, flock, fork...) on Linux. Ignored on macOS and Windows. */
#define _DEFAULT_SOURCE

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "shm_manager.h"
#include "shm_config.h"


/*
Each variable starts with an 8-byte header containing the size of its data.
Using 8 bytes allows us to store an unsigned 64-bit integer (up to 2^64 - 1).
This tells the reader exactly how many bytes must be read from shared memory.
*/
#define HEADER_SIZE 8

#define PATH_SIZE 1024
#define DIRECTORY_SIZE 512
#define NAME_SIZE 64
#define ERROR_SIZE 512

/*
Lock files are stored in a temporary directory to synchronize access
between processes without relying on the shared memory itself.
*/
#define LOCK_DIRECTORY_NAME "physproj_locks"


/* An opened shared memory segment (one per variable and per process). */
typedef struct {
    int is_open;
    void *address;
    size_t size;
#ifdef _WIN32
    HANDLE handle;
#endif
} SharedMemory;

/* A lock file held by the current process. */
typedef struct {
#ifdef _WIN32
    HANDLE handle;
#else
    int descriptor;
#endif
} Lock;

/*
Keep references to opened shared memory segments to avoid reopening them
every time a variable is accessed.
The index of a variable is its position in SHARED_VARIABLES.
*/
static SharedMemory connections[MAX_SHARED_VARIABLES];

/*
Keep track of the segments created by the main process.
Only these segments should be unlinked during cleanup.
*/
static int created[MAX_SHARED_VARIABLES];

/* Store the current process ID to detect when the code runs in a different process. */
static unsigned long current_pid = 0;

/* Message describing the last failure. */
static char error_message[ERROR_SIZE] = "";


const char *shm_last_error(void)
{
    return error_message;
}


static void set_error(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(error_message, sizeof(error_message), format, arguments);
    va_end(arguments);
}


static unsigned long get_pid(void)
{
#ifdef _WIN32
    return (unsigned long)GetCurrentProcessId();
#else
    return (unsigned long)getpid();
#endif
}


static void make_directory(const char *path)
{
    /* Nothing to do if the directory already exists. */
#ifdef _WIN32
    CreateDirectoryA(path, NULL);
#else
    mkdir(path, 0777);
#endif
}


static void lock_directory(char *path, size_t path_size)
{
    char temporary[PATH_SIZE];
    size_t length;

    /* Use the temporary directory of the system. */
#ifdef _WIN32
    if (GetTempPathA((DWORD)sizeof(temporary), temporary) == 0) {
        strcpy(temporary, ".");
    }
#else
    const char *directory = getenv("TMPDIR");

    snprintf(temporary, sizeof(temporary), "%s", (directory != NULL && directory[0] != '\0') ? directory : "/tmp");
#endif

    /* Remove the trailing separator, if any. */
    length = strlen(temporary);

    while (length > 1 && (temporary[length - 1] == '/' || temporary[length - 1] == '\\')) {
        temporary[--length] = '\0';
    }

    snprintf(path, path_size, "%s/%s", temporary, LOCK_DIRECTORY_NAME);
}


static void hash_name(const char *variable, char *digest)
{
    /*
    FNV-1a 64-bit hash, written as 16 hexadecimal characters.
    The digest buffer must hold at least 17 bytes.
    */
    uint64_t hash = 14695981039346656037ULL;

    while (*variable != '\0') {
        hash ^= (unsigned char)*variable;
        hash *= 1099511628211ULL;
        variable++;
    }

    snprintf(digest, 17, "%016llx", (unsigned long long)hash);
}


static void shm_name(const char *variable, char *name, size_t name_size)
{
    char digest[17];

    /*
    Generate a deterministic name for each variable.
    Hashing avoids issues with special characters or long variable names.
    */
    hash_name(variable, digest);

    snprintf(name, name_size, "%s%s", SHM_PREFIX, digest);
}


static void lock_path(const char *variable, char *path, size_t path_size)
{
    char directory[DIRECTORY_SIZE];
    char digest[17];

    /* Generate a unique lock file path for each shared variable. */
    hash_name(variable, digest);
    lock_directory(directory, sizeof(directory));

    snprintf(path, path_size, "%s/%s.lock", directory, digest);
}


static int lock_acquire(const char *variable, Lock *lock)
{
    char directory[DIRECTORY_SIZE];
    char path[PATH_SIZE];

    /* Ensure that the lock directory exists before creating or accessing a lock. */
    lock_directory(directory, sizeof(directory));
    make_directory(directory);

    lock_path(variable, path, sizeof(path));

    /* Take a blocking lock shared by all processes accessing this variable. */
#ifdef _WIN32
    OVERLAPPED overlapped;

    memset(&overlapped, 0, sizeof(overlapped));

    lock->handle = CreateFileA(
        path,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );

    if (lock->handle == INVALID_HANDLE_VALUE) {
        set_error("Unable to open lock file '%s'.", path);
        return -1;
    }

    if (!LockFileEx(lock->handle, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &overlapped)) {
        set_error("Unable to lock file '%s'.", path);
        CloseHandle(lock->handle);
        return -1;
    }
#else
    lock->descriptor = open(path, O_RDWR | O_CREAT, 0666);

    if (lock->descriptor < 0) {
        set_error("Unable to open lock file '%s': %s", path, strerror(errno));
        return -1;
    }

    while (flock(lock->descriptor, LOCK_EX) != 0) {

        if (errno != EINTR) {
            set_error("Unable to lock file '%s': %s", path, strerror(errno));
            close(lock->descriptor);
            return -1;
        }
    }
#endif

    return 0;
}


static void lock_release(Lock *lock)
{
#ifdef _WIN32
    OVERLAPPED overlapped;

    memset(&overlapped, 0, sizeof(overlapped));

    UnlockFileEx(lock->handle, 0, 1, 0, &overlapped);
    CloseHandle(lock->handle);
#else
    flock(lock->descriptor, LOCK_UN);
    close(lock->descriptor);
#endif
}


static int open_shared_memory(const char *name, int create, size_t size, SharedMemory *shm)
{
    /*
    Open a shared memory segment.

    POSIX (Linux, macOS): shm_open() and mmap().
    Windows: CreateFileMapping() / OpenFileMapping() and MapViewOfFile().
    */

#ifdef _WIN32
    HANDLE handle;
    void *address;

    if (create) {
        handle = CreateFileMappingA(
            INVALID_HANDLE_VALUE,
            NULL,
            PAGE_READWRITE,
            (DWORD)((uint64_t)size >> 32),
            (DWORD)((uint64_t)size & 0xFFFFFFFFu),
            name
        );

        if (handle != NULL && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            set_error(
                "Shared memory segment '%s' already exists. "
                "A previous instance may still be running.",
                name
            );
            return -1;
        }
    }
    else {
        handle = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
    }

    if (handle == NULL) {
        set_error("Unable to open shared memory segment '%s'.", name);
        return -1;
    }

    address = MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, size);

    if (address == NULL) {
        set_error("Unable to map shared memory segment '%s'.", name);
        CloseHandle(handle);
        return -1;
    }

    shm->handle = handle;
#else
    char posix_name[NAME_SIZE + 1];
    int descriptor;
    void *address;

    snprintf(posix_name, sizeof(posix_name), "/%s", name);

    descriptor = shm_open(posix_name, create ? (O_RDWR | O_CREAT | O_EXCL) : O_RDWR, 0600);

    if (descriptor < 0) {

        if (create && errno == EEXIST) {
            set_error(
                "Shared memory segment '%s' already exists. "
                "A previous instance may still be running.",
                name
            );
        }
        else {
            set_error("Unable to open shared memory segment '%s': %s", name, strerror(errno));
        }

        return -1;
    }

    /* A new segment must be given its size. */
    if (create && ftruncate(descriptor, (off_t)size) != 0) {
        set_error("Unable to resize shared memory segment '%s': %s", name, strerror(errno));
        close(descriptor);
        shm_unlink(posix_name);
        return -1;
    }

    address = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);

    /* The mapping stays valid after the descriptor is closed. */
    close(descriptor);

    if (address == MAP_FAILED) {
        set_error("Unable to map shared memory segment '%s': %s", name, strerror(errno));

        if (create) {
            shm_unlink(posix_name);
        }

        return -1;
    }
#endif

    shm->is_open = 1;
    shm->address = address;
    shm->size = size;

    return 0;
}


static void close_shared_memory(SharedMemory *shm)
{
    if (!shm->is_open) {
        return;
    }

#ifdef _WIN32
    UnmapViewOfFile(shm->address);
    CloseHandle(shm->handle);
#else
    munmap(shm->address, shm->size);
#endif

    shm->is_open = 0;
    shm->address = NULL;
}


static int unlink_shared_memory(const char *name)
{
    /*
    Remove a shared memory segment.

    On Windows, a segment disappears by itself when the last process
    closes it, so there is nothing to remove explicitly.
    */

#ifdef _WIN32
    (void)name;
#else
    char posix_name[NAME_SIZE + 1];

    snprintf(posix_name, sizeof(posix_name), "/%s", name);

    if (shm_unlink(posix_name) != 0) {
        set_error("Unable to remove shared memory segment '%s': %s", name, strerror(errno));
        return -1;
    }
#endif

    return 0;
}


static void write_size(unsigned char *header, uint64_t size)
{
    int i;

    /* Little-endian, whatever the byte order of the machine. */
    for (i = 0; i < HEADER_SIZE; i++) {
        header[i] = (unsigned char)(size >> (8 * i));
    }
}


static uint64_t read_size(const unsigned char *header)
{
    uint64_t size = 0;
    int i;

    for (i = 0; i < HEADER_SIZE; i++) {
        size |= (uint64_t)header[i] << (8 * i);
    }

    return size;
}


static void check_process(void)
{
    /*
    Detect whether the current process has changed (for example, after a fork).

    A child process may inherit references to shared memory segments from its parent.
    These inherited connections must be closed before creating a new local cache.
    */

    int i;

    /* Each process has its own PID, allowing us to detect a fork. */
    unsigned long pid = get_pid();

    if (pid != current_pid) {

        /*
        Close inherited connections without unlinking the shared memory.
        The segments must remain available to the other processes.
        */
        for (i = 0; i < MAX_SHARED_VARIABLES; i++) {
            close_shared_memory(&connections[i]);
        }

        /* The child process starts with an empty connection cache. */
        current_pid = pid;
    }
}


static int check_variable(const char *variable)
{
    size_t i;

    /* Only variables declared in SHARED_VARIABLES are allowed to use shared memory. */
    for (i = 0; i < SHARED_VARIABLES_COUNT; i++) {

        if (strcmp(SHARED_VARIABLES[i].name, variable) == 0) {
            return (int)i;
        }
    }

    set_error("Variable '%s' not declared in SHARED_VARIABLES.", variable);

    return -1;
}


static SharedMemory *attach(const char *variable)
{
    char name[NAME_SIZE];
    int index;

    /* Make sure the connection cache belongs to the current process. */
    check_process();

    index = check_variable(variable);

    if (index < 0) {
        return NULL;
    }

    /*
    Open the shared memory segment only once per process.
    Other processes may already have created it.
    */
    if (!connections[index].is_open) {
        shm_name(variable, name, sizeof(name));

        if (open_shared_memory(name, 0, SHARED_VARIABLES[index].size, &connections[index]) != 0) {
            return NULL;
        }
    }

    return &connections[index];
}


static void abort_initialize(void)
{
    char message[ERROR_SIZE];

    /*
    Remove any segments created during this initialization attempt
    to avoid leaving partially initialized shared memory behind.
    The original error message is kept.
    */
    snprintf(message, sizeof(message), "%s", error_message);

    shm_unlink_all();

    set_error("%s", message);
}


int shm_initialize(void)
{
    /*
    Initialize all shared memory segments.

    This function must be called once by the main process,
    before launching the child processes.
    */

    char directory[DIRECTORY_SIZE];
    char name[NAME_SIZE];
    unsigned char *memory;
    const SharedVariable *config;
    Lock lock;
    size_t i;

    check_process();

    for (i = 0; i < SHARED_VARIABLES_COUNT; i++) {

        if (created[i]) {
            set_error("Shared memory is already initialized.");
            return -1;
        }
    }

    lock_directory(directory, sizeof(directory));
    make_directory(directory);

    for (i = 0; i < SHARED_VARIABLES_COUNT; i++) {
        config = &SHARED_VARIABLES[i];

        shm_name(config->name, name, sizeof(name));

        /* Prevent multiple processes from creating the same segment simultaneously. */
        if (lock_acquire(config->name, &lock) != 0) {
            abort_initialize();
            return -1;
        }

        if (open_shared_memory(name, 1, config->size, &connections[i]) != 0) {
            lock_release(&lock);
            abort_initialize();
            return -1;
        }

        created[i] = 1;

        if (config->value_size + HEADER_SIZE > connections[i].size) {
            set_error("Initial value is too large: %s", config->name);
            lock_release(&lock);
            abort_initialize();
            return -1;
        }

        memory = (unsigned char *)connections[i].address;

        /*
        Store the data size in the first 8 bytes.
        The reader will use this value to know how many bytes to retrieve.
        */
        write_size(memory, config->value_size);

        /* Store the value immediately after the header. */
        memcpy(memory + HEADER_SIZE, config->value, config->value_size);

        lock_release(&lock);
    }

    return 0;
}


int shm_read(const char *variable, void *buffer, size_t buffer_size, size_t *size)
{
    /*
    Read a variable from shared memory.

    The lock ensures that no other process can modify the data
    while it is being read.
    */

    Lock lock;
    SharedMemory *shm;
    unsigned char *memory;
    uint64_t data_size;
    int status = -1;

    if (check_variable(variable) < 0) {
        return -1;
    }

    if (lock_acquire(variable, &lock) != 0) {
        return -1;
    }

    shm = attach(variable);

    if (shm != NULL) {
        memory = (unsigned char *)shm->address;

        /* Read the data size stored in the header. */
        data_size = read_size(memory);

        if (data_size > shm->size - HEADER_SIZE) {
            set_error("Invalid data size for '%s'.", variable);
        }
        else if (data_size > buffer_size) {
            set_error(
                "Buffer too small for '%s'. Required size: %llu bytes; available size: %llu bytes.",
                variable,
                (unsigned long long)data_size,
                (unsigned long long)buffer_size
            );
        }
        else {

            /*
            Copy the bytes from shared memory to the buffer of the caller.
            The copy is made before releasing the lock.
            */
            memcpy(buffer, memory + HEADER_SIZE, (size_t)data_size);

            if (size != NULL) {
                *size = (size_t)data_size;
            }

            status = 0;
        }
    }

    lock_release(&lock);

    return status;
}


int shm_write(const char *variable, const void *data, size_t size)
{
    /*
    Write a variable to shared memory.

    The lock prevents other processes from reading or writing
    the variable while its content is being updated.
    */

    Lock lock;
    SharedMemory *shm;
    unsigned char *memory;
    int status = -1;

    if (check_variable(variable) < 0) {
        return -1;
    }

    if (lock_acquire(variable, &lock) != 0) {
        return -1;
    }

    shm = attach(variable);

    if (shm != NULL) {
        memory = (unsigned char *)shm->address;

        /* Make sure the value fits in the allocated segment. */
        if (size + HEADER_SIZE > shm->size) {
            set_error(
                "Data too large for '%s'. "
                "Required size: %llu bytes; available size: %llu bytes.",
                variable,
                (unsigned long long)(size + HEADER_SIZE),
                (unsigned long long)shm->size
            );
        }
        else {

            /*
            Write the data first, then update the header.
            The lock prevents readers from accessing the segment during this operation.
            */
            memcpy(memory + HEADER_SIZE, data, size);

            /* Update the header with the new data size. */
            write_size(memory, size);

            status = 0;
        }
    }

    lock_release(&lock);

    return status;
}


void shm_close_all(void)
{
    int i;

    /* Ensure that we only close connections belonging to the current process. */
    check_process();

    /* Close local connections without deleting the shared memory segments. */
    for (i = 0; i < MAX_SHARED_VARIABLES; i++) {
        close_shared_memory(&connections[i]);
    }
}


int shm_unlink_all(void)
{
    /*
    Remove all shared memory segments created by the main process.

    This function must only be called after all child processes have terminated.
    Closing a connection and unlinking a segment are different operations:
    close() releases a local connection, while unlink() removes the shared segment.
    */

    char name[NAME_SIZE];
    Lock lock;
    size_t i;
    int status = 0;

    check_process();

    for (i = 0; i < SHARED_VARIABLES_COUNT; i++) {

        if (!created[i]) {
            continue;
        }

        shm_name(SHARED_VARIABLES[i].name, name, sizeof(name));

        /* Prevent other processes from accessing the segment during cleanup. */
        if (lock_acquire(SHARED_VARIABLES[i].name, &lock) != 0) {
            status = -1;
            continue;
        }

        /* Remove the shared memory segment. */
        if (unlink_shared_memory(name) != 0) {
            status = -1;
        }

        lock_release(&lock);

        created[i] = 0;
    }

    /* Close all remaining local connections. */
    shm_close_all();

    return status;
}
