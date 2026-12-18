#ifndef SHM_H
#define SHM_H

#include <stddef.h>
#include <stdint.h>

#define SHM_IDENTIFIER_MAX 63
#define SHM_VARIABLE_NAME_MAX 63
#define SHM_MAX_VARIABLES 64
#define SHM_STRING_MAX 255

typedef enum {
    SHM_TYPE_INT,
    SHM_TYPE_DOUBLE,
    SHM_TYPE_BOOL,
    SHM_TYPE_STRING,
    SHM_TYPE_BYTES
} SHMType;

typedef struct {
    SHMType type;
    union {
        int64_t integer;
        double real;
        int boolean;
        char string[SHM_STRING_MAX + 1];
    } as;
} SHMValue;

#define SHM_INT(value) \
    ((SHMValue){ .type = SHM_TYPE_INT, .as.integer = (int64_t)(value) })
#define SHM_DOUBLE(value) \
    ((SHMValue){ .type = SHM_TYPE_DOUBLE, .as.real = (double)(value) })
#define SHM_BOOL(value) \
    ((SHMValue){ .type = SHM_TYPE_BOOL, .as.boolean = !!(value) })
#define SHM_STRING(value) \
    ((SHMValue){ .type = SHM_TYPE_STRING, .as.string = (value) })
#define SHM_BYTES ((SHMValue){ .type = SHM_TYPE_BYTES })

typedef struct {
    const char *name;
    SHMValue value;
    size_t capacity;
} SHMVariable;

#define SHM_VARIABLE(name, value) { (name), (value), 0 }
#define SHM_BYTES_VARIABLE(name, capacity) \
    { (name), SHM_BYTES, (capacity) }

typedef struct SHM SHM;

struct SHM {
    void *_state;
    int (*get)(SHM *self, const char *name, SHMValue *value);
    int (*set)(SHM *self, const char *name, const SHMValue *value);
    int (*get_bytes)(SHM *self, const char *name, void *buffer,
                     size_t buffer_capacity, size_t *size);
    int (*set_bytes)(SHM *self, const char *name, const void *data,
                     size_t size);
    int (*close)(SHM *self);
    int (*destroy)(SHM *self);
};

#define SHM_INITIALIZER { 0 }

/* The creating process owns destroy(); connected processes should call close(). */
int SHM_create(SHM *self, const char *identifier,
               const SHMVariable *variables, size_t variable_count);
int SHM_connect(SHM *self, const char *identifier);

#endif
