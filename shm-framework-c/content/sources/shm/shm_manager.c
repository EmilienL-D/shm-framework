#define _DEFAULT_SOURCE

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "shm_manager.h"
#include "shm_config.h"


/* Names of the shared memory segment and of its lock. */
#ifdef _WIN32
#define SEGMENT_NAME SHM_NAME
#define LOCK_NAME SHM_NAME "_lock"
#else
#define SEGMENT_NAME "/" SHM_NAME
#define LOCK_NAME "/" SHM_NAME "_lock"
#endif

/* Shared memory of this process (NULL as long as it is not opened). */
static SharedData *data = NULL;

/* Only the main process, which creates the shared memory, may remove it. */
static int created = 0;

#ifdef _WIN32
static HANDLE mapping = NULL;
static HANDLE lock = NULL;
#else
static sem_t *lock = NULL;
#endif


static int fail(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    fprintf(stderr, "[SHM] ERROR: ");
    vfprintf(stderr, format, arguments);
    fprintf(stderr, "\n");
    va_end(arguments);

    return -1;
}


/*
Open the shared memory segment and its lock.
The main process creates them (create = 1), the other processes only open them (create = 0).
*/
static int open_shm(int create)
{
#ifdef _WIN32
    if (create) {
        mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD)sizeof(SharedData), SEGMENT_NAME);

        if (mapping != NULL && GetLastError() == ERROR_ALREADY_EXISTS) {
            return fail("Shared memory already exists. A previous instance may still be running.");
        }

        lock = CreateMutexA(NULL, FALSE, LOCK_NAME);
    }
    else {
        mapping = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, SEGMENT_NAME);
        lock = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, LOCK_NAME);
    }

    if (mapping == NULL || lock == NULL) {
        return fail("Unable to open shared memory. Is the main program running?");
    }

    data = (SharedData *)MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedData));

    if (data == NULL) {
        return fail("Unable to map shared memory.");
    }
#else
    int descriptor = shm_open(SEGMENT_NAME, create ? (O_RDWR | O_CREAT | O_EXCL) : O_RDWR, 0600);
    void *address;

    if (descriptor < 0) {

        if (create && errno == EEXIST) {
            return fail("Shared memory already exists. A previous instance may still be running.");
        }

        return fail("Unable to open shared memory: %s", strerror(errno));
    }

    /* A new segment must be given its size. */
    if (create && ftruncate(descriptor, (off_t)sizeof(SharedData)) != 0) {
        close(descriptor);
        return fail("Unable to resize shared memory: %s", strerror(errno));
    }

    address = mmap(NULL, sizeof(SharedData), PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);

    /* The mapping stays valid after the descriptor is closed. */
    close(descriptor);

    if (address == MAP_FAILED) {
        return fail("Unable to map shared memory: %s", strerror(errno));
    }

    data = (SharedData *)address;

    if (create) {
        /* The segment is new, so a lock with the same name is a leftover. */
        sem_unlink(LOCK_NAME);
    }

    lock = sem_open(LOCK_NAME, create ? O_CREAT : 0, 0600, 1);

    if (lock == SEM_FAILED) {
        lock = NULL;
        return fail("Unable to open the lock: %s", strerror(errno));
    }
#endif

    return 0;
}


/* Close the shared memory of this process, without removing it for the others. */
static void close_shm(void)
{
#ifdef _WIN32
    if (data != NULL) UnmapViewOfFile(data);
    if (mapping != NULL) CloseHandle(mapping);
    if (lock != NULL) CloseHandle(lock);

    mapping = NULL;
#else
    if (data != NULL) munmap(data, sizeof(SharedData));
    if (lock != NULL) sem_close(lock);
#endif

    data = NULL;
    lock = NULL;
}


static int attach(void)
{
    /* Open the shared memory the first time it is needed. */
    if (data != NULL) {
        return 0;
    }

    if (open_shm(0) != 0) {
        close_shm();
        return -1;
    }

    return 0;
}


static const Variable *find_variable(const char *variable_name)
{
    size_t i;

    /* Only variables declared in VARIABLES can be accessed. */
    for (i = 0; i < VARIABLES_COUNT; i++) {

        if (strcmp(VARIABLES[i].name, variable_name) == 0) {
            return &VARIABLES[i];
        }
    }

    fail("Variable '%s' not declared in VARIABLES.", variable_name);

    return NULL;
}


static void lock_acquire(void)
{
#ifdef _WIN32
    WaitForSingleObject(lock, INFINITE);
#else
    while (sem_wait(lock) != 0 && errno == EINTR) {
    }
#endif
}


static void lock_release(void)
{
#ifdef _WIN32
    ReleaseMutex(lock);
#else
    sem_post(lock);
#endif
}


int shm_create(void)
{
    /*
    Create the shared memory and fill it with the initial values.

    This function must be called once by the main process,
    before launching the other programs.
    */

    if (open_shm(1) != 0) {
        close_shm();
        return -1;
    }

    created = 1;

    memcpy(data, &INITIAL_VALUES, sizeof(SharedData));

    return 0;
}


void shm_destroy(void)
{
    /*
    Remove the shared memory.

    This function must only be called by the main process,
    after all the other programs have terminated.
    */

#ifndef _WIN32
    /* On Windows, the shared memory disappears when the last process closes it. */
    if (created) {
        shm_unlink(SEGMENT_NAME);
        sem_unlink(LOCK_NAME);
    }
#endif

    created = 0;

    close_shm();
}


int shm_get(const char *variable_name, void *value)
{
    /* Copy the value of a variable from shared memory to value. */

    const Variable *variable = find_variable(variable_name);

    if (variable == NULL || attach() != 0) {
        return -1;
    }

    lock_acquire();
    memcpy(value, (const char *)data + variable->offset, variable->size);
    lock_release();

    return 0;
}


int shm_set(const char *variable_name, const void *new_value)
{
    /* Copy new_value into the variable stored in shared memory. */

    const Variable *variable = find_variable(variable_name);

    if (variable == NULL || attach() != 0) {
        return -1;
    }

    lock_acquire();
    memcpy((char *)data + variable->offset, new_value, variable->size);
    lock_release();

    return 0;
}
