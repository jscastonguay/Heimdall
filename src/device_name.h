#ifndef HEIMDALL_DEVICE_NAME_H
#define HEIMDALL_DEVICE_NAME_H

#include <stddef.h>

#define DEVICE_NAME_MAX_LENGTH 32
#define DEVICE_NAME_BUFFER_SIZE (DEVICE_NAME_MAX_LENGTH + 1)

int device_name_init(void);
int device_name_copy(char *buffer, size_t buffer_size);
int device_name_update(const char *name);

#endif
