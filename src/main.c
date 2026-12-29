#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "device_name.h"
#include "io.h"
#include "network.h"
#include "storage.h"
#include "version.h"
#include "web.h"

int main(void)
{
    int ret;

    printk("Heimdall %s\n", HEIMDALL_VERSION);

    ret = storage_init();
    if (ret < 0) {
        return ret;
    }

    ret = io_init();
    if (ret < 0) {
        return ret;
    }

    ret = device_name_init();
    if (ret < 0) {
        return ret;
    }

    ret = network_init();
    if (ret < 0) {
        return ret;
    }

    ret = web_start();
    if (ret < 0) {
        return ret;
    }

    while (true) {
        ret = io_poll_input();
        if (ret < 0) {
            return ret;
        }

        k_msleep(50);
    }
}
