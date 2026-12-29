#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>

#include "device_name.h"
#include "storage.h"

#define STORAGE_NAME_ID 1
#define STORAGE_NETWORK_ID 2
#define STORAGE_MQTT_ID 3
#define NETWORK_SETTINGS_FORMAT_VERSION 1
#define MQTT_SETTINGS_FORMAT_VERSION 1

#define STORAGE_PARTITION storage_partition
#define STORAGE_PARTITION_DEVICE PARTITION_DEVICE(STORAGE_PARTITION)
#define STORAGE_PARTITION_OFFSET PARTITION_OFFSET(STORAGE_PARTITION)
#define STORAGE_PARTITION_SIZE PARTITION_SIZE(STORAGE_PARTITION)

struct stored_network_settings {
    uint8_t format_version;
    uint8_t mode;
    uint8_t address[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
};

struct stored_mqtt_settings {
	uint16_t format_version;
	struct mqtt_settings settings;
};

static struct zms_fs config_storage;

int storage_init(void)
{
    struct flash_pages_info page_info;
    size_t partition_size = STORAGE_PARTITION_SIZE;
    int ret;

    config_storage.flash_device = STORAGE_PARTITION_DEVICE;
    if (!device_is_ready(config_storage.flash_device)) {
        printk("Erreur : périphérique flash ZMS non prêt\n");
        return -ENODEV;
    }

    config_storage.offset = STORAGE_PARTITION_OFFSET;
    ret = flash_get_page_info_by_offs(config_storage.flash_device,
                      config_storage.offset, &page_info);
    if (ret < 0) {
        printk("Erreur %d : lecture de la géométrie flash ZMS\n", ret);
        return ret;
    }

    if (page_info.size == 0 || partition_size % page_info.size != 0 ||
        partition_size / page_info.size < 2) {
        printk("Erreur : géométrie de partition ZMS invalide\n");
        return -EINVAL;
    }

    config_storage.sector_size = page_info.size;
    config_storage.sector_count = partition_size / page_info.size;
    ret = zms_mount(&config_storage);
    if (ret < 0) {
        printk("Erreur %d : montage de ZMS\n", ret);
        return ret;
    }

    return 0;
}

int storage_load_name(char *name, size_t name_size)
{
    char stored_name[DEVICE_NAME_BUFFER_SIZE] = { 0 };
    ssize_t read_length;

    if (name == NULL || name_size == 0) {
        return -EINVAL;
    }

    read_length = zms_read(&config_storage, STORAGE_NAME_ID, stored_name,
                   sizeof(stored_name));
    if (read_length == -ENOENT) {
        return -ENOENT;
    }
    if (read_length < 0) {
        printk("Erreur %d : lecture du nom dans ZMS\n", (int)read_length);
        return (int)read_length;
    }
    if (read_length == 0 || read_length > sizeof(stored_name) ||
        stored_name[read_length - 1] != '\0' ||
        read_length > name_size) {
        printk("Erreur : nom invalide dans ZMS\n");
        return -EINVAL;
    }

    memcpy(name, stored_name, read_length);
    return (int)read_length;
}

int storage_save_name(const char *name)
{
    size_t name_length = 0;
    ssize_t ret;

    if (name == NULL) {
        return -EINVAL;
    }

    while (name_length < DEVICE_NAME_BUFFER_SIZE && name[name_length] != '\0') {
        name_length++;
    }

    if (name_length == 0 || name_length > DEVICE_NAME_MAX_LENGTH) {
        return -EINVAL;
    }

    ret = zms_write(&config_storage, STORAGE_NAME_ID, name, name_length + 1);
    return ret < 0 ? (int)ret : 0;
}

int storage_load_network(struct network_settings *settings)
{
    struct stored_network_settings stored;
    ssize_t read_length;

    if (settings == NULL) {
        return -EINVAL;
    }

    read_length = zms_read(&config_storage, STORAGE_NETWORK_ID, &stored,
                   sizeof(stored));
    if (read_length < 0) {
        if (read_length != -ENOENT) {
            printk("Erreur %d : lecture de la configuration réseau dans ZMS\n",
                   (int)read_length);
        }
        return (int)read_length;
    }
    if (read_length != sizeof(stored) ||
        stored.format_version != NETWORK_SETTINGS_FORMAT_VERSION ||
        stored.mode > NETWORK_MODE_STATIC) {
        printk("Erreur : configuration réseau ZMS invalide ou incompatible\n");
        return -EINVAL;
    }

    settings->mode = stored.mode;
    memcpy(settings->address.s4_addr, stored.address, sizeof(stored.address));
    memcpy(settings->netmask.s4_addr, stored.netmask, sizeof(stored.netmask));
    memcpy(settings->gateway.s4_addr, stored.gateway, sizeof(stored.gateway));
    return 0;
}

int storage_save_network(const struct network_settings *settings)
{
    struct stored_network_settings stored;
    ssize_t ret;

    if (settings == NULL) {
        return -EINVAL;
    }

    stored.format_version = NETWORK_SETTINGS_FORMAT_VERSION;
    stored.mode = settings->mode;
    memcpy(stored.address, settings->address.s4_addr, sizeof(stored.address));
    memcpy(stored.netmask, settings->netmask.s4_addr, sizeof(stored.netmask));
    memcpy(stored.gateway, settings->gateway.s4_addr, sizeof(stored.gateway));

    ret = zms_write(&config_storage, STORAGE_NETWORK_ID, &stored, sizeof(stored));
    return ret < 0 ? (int)ret : 0;
}

int storage_load_mqtt(struct mqtt_settings *settings)
{
    struct stored_mqtt_settings stored;
    ssize_t read_length;

    if (settings == NULL) {
		return -EINVAL;
    }

    read_length = zms_read(&config_storage, STORAGE_MQTT_ID, &stored, sizeof(stored));
    if (read_length < 0) {
		if (read_length != -ENOENT) {
			printk("Erreur %d : lecture de la configuration MQTT dans ZMS\n",
			       (int)read_length);
		}
		return (int)read_length;
    }
    if (read_length != sizeof(stored) ||
        stored.format_version != MQTT_SETTINGS_FORMAT_VERSION ||
        mqtt_settings_validate(&stored.settings) < 0) {
		printk("Erreur : configuration MQTT ZMS invalide ou incompatible\n");
		return -EINVAL;
    }

    *settings = stored.settings;
    return 0;
}

int storage_save_mqtt(const struct mqtt_settings *settings)
{
    struct stored_mqtt_settings stored = { 0 };
    ssize_t ret;

    if (mqtt_settings_validate(settings) < 0) {
		return -EINVAL;
    }

    stored.format_version = MQTT_SETTINGS_FORMAT_VERSION;
    stored.settings = *settings;
    ret = zms_write(&config_storage, STORAGE_MQTT_ID, &stored, sizeof(stored));
    return ret < 0 ? (int)ret : 0;
}
