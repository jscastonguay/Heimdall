#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/dhcpv4.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/sys/printk.h>

static const struct gpio_dt_spec discrete_input =
	GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct gpio_dt_spec discrete_output =
	GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static K_MUTEX_DEFINE(io_state_lock);
static bool input_active;
static bool output_active;

static const uint8_t index_html[] = {
#include "index.html.inc"
};

static struct http_resource_detail_static index_html_resource_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_STATIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		.content_type = "text/html",
	},
	.static_data = index_html,
	.static_data_len = sizeof(index_html),
};

static int state_handler(struct http_client_ctx *client,
			 enum http_transaction_status status,
			 const struct http_request_ctx *request_ctx,
			 struct http_response_ctx *response_ctx, void *user_data)
{
	static char response[48];
	int length;

	ARG_UNUSED(client);
	ARG_UNUSED(request_ctx);
	ARG_UNUSED(user_data);

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}

	k_mutex_lock(&io_state_lock, K_FOREVER);
	length = snprintf(response, sizeof(response),
			  "{\"input\":%s,\"output\":%s}",
			  input_active ? "true" : "false",
			  output_active ? "true" : "false");
	k_mutex_unlock(&io_state_lock);
	if (length < 0 || length >= sizeof(response)) {
		return -EIO;
	}

	response_ctx->status = HTTP_200_OK;
	response_ctx->body = (const uint8_t *)response;
	response_ctx->body_len = length;
	response_ctx->final_chunk = true;

	return 0;
}

static struct http_resource_detail_dynamic state_resource_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		.content_type = "application/json",
	},
	.cb = state_handler,
};

static int output_handler(struct http_client_ctx *client,
			  enum http_transaction_status status,
			  const struct http_request_ctx *request_ctx,
			  struct http_response_ctx *response_ctx, void *user_data)
{
	static uint8_t request_value;
	static size_t request_length;
	static bool invalid_request;
	int ret;

	ARG_UNUSED(client);
	ARG_UNUSED(user_data);

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		request_length = 0;
		invalid_request = false;
		return 0;
	}

	if (request_ctx->data_len > sizeof(request_value) - request_length) {
		invalid_request = true;
	} else if (request_ctx->data_len > 0) {
		request_value = request_ctx->data[0];
		request_length += request_ctx->data_len;
	}

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}

	if (invalid_request || request_length != 1 ||
	    (request_value != '0' && request_value != '1')) {
		response_ctx->status = HTTP_400_BAD_REQUEST;
		response_ctx->final_chunk = true;
		request_length = 0;
		invalid_request = false;
		return 0;
	}

	bool requested_state = request_value == '1';

	k_mutex_lock(&io_state_lock, K_FOREVER);
	ret = gpio_pin_set_dt(&discrete_output, requested_state);
	if (ret == 0) {
		output_active = requested_state;
	}
	k_mutex_unlock(&io_state_lock);

	request_length = 0;
	invalid_request = false;
	if (ret < 0) {
		printk("Erreur %d : écriture de la sortie discrète\n", ret);
		return ret;
	}

	response_ctx->status = HTTP_200_OK;
	response_ctx->final_chunk = true;

	return 0;
}

static struct http_resource_detail_dynamic output_resource_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_POST),
		.content_type = "text/plain",
	},
	.cb = output_handler,
};

static uint16_t http_port = 80;

HTTP_SERVICE_DEFINE(heimdall_http_service, NULL, &http_port, 1, 1, NULL, NULL, NULL);

HTTP_RESOURCE_DEFINE(index_html_resource, heimdall_http_service, "/",
		     &index_html_resource_detail);
HTTP_RESOURCE_DEFINE(state_resource, heimdall_http_service, "/api/state",
		     &state_resource_detail);
HTTP_RESOURCE_DEFINE(output_resource, heimdall_http_service, "/api/output",
		     &output_resource_detail);

static struct net_mgmt_event_callback ipv4_callback;

static void ipv4_address_handler(struct net_mgmt_event_callback *callback,
				 uint64_t event, struct net_if *iface)
{
	ARG_UNUSED(callback);

	if (event != NET_EVENT_IPV4_ADDR_ADD) {
		return;
	}

	for (int i = 0; i < NET_IF_MAX_IPV4_ADDR; i++) {
		if (iface->config.ip.ipv4->unicast[i].ipv4.addr_type != NET_ADDR_DHCP) {
			continue;
		}

		char address[NET_IPV4_ADDR_LEN];

		net_addr_ntop(NET_AF_INET,
			      &iface->config.ip.ipv4->unicast[i].ipv4.address.in_addr,
			      address, sizeof(address));
		printk("Interface Ethernet prête. Ouvrir http://%s/\n", address);
	}
}

int main(void)
{
	int ret;
	struct net_if *iface;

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

	net_mgmt_init_event_callback(&ipv4_callback, ipv4_address_handler,
				     NET_EVENT_IPV4_ADDR_ADD);
	net_mgmt_add_event_callback(&ipv4_callback);

	iface = net_if_get_default();
	if (iface == NULL) {
		printk("Erreur : aucune interface réseau par défaut\n");
		return -ENODEV;
	}

	net_dhcpv4_start(iface);

	ret = http_server_start();
	if (ret < 0) {
		printk("Erreur %d : démarrage du serveur HTTP\n", ret);
		return ret;
	}

	printk("Serveur HTTP en écoute sur le port %u\n", http_port);

	while (true) {
		int state = gpio_pin_get_dt(&discrete_input);

		if (state < 0) {
			printk("Erreur %d : lecture de l'entrée discrète\n", state);
			return state;
		}

		k_mutex_lock(&io_state_lock, K_FOREVER);
		input_active = state != 0;
		k_mutex_unlock(&io_state_lock);

		k_msleep(50);
	}
}
