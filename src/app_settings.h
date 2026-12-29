#ifndef HEIMDALL_APP_SETTINGS_H
#define HEIMDALL_APP_SETTINGS_H

#include <zephyr/net/net_ip.h>

enum network_mode {
    NETWORK_MODE_DHCP,
    NETWORK_MODE_STATIC,
};

struct network_settings {
    enum network_mode mode;
    struct net_in_addr address;
    struct net_in_addr netmask;
    struct net_in_addr gateway;
};

#endif
