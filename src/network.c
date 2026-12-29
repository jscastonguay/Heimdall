#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/dhcpv4.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/sys/printk.h>

#include "network.h"
#include "network_config.h"
#include "storage.h"
#include "web.h"

static K_MUTEX_DEFINE(network_state_lock);
static struct net_if *network_iface;
static struct network_settings active_network;
static struct network_settings pending_network;
static char current_ipv4[NET_IPV4_ADDR_LEN];
static bool network_change_pending;
static int network_apply_error;

static void network_config_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(network_config_work, network_config_work_handler);
static struct net_mgmt_event_callback ipv4_callback;

static void ipv4_address_handler(struct net_mgmt_event_callback *callback,
                 uint64_t event, struct net_if *iface)
{
    char address[NET_IPV4_ADDR_LEN] = { 0 };

    ARG_UNUSED(callback);

    if (event == NET_EVENT_IPV4_ADDR_ADD && iface->config.ip.ipv4 != NULL) {
        for (int i = 0; i < NET_IF_MAX_IPV4_ADDR; i++) {
            struct net_if_addr *entry = &iface->config.ip.ipv4->unicast[i].ipv4;

            if (!entry->is_added ||
                (entry->addr_type != NET_ADDR_DHCP &&
                 entry->addr_type != NET_ADDR_MANUAL)) {
                continue;
            }

            net_addr_ntop(NET_AF_INET, &entry->address.in_addr,
                      address, sizeof(address));
            break;
        }
    }

    k_mutex_lock(&network_state_lock, K_FOREVER);
    snprintk(current_ipv4, sizeof(current_ipv4), "%s", address);
    k_mutex_unlock(&network_state_lock);

    if (address[0] != '\0') {
        printk("Interface Ethernet prête. Ouvrir http://%s/\n", address);
    }
}

static int initialize_default_settings(void)
{
    int ret;

    active_network.mode = NETWORK_MODE_DHCP;
    ret = net_addr_pton(NET_AF_INET, "192.168.1.50", &active_network.address);
    if (ret < 0) {
        return ret;
    }

    ret = net_addr_pton(NET_AF_INET, "255.255.255.0", &active_network.netmask);
    if (ret < 0) {
        return ret;
    }

    return net_addr_pton(NET_AF_INET, "192.168.1.1", &active_network.gateway);
}

static int configure_static_network(struct net_if *iface,
                    const struct network_settings *settings)
{
    if (net_if_ipv4_addr_add(iface, &settings->address, NET_ADDR_MANUAL, 0) == NULL) {
        return -EADDRNOTAVAIL;
    }

    if (!net_if_ipv4_set_netmask_by_addr(iface, &settings->address, &settings->netmask)) {
        (void)net_if_ipv4_addr_rm(iface, &settings->address);
        return -EINVAL;
    }

    net_if_ipv4_set_gw(iface, &settings->gateway);
    return 0;
}

static int apply_network_settings(struct net_if *iface,
                  const struct network_settings *current,
                  const struct network_settings *requested)
{
    struct net_in_addr no_gateway = { 0 };

    if (current->mode == requested->mode &&
        (current->mode == NETWORK_MODE_DHCP ||
         net_ipv4_addr_cmp(&current->address, &requested->address))) {
        if (current->mode == NETWORK_MODE_DHCP) {
            return 0;
        }

        if (!net_if_ipv4_set_netmask_by_addr(iface, &requested->address,
                             &requested->netmask)) {
            return -EINVAL;
        }
        net_if_ipv4_set_gw(iface, &requested->gateway);
        return 0;
    }

    if (current->mode == NETWORK_MODE_DHCP) {
        net_dhcpv4_stop(iface);
    } else if (!net_if_ipv4_addr_rm(iface, &current->address)) {
        return -EBUSY;
    }

    net_if_ipv4_set_gw(iface, &no_gateway);

    if (requested->mode == NETWORK_MODE_DHCP) {
        net_dhcpv4_start(iface);
        return 0;
    }

    return configure_static_network(iface, requested);
}

static int restore_network_settings(struct net_if *iface,
                    const struct network_settings *attempted,
                    const struct network_settings *original)
{
    struct net_in_addr no_gateway = { 0 };

    if (attempted->mode == NETWORK_MODE_DHCP) {
        net_dhcpv4_stop(iface);
    } else {
        (void)net_if_ipv4_addr_rm(iface, &attempted->address);
    }

    net_if_ipv4_set_gw(iface, &no_gateway);
    if (original->mode == NETWORK_MODE_DHCP) {
        net_dhcpv4_start(iface);
        return 0;
    }

    return configure_static_network(iface, original);
}

static int start_configured_network(struct net_if *iface)
{
    if (active_network.mode == NETWORK_MODE_DHCP) {
        net_dhcpv4_start(iface);
        printk("Configuration IPv4 par DHCP demandée\n");
        return 0;
    }

    int ret = configure_static_network(iface, &active_network);

    if (ret == 0) {
        char address[NET_IPV4_ADDR_LEN];

        net_addr_ntop(NET_AF_INET, &active_network.address, address, sizeof(address));
        printk("Configuration IPv4 statique appliquée : %s\n", address);
    }

    return ret;
}

int network_init(void)
{
    struct network_settings saved_settings;
    int ret;

    ret = initialize_default_settings();
    if (ret < 0) {
        printk("Erreur %d : initialisation des paramètres IPv4\n", ret);
        return ret;
    }

    ret = storage_load_network(&saved_settings);
    if (ret == 0) {
        if (network_settings_validate(&saved_settings) < 0) {
            printk("Erreur : masque réseau ZMS invalide\n");
            return -EINVAL;
        }
        active_network = saved_settings;
    } else if (ret != -ENOENT) {
        return ret;
    }

    network_iface = net_if_get_default();
    if (network_iface == NULL) {
        printk("Erreur : aucune interface réseau par défaut\n");
        return -ENODEV;
    }

    net_mgmt_init_event_callback(&ipv4_callback, ipv4_address_handler,
                     NET_EVENT_IPV4_ADDR_ADD | NET_EVENT_IPV4_ADDR_DEL);
    net_mgmt_add_event_callback(&ipv4_callback);

    ret = start_configured_network(network_iface);
    if (ret < 0) {
        printk("Erreur %d : application de la configuration réseau sauvegardée\n", ret);
    }

    return ret;
}

void network_get_status(struct network_status *status)
{
    k_mutex_lock(&network_state_lock, K_FOREVER);
    status->settings = active_network;
    snprintk(status->current_ipv4, sizeof(status->current_ipv4), "%s", current_ipv4);
    status->pending = network_change_pending;
    status->error = network_apply_error;
    k_mutex_unlock(&network_state_lock);
}

int network_submit_settings(const struct network_settings *settings)
{
    int ret;

    ret = network_settings_validate(settings);
    if (ret < 0) {
        return ret;
    }

    k_mutex_lock(&network_state_lock, K_FOREVER);
    if (network_change_pending) {
        k_mutex_unlock(&network_state_lock);
        return -EBUSY;
    }

    pending_network = *settings;
    network_change_pending = true;
    network_apply_error = 0;
    k_mutex_unlock(&network_state_lock);

    ret = k_work_reschedule(&network_config_work, K_MSEC(1500));
    if (ret < 0) {
        k_mutex_lock(&network_state_lock, K_FOREVER);
        network_change_pending = false;
        network_apply_error = ret;
        k_mutex_unlock(&network_state_lock);
        return ret;
    }

    return 0;
}

static void network_config_work_handler(struct k_work *work)
{
    struct network_settings current;
    struct network_settings requested;
    int ret;
    int rollback_ret = 0;
    int start_ret;

    ARG_UNUSED(work);

    k_mutex_lock(&network_state_lock, K_FOREVER);
    current = active_network;
    requested = pending_network;
    k_mutex_unlock(&network_state_lock);

    ret = web_server_stop();
    if (ret < 0 && ret != -EALREADY) {
        printk("Erreur %d : arrêt du serveur HTTP avant changement réseau\n", ret);
        goto finish;
    }

    k_msleep(100);
    ret = apply_network_settings(network_iface, &current, &requested);
    if (ret < 0) {
        printk("Erreur %d : application de la configuration réseau\n", ret);
        rollback_ret = restore_network_settings(network_iface, &requested, &current);
        if (rollback_ret < 0) {
            printk("Erreur %d : restauration de l'ancienne configuration réseau\n",
                   rollback_ret);
        }
    } else {
        ret = storage_save_network(&requested);
        if (ret < 0) {
            printk("Erreur %d : sauvegarde de la configuration réseau dans ZMS\n", ret);
            rollback_ret = restore_network_settings(network_iface, &requested,
                                &current);
            if (rollback_ret < 0) {
                printk("Erreur %d : restauration de l'ancienne configuration réseau\n",
                       rollback_ret);
            }
        } else {
            k_mutex_lock(&network_state_lock, K_FOREVER);
            active_network = requested;
            k_mutex_unlock(&network_state_lock);
        }
    }

    start_ret = web_server_start();
    if (start_ret < 0) {
        printk("Erreur %d : redémarrage du serveur HTTP\n", start_ret);
        if (ret == 0) {
            ret = start_ret;
        }
    }

finish:
    k_mutex_lock(&network_state_lock, K_FOREVER);
    network_change_pending = false;
    network_apply_error = ret < 0 ? ret : rollback_ret;
    k_mutex_unlock(&network_state_lock);
}
