#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "device_name.h"
#include "io.h"
#include "mqtt_client.h"
#include "network.h"
#include "storage.h"
#include "version.h"
#include "web.h"

int main(void)
{
    int ret;

    printk("Heimdall %s\n", HEIMDALL_BUILD_VERSION);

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

    ret = mqtt_service_init();
    if (ret < 0) {
        return ret;
    }

    ret = web_start();
    if (ret < 0) {
        return ret;
    }

    while (true) {
        struct io_state state_before;
        struct io_state state_after;

        io_get_state(&state_before);
        ret = io_poll_input();
        if (ret < 0) {
            return ret;
        }
        io_get_state(&state_after);
        if (state_before.input_active != state_after.input_active) {
            mqtt_client_input_changed();
        }

        k_msleep(50);
    }
}
