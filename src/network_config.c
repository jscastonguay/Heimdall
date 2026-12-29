#include <errno.h>
#include <string.h>

#include <zephyr/data/json.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/sys/util.h>

#include "network_config.h"

struct network_request {
    char *mode;
    char *address;
    char *netmask;
    char *gateway;
};

static const struct json_obj_descr network_request_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct network_request, mode, JSON_TOK_STRING),
    JSON_OBJ_DESCR_PRIM(struct network_request, address, JSON_TOK_STRING),
    JSON_OBJ_DESCR_PRIM(struct network_request, netmask, JSON_TOK_STRING),
    JSON_OBJ_DESCR_PRIM(struct network_request, gateway, JSON_TOK_STRING),
};

static bool is_valid_netmask(const struct net_in_addr *netmask)
{
    bool saw_zero = false;

    for (size_t i = 0; i < sizeof(netmask->s4_addr); i++) {
        for (int bit = 7; bit >= 0; bit--) {
            bool set = (netmask->s4_addr[i] & BIT(bit)) != 0;

            if (!set) {
                saw_zero = true;
            } else if (saw_zero) {
                return false;
            }
        }
    }

    return true;
}

int network_settings_validate(const struct network_settings *settings)
{
    if (settings == NULL ||
        (settings->mode != NETWORK_MODE_DHCP &&
         settings->mode != NETWORK_MODE_STATIC)) {
        return -EINVAL;
    }

    if (settings->mode == NETWORK_MODE_STATIC &&
        !is_valid_netmask(&settings->netmask)) {
        return -EINVAL;
    }

    return 0;
}

int network_settings_parse(char *payload, size_t length,
               const struct network_settings *current,
               struct network_settings *settings)
{
    struct network_request request = { 0 };
    int64_t fields;
    int ret;

    if (payload == NULL || current == NULL || settings == NULL || length == 0) {
        return -EINVAL;
    }

    fields = json_obj_parse(payload, length, network_request_descr,
                ARRAY_SIZE(network_request_descr), &request);
    if (fields < 0 || (fields & BIT(0)) == 0 || request.mode == NULL) {
        return -EINVAL;
    }

    *settings = *current;
    if (strcmp(request.mode, "dhcp") == 0) {
        settings->mode = NETWORK_MODE_DHCP;
        return 0;
    }

    if (strcmp(request.mode, "static") != 0 ||
        (fields & (BIT(0) | BIT(1) | BIT(2) | BIT(3))) !=
            (BIT(0) | BIT(1) | BIT(2) | BIT(3)) ||
        request.address == NULL || request.netmask == NULL || request.gateway == NULL) {
        return -EINVAL;
    }

    ret = net_addr_pton(NET_AF_INET, request.address, &settings->address);
    if (ret < 0) {
        return ret;
    }

    ret = net_addr_pton(NET_AF_INET, request.netmask, &settings->netmask);
    if (ret < 0 || !is_valid_netmask(&settings->netmask)) {
        return -EINVAL;
    }

    ret = net_addr_pton(NET_AF_INET, request.gateway, &settings->gateway);
    if (ret < 0) {
        return ret;
    }

    settings->mode = NETWORK_MODE_STATIC;
    return 0;
}
