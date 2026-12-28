#ifndef HEIMDALL_STORAGE_H
#define HEIMDALL_STORAGE_H

#include <stddef.h>

#include "app_settings.h"

int storage_init(void);
int storage_load_name(char *name, size_t name_size);
int storage_save_name(const char *name);
int storage_load_network(struct network_settings *settings);
int storage_save_network(const struct network_settings *settings);

#endif
