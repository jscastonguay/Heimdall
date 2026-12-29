#include <errno.h>
#include <string.h>

#include <zephyr/drivers/flash.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>
#include <zephyr/ztest.h>

#include "mqtt_config.h"
#include "storage.h"

#define STORAGE_PARTITION storage_partition

static void erase_storage_partition(void)
{
    const struct flash_area *area;
    int ret;

    ret = flash_area_open(PARTITION_ID(STORAGE_PARTITION), &area);
    zassert_ok(ret, "flash_area_open failed: %d", ret);
    ret = flash_area_erase(area, 0, area->fa_size);
    flash_area_close(area);
    zassert_ok(ret, "flash_area_erase failed: %d", ret);
}

static void prepare_storage(void *unused)
{
    ARG_UNUSED(unused);

    erase_storage_partition();
    zassert_ok(storage_init());
}

ZTEST_SUITE(heimdall_storage, NULL, NULL, prepare_storage, NULL, NULL);

ZTEST(heimdall_storage, test_missing_values_report_not_found)
{
    char name[33];
    struct network_settings settings;

    zassert_equal(storage_load_name(name, sizeof(name)), -ENOENT);
    zassert_equal(storage_load_network(&settings), -ENOENT);
}

ZTEST(heimdall_storage, test_name_is_saved_and_restored)
{
    char name[33] = { 0 };

    zassert_ok(storage_save_name("atelier"));
    zassert_equal(storage_load_name(name, sizeof(name)), sizeof("atelier"));
    zassert_equal(strcmp(name, "atelier"), 0);
}

ZTEST(heimdall_storage, test_name_validation)
{
    char oversized[34];
    char unterminated[33];

    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = '\0';
    memset(unterminated, 'x', sizeof(unterminated));
    zassert_equal(storage_save_name(NULL), -EINVAL);
    zassert_equal(storage_save_name(""), -EINVAL);
    zassert_equal(storage_save_name(oversized), -EINVAL);
    zassert_equal(storage_save_name(unterminated), -EINVAL);
}

ZTEST(heimdall_storage, test_network_configuration_is_saved_and_restored)
{
    struct network_settings settings = { .mode = NETWORK_MODE_STATIC };
    struct network_settings restored;

    zassert_ok(net_addr_pton(NET_AF_INET, "198.51.100.8", &settings.address));
    zassert_ok(net_addr_pton(NET_AF_INET, "255.255.255.0", &settings.netmask));
    zassert_ok(net_addr_pton(NET_AF_INET, "198.51.100.1", &settings.gateway));
    zassert_ok(storage_save_network(&settings));
    zassert_ok(storage_load_network(&restored));

    zassert_equal(restored.mode, settings.mode);
    zassert_mem_equal(&restored.address, &settings.address, sizeof(settings.address));
    zassert_mem_equal(&restored.netmask, &settings.netmask, sizeof(settings.netmask));
    zassert_mem_equal(&restored.gateway, &settings.gateway, sizeof(settings.gateway));
}

ZTEST(heimdall_storage, test_values_survive_zms_remount)
{
    char name[33] = { 0 };
    struct network_settings settings = { .mode = NETWORK_MODE_DHCP };
    struct network_settings restored;

    zassert_ok(storage_save_name("redemarrage"));
    zassert_ok(net_addr_pton(NET_AF_INET, "203.0.113.12", &settings.address));
    zassert_ok(net_addr_pton(NET_AF_INET, "255.255.255.0", &settings.netmask));
    zassert_ok(net_addr_pton(NET_AF_INET, "203.0.113.1", &settings.gateway));
    zassert_ok(storage_save_network(&settings));

    zassert_ok(storage_init());
    zassert_equal(storage_load_name(name, sizeof(name)), sizeof("redemarrage"));
    zassert_equal(strcmp(name, "redemarrage"), 0);
    zassert_ok(storage_load_network(&restored));
    zassert_equal(restored.mode, settings.mode);
    zassert_mem_equal(&restored.address, &settings.address, sizeof(settings.address));
    zassert_mem_equal(&restored.netmask, &settings.netmask, sizeof(settings.netmask));
    zassert_mem_equal(&restored.gateway, &settings.gateway, sizeof(settings.gateway));
}

ZTEST(heimdall_storage, test_repeated_updates_remain_readable)
{
    char name[33] = { 0 };

    for (unsigned int i = 0; i < 400; i++) {
        char updated_name[33];

        snprintk(updated_name, sizeof(updated_name), "node-%u", i);
        zassert_ok(storage_save_name(updated_name));
    }

    zassert_equal(storage_load_name(name, sizeof(name)), sizeof("node-399"));
    zassert_equal(strcmp(name, "node-399"), 0);
}

ZTEST(heimdall_storage, test_mqtt_settings_are_saved_and_restored)
{
    struct mqtt_settings settings;
    struct mqtt_settings restored;

    mqtt_settings_defaults(&settings);
    snprintk(settings.broker_host, sizeof(settings.broker_host), "broker.example");
    snprintk(settings.ca_certificate, sizeof(settings.ca_certificate),
	     "-----BEGIN CERTIFICATE-----\nAQID\n-----END CERTIFICATE-----\n");
    settings.tls_enabled = true;
    settings.publish_period_seconds = 17;
    settings.qos = 1;
    zassert_ok(mqtt_settings_validate(&settings));
    zassert_ok(storage_save_mqtt(&settings));
    zassert_ok(storage_load_mqtt(&restored));

    zassert_equal(strcmp(restored.broker_host, settings.broker_host), 0);
    zassert_equal(strcmp(restored.ca_certificate, settings.ca_certificate), 0);
    zassert_equal(restored.publish_period_seconds, 17);
    zassert_equal(restored.qos, 1);
    zassert_equal(restored.tls_enabled, true);
}
