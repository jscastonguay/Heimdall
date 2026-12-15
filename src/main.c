#include <errno.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

static const struct gpio_dt_spec discrete_input =
	GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec discrete_output =
	GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

int main(void)
{
	int ret;
	int previous_state = -1;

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

	printk("Lecture de sw0 et commande de led0 démarrées\n");

	while (true) {
		int input_state = gpio_pin_get_dt(&discrete_input);

		if (input_state < 0) {
			printk("Erreur %d : lecture de l'entrée discrète\n",
			       input_state);
			return input_state;
		}

		ret = gpio_pin_set_dt(&discrete_output, input_state);
		if (ret < 0) {
			printk("Erreur %d : écriture de la sortie discrète\n", ret);
			return ret;
		}

		if (input_state != previous_state) {
			printk("Entrée discrète : %s; sortie discrète : %s\n",
			       input_state ? "active" : "inactive",
			       input_state ? "active" : "inactive");
			previous_state = input_state;
		}

		k_msleep(50);
	}
}
