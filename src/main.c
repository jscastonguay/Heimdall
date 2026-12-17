#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/data/json.h>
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

enum network_mode {
	NETWORK_MODE_DHCP,
	NETWORK_MODE_STATIC,
};

struct network_settings {
	enum network_mode mode;
	struct net_in_addr address;
	struct net_in_addr netmask;
	struct net_in_addr gateway;
};

struct network_request {
	char *mode;
	char *address;
	char *netmask;
	char *gateway;
};

static K_MUTEX_DEFINE(network_state_lock);
static struct net_if *network_iface;
static struct network_settings active_network;
static struct network_settings pending_network;
static char current_ipv4[NET_IPV4_ADDR_LEN];
static bool network_change_pending;
static int network_apply_error;

static void network_config_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(network_config_work, network_config_work_handler);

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

static const struct json_obj_descr network_request_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct network_request, mode, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct network_request, address, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct network_request, netmask, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct network_request, gateway, JSON_TOK_STRING),
};

static int network_status_handler(struct http_client_ctx *client,
				  enum http_transaction_status status,
				  const struct http_request_ctx *request_ctx,
				  struct http_response_ctx *response_ctx, void *user_data)
{
	static char response[192];
	struct network_settings settings;
	char ip[NET_IPV4_ADDR_LEN];
	char address[NET_IPV4_ADDR_LEN];
	char netmask[NET_IPV4_ADDR_LEN];
	char gateway[NET_IPV4_ADDR_LEN];
	bool pending;
	int error;
	int length;

	ARG_UNUSED(client);
	ARG_UNUSED(request_ctx);
	ARG_UNUSED(user_data);

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}

	k_mutex_lock(&network_state_lock, K_FOREVER);
	settings = active_network;
	snprintk(ip, sizeof(ip), "%s", current_ipv4);
	pending = network_change_pending;
	error = network_apply_error;
	k_mutex_unlock(&network_state_lock);

	net_addr_ntop(NET_AF_INET, &settings.address, address, sizeof(address));
	net_addr_ntop(NET_AF_INET, &settings.netmask, netmask, sizeof(netmask));
	net_addr_ntop(NET_AF_INET, &settings.gateway, gateway, sizeof(gateway));

	length = snprintf(response, sizeof(response),
			  "{\"mode\":\"%s\",\"ip\":\"%s\","
			  "\"address\":\"%s\",\"netmask\":\"%s\","
			  "\"gateway\":\"%s\",\"pending\":%s,\"error\":%d}",
			  settings.mode == NETWORK_MODE_STATIC ? "static" : "dhcp",
			  ip, address, netmask, gateway, pending ? "true" : "false", error);
	if (length < 0 || length >= sizeof(response)) {
		return -EIO;
	}

	response_ctx->status = HTTP_200_OK;
	response_ctx->body = (const uint8_t *)response;
	response_ctx->body_len = length;
	response_ctx->final_chunk = true;

	return 0;
}

static struct http_resource_detail_dynamic network_status_resource_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		.content_type = "application/json",
	},
	.cb = network_status_handler,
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

static int decode_network_request(char *payload, size_t length,
				  struct network_settings *settings)
{
	struct network_request request = { 0 };
	int64_t fields;
	int ret;

	fields = json_obj_parse(payload, length, network_request_descr,
				ARRAY_SIZE(network_request_descr), &request);
	if (fields < 0 || (fields & BIT(0)) == 0) {
		return -EINVAL;
	}

	k_mutex_lock(&network_state_lock, K_FOREVER);
	*settings = active_network;
	k_mutex_unlock(&network_state_lock);

	if (strcmp(request.mode, "dhcp") == 0) {
		settings->mode = NETWORK_MODE_DHCP;
		return 0;
	}

	if (strcmp(request.mode, "static") != 0 ||
	    (fields & (BIT(0) | BIT(1) | BIT(2) | BIT(3))) !=
		    (BIT(0) | BIT(1) | BIT(2) | BIT(3))) {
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

static int network_config_handler(struct http_client_ctx *client,
				  enum http_transaction_status status,
				  const struct http_request_ctx *request_ctx,
				  struct http_response_ctx *response_ctx, void *user_data)
{
	static char payload[192];
	static size_t payload_length;
	static bool invalid_payload;
	static const uint8_t accepted_response[] = "{\"pending\":true}";
	static const uint8_t invalid_response[] = "{\"error\":\"configuration IPv4 invalide\"}";
	static const uint8_t busy_response[] = "{\"error\":\"configuration déjà en cours\"}";
	static const uint8_t internal_error_response[] = "{\"error\":\"planification impossible\"}";
	struct network_settings requested;
	int ret;

	ARG_UNUSED(client);
	ARG_UNUSED(user_data);

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		payload_length = 0;
		invalid_payload = false;
		return 0;
	}

	if (request_ctx->data_len > sizeof(payload) - 1 - payload_length) {
		invalid_payload = true;
	} else if (request_ctx->data_len > 0 && !invalid_payload) {
		memcpy(payload + payload_length, request_ctx->data, request_ctx->data_len);
		payload_length += request_ctx->data_len;
	}

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}

	if (invalid_payload || payload_length == 0) {
		ret = -EINVAL;
	} else {
		payload[payload_length] = '\0';
		ret = decode_network_request(payload, payload_length, &requested);
	}
	payload_length = 0;
	invalid_payload = false;

	if (ret < 0) {
		response_ctx->status = HTTP_400_BAD_REQUEST;
		response_ctx->body = invalid_response;
		response_ctx->body_len = sizeof(invalid_response) - 1;
		response_ctx->final_chunk = true;
		return 0;
	}

	k_mutex_lock(&network_state_lock, K_FOREVER);
	if (network_change_pending) {
		k_mutex_unlock(&network_state_lock);
		response_ctx->status = HTTP_409_CONFLICT;
		response_ctx->body = busy_response;
		response_ctx->body_len = sizeof(busy_response) - 1;
		response_ctx->final_chunk = true;
		return 0;
	}

	pending_network = requested;
	network_change_pending = true;
	network_apply_error = 0;
	k_mutex_unlock(&network_state_lock);

	ret = k_work_reschedule(&network_config_work, K_MSEC(1500));
	if (ret < 0) {
		k_mutex_lock(&network_state_lock, K_FOREVER);
		network_change_pending = false;
		network_apply_error = ret;
		k_mutex_unlock(&network_state_lock);
		response_ctx->status = HTTP_500_INTERNAL_SERVER_ERROR;
		response_ctx->body = internal_error_response;
		response_ctx->body_len = sizeof(internal_error_response) - 1;
		response_ctx->final_chunk = true;
		return 0;
	}

	response_ctx->status = HTTP_202_ACCEPTED;
	response_ctx->body = accepted_response;
	response_ctx->body_len = sizeof(accepted_response) - 1;
	response_ctx->final_chunk = true;

	return 0;
}

static struct http_resource_detail_dynamic network_config_resource_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_POST),
		.content_type = "application/json",
	},
	.cb = network_config_handler,
};

static uint16_t http_port = 80;

HTTP_SERVICE_DEFINE(heimdall_http_service, NULL, &http_port, 1, 1, NULL, NULL, NULL);

HTTP_RESOURCE_DEFINE(index_html_resource, heimdall_http_service, "/",
		     &index_html_resource_detail);
HTTP_RESOURCE_DEFINE(state_resource, heimdall_http_service, "/api/state",
		     &state_resource_detail);
HTTP_RESOURCE_DEFINE(output_resource, heimdall_http_service, "/api/output",
		     &output_resource_detail);
HTTP_RESOURCE_DEFINE(network_status_resource, heimdall_http_service, "/api/network",
		     &network_status_resource_detail);
HTTP_RESOURCE_DEFINE(network_config_resource, heimdall_http_service, "/api/network/config",
		     &network_config_resource_detail);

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

static int initialize_network_settings(void)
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

	ret = http_server_stop();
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
		k_mutex_lock(&network_state_lock, K_FOREVER);
		active_network = requested;
		k_mutex_unlock(&network_state_lock);
	}

	start_ret = http_server_start();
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

static void start_dhcp_network(struct net_if *iface)
{
	network_iface = iface;
	net_dhcpv4_start(iface);
	printk("Configuration IPv4 par DHCP demandée\n");
}

int main(void)
{
	int ret;
	struct net_if *iface;

	ret = initialize_network_settings();
	if (ret < 0) {
		printk("Erreur %d : initialisation des paramètres IPv4\n", ret);
		return ret;
	}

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

	iface = net_if_get_default();
	if (iface == NULL) {
		printk("Erreur : aucune interface réseau par défaut\n");
		return -ENODEV;
	}
	network_iface = iface;

	net_mgmt_init_event_callback(&ipv4_callback, ipv4_address_handler,
				     NET_EVENT_IPV4_ADDR_ADD | NET_EVENT_IPV4_ADDR_DEL);
	net_mgmt_add_event_callback(&ipv4_callback);

	start_dhcp_network(iface);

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
