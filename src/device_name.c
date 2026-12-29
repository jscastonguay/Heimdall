#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "device_name.h"
#include "storage.h"

static K_MUTEX_DEFINE(device_name_lock);
static char current_device_name[DEVICE_NAME_BUFFER_SIZE] = "Heimdall";

int device_name_init(void)
{
    char stored_name[DEVICE_NAME_BUFFER_SIZE];
    int ret;

    k_mutex_lock(&device_name_lock, K_FOREVER);
    snprintk(current_device_name, sizeof(current_device_name), "Heimdall");
    k_mutex_unlock(&device_name_lock);

    ret = storage_load_name(stored_name, sizeof(stored_name));
    if (ret == -ENOENT) {
        printk("Aucun nom sauvegardé dans ZMS; utilisation de %s\n",
               current_device_name);
        return 0;
    }
    if (ret < 0) {
        return ret;
    }

    k_mutex_lock(&device_name_lock, K_FOREVER);
    snprintk(current_device_name, sizeof(current_device_name), "%s", stored_name);
    k_mutex_unlock(&device_name_lock);
    printk("Nom restauré depuis ZMS (%u octets)\n", (unsigned int)(ret - 1));
    return 0;
}

int device_name_copy(char *buffer, size_t buffer_size)
{
    int length;

    if (buffer == NULL || buffer_size == 0) {
        return -EINVAL;
    }

    k_mutex_lock(&device_name_lock, K_FOREVER);
    length = snprintk(buffer, buffer_size, "%s", current_device_name);
    k_mutex_unlock(&device_name_lock);

    return length < 0 || (size_t)length >= buffer_size ? -ENOSPC : 0;
}

int device_name_update(const char *name)
{
    size_t name_length = 0;
    int ret;

    if (name == NULL) {
        return -EINVAL;
    }

    while (name_length < DEVICE_NAME_BUFFER_SIZE && name[name_length] != '\0') {
        name_length++;
    }

    if (name_length == 0 || name_length > DEVICE_NAME_MAX_LENGTH) {
        return -EINVAL;
    }

    ret = storage_save_name(name);
    if (ret < 0) {
        return ret;
    }

    k_mutex_lock(&device_name_lock, K_FOREVER);
    snprintk(current_device_name, sizeof(current_device_name), "%s", name);
    k_mutex_unlock(&device_name_lock);
    printk("Nom sauvegardé dans ZMS (%u octets)\n", (unsigned int)name_length);
    return 0;
}
