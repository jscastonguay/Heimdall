#ifndef HEIMDALL_NETWORK_CONFIG_H
#define HEIMDALL_NETWORK_CONFIG_H

#include <stddef.h>

#include "app_settings.h"

int network_settings_parse(char *payload, size_t length,
               const struct network_settings *current,
               struct network_settings *settings);
int network_settings_validate(const struct network_settings *settings);

#endif
