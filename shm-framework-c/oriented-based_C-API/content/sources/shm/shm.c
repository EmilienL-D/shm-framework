#define _DEFAULT_SOURCE

#include "shm.h"

#include <stdio.h>
#include <stdlib.h>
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

#define SHM_MAGIC UINT32_C(0x53484D33)
#define SHM_VERSION UINT32_C(3)
#define OBJECT_NAME_SIZE \
    (SHM_IDENTIFIER_MAX + 2 * SHM_VARIABLE_NAME_MAX + 32)

typedef struct {
    char name[SHM_VARIABLE_NAME_MAX + 1];
    SHMValue value;
    size_t byte_capacity;
} SHMRow;

typedef struct {
    uint32_t magic;
    uint32_t version;
    size_t count;
    SHMRow rows[SHM_MAX_VARIABLES];
} SHMData;

typedef struct {
    void *address;
    size_t size;
#ifdef _WIN32
    HANDLE mapping;
#endif
} SHMBinary;

typedef struct {
    char identifier[SHM_IDENTIFIER_MAX + 1];
    SHMData *data;
    int owner;
    size_t lock_count;
    SHMBinary binaries[SHM_MAX_VARIABLES];
#ifdef _WIN32
    HANDLE mapping;
    HANDLE locks[SHM_MAX_VARIABLES];
#else
    sem_t *locks[SHM_MAX_VARIABLES];
#endif
} SHMState;

static int fail(const char *message)
{
    fprintf(stderr, "[SHM] ERROR: %s\n", message);
    return -1;
}

static int valid_identifier(const char *identifier)
{
    size_t i;

    if (identifier == NULL || identifier[0] == '\0' ||
        strlen(identifier) > SHM_IDENTIFIER_MAX) {
        return 0;
    }

    for (i = 0; identifier[i] != '\0'; i++) {
        if (!((identifier[i] >= 'a' && identifier[i] <= 'z') ||
              (identifier[i] >= 'A' && identifier[i] <= 'Z') ||
              (identifier[i] >= '0' && identifier[i] <= '9')) &&
            identifier[i] != '_' && identifier[i] != '-') {
            return 0;
        }
    }
    return 1;
}

static int valid_value(const SHMValue *value)
{
    if (value == NULL) {
        return 0;
    }

    switch (value->type) {
    case SHM_TYPE_INT:
    case SHM_TYPE_DOUBLE:
    case SHM_TYPE_BYTES:
        return 1;
    case SHM_TYPE_BOOL:
        return value->as.boolean == 0 || value->as.boolean == 1;
    case SHM_TYPE_STRING:
        return memchr(value->as.string, '\0', sizeof(value->as.string)) != NULL;
    default:
        return 0;
    }
}

static int valid_variable_name(const char *name)
{
    return name != NULL && name[0] != '\0' &&
           strlen(name) <= SHM_VARIABLE_NAME_MAX;
}

static int lock_acquire(SHMState *state, size_t index)
{
#ifdef _WIN32
    DWORD result = WaitForSingleObject(state->locks[index], INFINITE);
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
        return fail("Unable to acquire the variable lock.");
    }
#else
    while (sem_wait(state->locks[index]) != 0) {
        if (errno != EINTR) {
            return fail("Unable to acquire the variable lock.");
        }
    }
#endif
    return 0;
}

static int lock_release(SHMState *state, size_t index)
{
#ifdef _WIN32
    if (!ReleaseMutex(state->locks[index])) {
        return fail("Unable to release the variable lock.");
    }
#else
    if (sem_post(state->locks[index]) != 0) {
        return fail("Unable to release the variable lock.");
    }
#endif
    return 0;
}

static void close_state(SHMState *state)
{
    size_t i;
    if (state == NULL) {
        return;
    }
#ifdef _WIN32
    if (state->data != NULL) UnmapViewOfFile(state->data);
    if (state->mapping != NULL) CloseHandle(state->mapping);
    for (i = 0; i < state->lock_count; i++) {
        if (state->locks[i] != NULL) CloseHandle(state->locks[i]);
    }
#else
    if (state->data != NULL) munmap(state->data, sizeof(SHMData));
    for (i = 0; i < state->lock_count; i++) {
        if (state->locks[i] != NULL) sem_close(state->locks[i]);
    }
#endif
    for (i = 0; i < SHM_MAX_VARIABLES; i++) {
        if (state->binaries[i].address != NULL) {
#ifdef _WIN32
            UnmapViewOfFile(state->binaries[i].address);
            if (state->binaries[i].mapping != NULL) {
                CloseHandle(state->binaries[i].mapping);
            }
#else
            munmap(state->binaries[i].address, state->binaries[i].size);
#endif
        }
    }
    free(state);
}

static void object_methods(SHM *self);

static void make_segment_name(const char *identifier, char *name, size_t size)
{
#ifdef _WIN32
    snprintf(name, size, "shm_framework_%s", identifier);
#else
    snprintf(name, size, "/shm_framework_%s", identifier);
#endif
}

static int make_variable_lock_name(const char *identifier,
                                   const char *variable,
                                   char *name, size_t size)
{
    static const char hex[] = "0123456789abcdef";
    size_t position;
    size_t i;
    int written;

#ifdef _WIN32
    written = snprintf(name, size, "shm_framework_%s_var_", identifier);
#else
    written = snprintf(name, size, "/shm_framework_%s_var_", identifier);
#endif
    if (written < 0 || (size_t)written >= size) return -1;
    position = (size_t)written;

    for (i = 0; variable[i] != '\0'; i++) {
        unsigned char byte = (unsigned char)variable[i];
        if (position + 2 >= size) return -1;
        name[position++] = hex[byte >> 4];
        name[position++] = hex[byte & 0x0f];
    }
    if (position + sizeof("_lock") > size) return -1;
    memcpy(name + position, "_lock", sizeof("_lock"));
    return 0;
}

static int make_binary_segment_name(const char *identifier,
                                    const char *variable,
                                    char *name, size_t size)
{
    static const char hex[] = "0123456789abcdef";
    size_t position;
    size_t i;
    int written;

#ifdef _WIN32
    written = snprintf(name, size, "shm_framework_%s_bytes_", identifier);
#else
    written = snprintf(name, size, "/shm_framework_%s_bytes_", identifier);
#endif
    if (written < 0 || (size_t)written >= size) return -1;
    position = (size_t)written;

    for (i = 0; variable[i] != '\0'; i++) {
        unsigned char byte = (unsigned char)variable[i];
        if (position + 2 >= size) return -1;
        name[position++] = hex[byte >> 4];
        name[position++] = hex[byte & 0x0f];
    }
    name[position] = '\0';
    return 0;
}

static int open_segment(SHMState *state, int create)
{
    char name[OBJECT_NAME_SIZE];
    make_segment_name(state->identifier, name, sizeof(name));
#ifdef _WIN32
    if (create) {
        state->mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL,
                                            PAGE_READWRITE, 0,
                                            (DWORD)sizeof(SHMData), name);
        if (state->mapping == NULL) {
            return fail("Unable to create the shared memory.");
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            return fail("This shared memory already exists.");
        }
    } else {
        state->mapping = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
        if (state->mapping == NULL) {
            return fail("Unable to open the shared memory.");
        }
    }
    state->data = (SHMData *)MapViewOfFile(state->mapping,
                                           FILE_MAP_ALL_ACCESS, 0, 0,
                                           sizeof(SHMData));
    if (state->data == NULL) return fail("Unable to map the shared memory.");
#else
    int descriptor = shm_open(name,
                               create ? O_CREAT | O_EXCL | O_RDWR : O_RDWR,
                               0600);
    void *address;

    if (descriptor < 0) {
        if (create && errno == EEXIST) {
            return fail("This shared memory already exists.");
        }
        return fail("Unable to open the shared memory.");
    }
    if (create && ftruncate(descriptor, (off_t)sizeof(SHMData)) != 0) {
        close(descriptor);
        shm_unlink(name);
        return fail("Unable to size the shared memory.");
    }
    address = mmap(NULL, sizeof(SHMData), PROT_READ | PROT_WRITE,
                   MAP_SHARED, descriptor, 0);
    close(descriptor);
    if (address == MAP_FAILED) {
        if (create) shm_unlink(name);
        return fail("Unable to map the shared memory.");
    }
    state->data = (SHMData *)address;
#endif
    return 0;
}

static int open_variable_lock(SHMState *state, size_t index, int create)
{
    char name[OBJECT_NAME_SIZE];
    if (make_variable_lock_name(state->identifier,
                                state->data->rows[index].name,
                                name, sizeof(name)) != 0) {
        return fail("Unable to create a variable-lock name.");
    }
#ifdef _WIN32
    if (create) {
        SetLastError(ERROR_SUCCESS);
        state->locks[index] = CreateMutexA(NULL, FALSE, name);
    } else {
        state->locks[index] = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, name);
    }
    if (state->locks[index] == NULL) {
        return fail("Unable to open a variable lock.");
    }
    if (create && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(state->locks[index]);
        state->locks[index] = NULL;
        return fail("A variable lock with this name already exists.");
    }
#else
    state->locks[index] = sem_open(name, create ? O_CREAT | O_EXCL : 0,
                                   0600, 1);
    if (state->locks[index] == SEM_FAILED) {
        state->locks[index] = NULL;
        return fail("Unable to open a variable lock.");
    }
#endif
    state->lock_count++;
    return 0;
}

static int open_binary_segment(SHMState *state, size_t index, int create)
{
    SHMBinary *binary = &state->binaries[index];
    char name[OBJECT_NAME_SIZE];
    size_t payload_capacity = state->data->rows[index].byte_capacity;

    if (payload_capacity == 0 || payload_capacity > SIZE_MAX - sizeof(size_t) ||
        make_binary_segment_name(state->identifier,
                                 state->data->rows[index].name,
                                 name, sizeof(name)) != 0) {
        return fail("Invalid binary variable capacity or name.");
    }
    binary->size = sizeof(size_t) + payload_capacity;

#ifdef _WIN32
    if (create) {
        uint64_t mapping_size = (uint64_t)binary->size;
        SetLastError(ERROR_SUCCESS);
        binary->mapping = CreateFileMappingA(
            INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
            (DWORD)(mapping_size >> 32), (DWORD)mapping_size, name);
        if (binary->mapping == NULL) {
            return fail("Unable to create the binary variable segment.");
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(binary->mapping);
            binary->mapping = NULL;
            return fail("A binary variable segment with this name exists.");
        }
    } else {
        binary->mapping = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
        if (binary->mapping == NULL) {
            return fail("Unable to open the binary variable segment.");
        }
    }
    binary->address = MapViewOfFile(binary->mapping, FILE_MAP_ALL_ACCESS,
                                    0, 0, binary->size);
    if (binary->address == NULL) {
        CloseHandle(binary->mapping);
        binary->mapping = NULL;
        return fail("Unable to map the binary variable segment.");
    }
#else
    {
        int descriptor = shm_open(
            name, create ? O_CREAT | O_EXCL | O_RDWR : O_RDWR, 0600);
        void *address;
        off_t file_size = (off_t)binary->size;

        if (descriptor < 0) {
            return fail("Unable to open the binary variable segment.");
        }
        if (create &&
            (file_size < 0 || (uintmax_t)file_size != (uintmax_t)binary->size ||
             ftruncate(descriptor, file_size) != 0)) {
            close(descriptor);
            shm_unlink(name);
            return fail("Unable to size the binary variable segment.");
        }
        address = mmap(NULL, binary->size, PROT_READ | PROT_WRITE,
                       MAP_SHARED, descriptor, 0);
        close(descriptor);
        if (address == MAP_FAILED) {
            if (create) shm_unlink(name);
            return fail("Unable to map the binary variable segment.");
        }
        binary->address = address;
    }
#endif
    if (create) {
        *(size_t *)binary->address = 0;
    }
    return 0;
}

static int find_row(const SHMData *data, const char *name)
{
    size_t i;
    for (i = 0; i < data->count; i++) {
        if (strcmp(data->rows[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int method_get(SHM *self, const char *name, SHMValue *value)
{
    SHMState *state;
    int index;
    int status = 0;

    if (self == NULL || self->_state == NULL || !valid_variable_name(name) ||
        value == NULL) {
        return fail("Invalid SHM handle, variable name, or output value.");
    }
    state = (SHMState *)self->_state;
    index = find_row(state->data, name);
    if (index < 0) {
        return fail("The requested variable does not exist.");
    }
    if (state->data->rows[index].value.type == SHM_TYPE_BYTES) {
        return fail("Use get_bytes() to read this variable.");
    }
    if (lock_acquire(state, (size_t)index) != 0) return -1;
    *value = state->data->rows[index].value;
    if (lock_release(state, (size_t)index) != 0) status = -1;
    return status;
}

static int method_set(SHM *self, const char *name, const SHMValue *value)
{
    SHMState *state;
    int index;
    int status = 0;

    if (self == NULL || self->_state == NULL || !valid_variable_name(name) ||
        !valid_value(value)) {
        return fail("Invalid SHM handle, variable name, or value.");
    }
    state = (SHMState *)self->_state;
    index = find_row(state->data, name);
    if (index < 0) {
        return fail("The requested variable does not exist.");
    }
    if (value->type == SHM_TYPE_BYTES) {
        return fail("Use set_bytes() to write binary variables.");
    }
    if (state->data->rows[index].value.type != value->type) {
        return fail("The value type does not match the variable schema.");
    }
    if (lock_acquire(state, (size_t)index) != 0) return -1;
    state->data->rows[index].value = *value;
    if (lock_release(state, (size_t)index) != 0) status = -1;
    return status;
}

static int method_get_bytes(SHM *self, const char *name, void *buffer,
                            size_t buffer_capacity, size_t *size)
{
    SHMState *state;
    size_t index;
    size_t stored_size;
    int status = 0;
    int row_index;

    if (self == NULL || self->_state == NULL || !valid_variable_name(name) ||
        size == NULL || (buffer == NULL && buffer_capacity != 0)) {
        return fail("Invalid SHM handle, variable name, or output buffer.");
    }
    state = (SHMState *)self->_state;
    row_index = find_row(state->data, name);
    if (row_index < 0) return fail("The requested variable does not exist.");
    index = (size_t)row_index;
    if (state->data->rows[index].value.type != SHM_TYPE_BYTES) {
        return fail("The requested variable is not binary.");
    }
    if (lock_acquire(state, index) != 0) return -1;

    stored_size = *(const size_t *)state->binaries[index].address;
    if (stored_size > state->data->rows[index].byte_capacity) {
        status = fail("Invalid binary data size in shared memory.");
    } else {
        *size = stored_size;
        if (buffer != NULL && buffer_capacity < stored_size) {
            status = fail("Output buffer is too small; required size returned.");
        } else if (buffer != NULL && stored_size > 0) {
            memcpy(buffer,
                   (const unsigned char *)state->binaries[index].address +
                       sizeof(size_t),
                   stored_size);
        }
    }

    if (lock_release(state, index) != 0) status = -1;
    return status;
}

static int method_set_bytes(SHM *self, const char *name, const void *data,
                            size_t size)
{
    SHMState *state;
    size_t index;
    int row_index;
    int status = 0;

    if (self == NULL || self->_state == NULL || !valid_variable_name(name) ||
        (data == NULL && size != 0)) {
        return fail("Invalid SHM handle, variable name, or binary data.");
    }
    state = (SHMState *)self->_state;
    row_index = find_row(state->data, name);
    if (row_index < 0) return fail("The requested variable does not exist.");
    index = (size_t)row_index;
    if (state->data->rows[index].value.type != SHM_TYPE_BYTES) {
        return fail("The requested variable is not binary.");
    }
    if (size > state->data->rows[index].byte_capacity) {
        return fail("Binary data exceeds the capacity declared in the schema.");
    }
    if (lock_acquire(state, index) != 0) return -1;

    if (size > 0) {
        memcpy((unsigned char *)state->binaries[index].address + sizeof(size_t),
               data, size);
    }
    *(size_t *)state->binaries[index].address = size;

    if (lock_release(state, index) != 0) status = -1;
    return status;
}

static int method_close(SHM *self)
{
    if (self == NULL || self->_state == NULL) {
        return fail("The SHM handle is not open.");
    }
    close_state((SHMState *)self->_state);
    memset(self, 0, sizeof(*self));
    return 0;
}

static int method_destroy(SHM *self)
{
    SHMState *state;
    int status = 0;

    if (self == NULL || self->_state == NULL) {
        return fail("The SHM handle is not open.");
    }
    state = (SHMState *)self->_state;
    if (!state->owner) {
        return fail("Only the SHM creator may destroy it.");
    }
#ifndef _WIN32
    {
        char name[OBJECT_NAME_SIZE];
        size_t i;
        for (i = 0; i < state->lock_count; i++) {
            if (make_variable_lock_name(state->identifier,
                                        state->data->rows[i].name,
                                        name, sizeof(name)) != 0 ||
                sem_unlink(name) != 0) {
                status = fail("Unable to unlink a variable lock.");
            }
        }
        for (i = 0; i < state->data->count; i++) {
            if (state->binaries[i].address != NULL) {
                if (make_binary_segment_name(state->identifier,
                                             state->data->rows[i].name,
                                             name, sizeof(name)) != 0 ||
                    shm_unlink(name) != 0) {
                    status = fail("Unable to unlink a binary variable segment.");
                }
            }
        }
        make_segment_name(state->identifier, name, sizeof(name));
        if (shm_unlink(name) != 0) {
            status = fail("Unable to unlink the shared memory.");
        }
    }
#endif
    close_state(state);
    memset(self, 0, sizeof(*self));
    return status;
}

static void object_methods(SHM *self)
{
    self->get = method_get;
    self->set = method_set;
    self->get_bytes = method_get_bytes;
    self->set_bytes = method_set_bytes;
    self->close = method_close;
    self->destroy = method_destroy;
}

static int initialize_object(SHM *self, const char *identifier, int create)
{
    SHMState *state;

    if (self == NULL || self->_state != NULL || !valid_identifier(identifier)) {
        return fail("Invalid SHM object or identifier.");
    }
    state = (SHMState *)calloc(1, sizeof(*state));
    if (state == NULL) return fail("Unable to allocate the SHM handle.");
    strcpy(state->identifier, identifier);

    if (open_segment(state, create) != 0) {
        close_state(state);
        return -1;
    }
    if (create) {
        memset(state->data, 0, sizeof(SHMData));
        state->owner = 1;
    } else {
        if (state->data->magic != SHM_MAGIC ||
            state->data->version != SHM_VERSION ||
            state->data->count > SHM_MAX_VARIABLES) {
            close_state(state);
            return fail("The shared-memory schema is invalid or incompatible.");
        }
        {
            size_t i;
            for (i = 0; i < state->data->count; i++) {
                size_t j;
                SHMRow *row = &state->data->rows[i];
                if (memchr(state->data->rows[i].name, '\0',
                           sizeof(state->data->rows[i].name)) == NULL ||
                    !valid_variable_name(row->name) ||
                    !valid_value(&row->value) ||
                    (row->value.type == SHM_TYPE_BYTES
                         ? row->byte_capacity == 0
                         : row->byte_capacity != 0)) {
                    close_state(state);
                    return fail("Unable to open the fixed SHM schema.");
                }
                for (j = 0; j < i; j++) {
                    if (strcmp(state->data->rows[i].name,
                               state->data->rows[j].name) == 0) {
                        close_state(state);
                        return fail("The shared-memory schema has duplicate names.");
                    }
                }
                if (open_variable_lock(state, i, 0) != 0) {
                    close_state(state);
                    return fail("Unable to open the fixed SHM schema.");
                }
                if (row->value.type == SHM_TYPE_BYTES &&
                    open_binary_segment(state, i, 0) != 0) {
                    close_state(state);
                    return fail("Unable to open a binary variable segment.");
                }
            }
        }
    }
    self->_state = state;
    object_methods(self);
    return 0;
}

int SHM_create(SHM *self, const char *identifier,
               const SHMVariable *variables, size_t variable_count)
{
    SHMState *state;
    size_t i;

    if (variable_count > SHM_MAX_VARIABLES ||
        (variable_count > 0 && variables == NULL)) {
        return fail("Invalid initial variable list.");
    }
    for (i = 0; i < variable_count; i++) {
        size_t j;
        if (!valid_variable_name(variables[i].name) ||
            !valid_value(&variables[i].value) ||
            (variables[i].value.type == SHM_TYPE_BYTES
                 ? variables[i].capacity == 0
                 : variables[i].capacity != 0)) {
            return fail("Invalid initial variable.");
        }
        for (j = 0; j < i; j++) {
            if (strcmp(variables[i].name, variables[j].name) == 0) {
                return fail("Duplicate variable in the fixed SHM schema.");
            }
        }
    }
    if (initialize_object(self, identifier, 1) != 0) return -1;
    state = (SHMState *)self->_state;

    for (i = 0; i < variable_count; i++) {
        strcpy(state->data->rows[i].name, variables[i].name);
        state->data->rows[i].value = variables[i].value;
        state->data->rows[i].byte_capacity = variables[i].capacity;
    }
    state->data->count = variable_count;
    for (i = 0; i < variable_count; i++) {
        if (open_variable_lock(state, i, 1) != 0 ||
            (state->data->rows[i].value.type == SHM_TYPE_BYTES &&
             open_binary_segment(state, i, 1) != 0)) {
            self->destroy(self);
            return -1;
        }
    }
    state->data->magic = SHM_MAGIC;
    state->data->version = SHM_VERSION;
    return 0;
}

int SHM_connect(SHM *self, const char *identifier)
{
    return initialize_object(self, identifier, 0);
}
