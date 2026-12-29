#include <errno.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "io.h"

static const struct gpio_dt_spec discrete_input =
    GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec discrete_output =
    GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static K_MUTEX_DEFINE(io_state_lock);
static struct io_state current_io_state;

int io_init(void)
{
    int ret;

    if (!gpio_is_ready_dt(&discrete_input)) {
        printk("Erreur : le GPIO d'entrée %s n'est pas prêt\n",
               discrete_input.port->name);
        return -ENODEV;
    }

    ret = gpio_pin_configure_dt(&discrete_input, GPIO_INPUT);
    if (ret < 0) {
        printk("Erreur %d : configuration de l'entrée %s, broche %d\n",
               ret, discrete_input.port->name, discrete_input.pin);
        return ret;
    }

    if (!gpio_is_ready_dt(&discrete_output)) {
        printk("Erreur : le GPIO de sortie %s n'est pas prêt\n",
               discrete_output.port->name);
        return -ENODEV;
    }

    ret = gpio_pin_configure_dt(&discrete_output, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("Erreur %d : configuration de la sortie %s, broche %d\n",
               ret, discrete_output.port->name, discrete_output.pin);
        return ret;
    }

    return 0;
}

int io_poll_input(void)
{
    int state = gpio_pin_get_dt(&discrete_input);

    if (state < 0) {
        printk("Erreur %d : lecture de l'entrée discrète\n", state);
        return state;
    }

    k_mutex_lock(&io_state_lock, K_FOREVER);
    current_io_state.input_active = state != 0;
    k_mutex_unlock(&io_state_lock);
    return 0;
}

void io_get_state(struct io_state *state)
{
    k_mutex_lock(&io_state_lock, K_FOREVER);
    *state = current_io_state;
    k_mutex_unlock(&io_state_lock);
}

int io_set_output(bool active)
{
    int ret;

    k_mutex_lock(&io_state_lock, K_FOREVER);
    ret = gpio_pin_set_dt(&discrete_output, active);
    if (ret == 0) {
        current_io_state.output_active = active;
    }
    k_mutex_unlock(&io_state_lock);

    if (ret < 0) {
        printk("Erreur %d : écriture de la sortie discrète\n", ret);
    }

    return ret;
}
