#ifndef PROG_2_TO_SHM_HEADER_H
#define PROG_2_TO_SHM_HEADER_H

#include <stddef.h>

/*
Every function returns 0 on success and -1 on failure.
A value is a sequence of bytes: the buffer receives the value and *size its length.
*/

int get(const char *variable_name, void *buffer, size_t buffer_size, size_t *size);
int set(const char *variable_name, const void *new_value, size_t size);

#endif
