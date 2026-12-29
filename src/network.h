#ifndef HEIMDALL_NETWORK_H
#define HEIMDALL_NETWORK_H

#include <stdbool.h>

#include "app_settings.h"

struct network_status {
    struct network_settings settings;
    char current_ipv4[NET_IPV4_ADDR_LEN];
    bool pending;
    int error;
};

int network_init(void);
void network_get_status(struct network_status *status);
int network_submit_settings(const struct network_settings *settings);

#endif
