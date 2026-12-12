#ifndef PROG_1_TO_SHM_HEADER_H
#define PROG_1_TO_SHM_HEADER_H

/*
Every function returns 0 on success and -1 on failure.
The value is read from (get) or written to (set) the variable, whatever its type:
pass the address of a variable of the same type as the one declared in SharedData.
*/

int get(const char *variable_name, void *value);
int set(const char *variable_name, const void *new_value);

#endif
