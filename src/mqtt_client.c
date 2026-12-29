#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/posix/netdb.h>
#include <zephyr/posix/poll.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/printk.h>

#include "io.h"
#include "mqtt_client.h"
#include "storage.h"

#define MQTT_RX_BUFFER_SIZE 512
#define MQTT_TX_BUFFER_SIZE 512
#define MQTT_PUBLISH_BUFFER_SIZE (MQTT_COMMAND_PAYLOAD_MAX + 1)
#define MQTT_RETRY_SECONDS 5
#define MQTT_POLL_MAX_MS 250
#define MQTT_CA_SEC_TAG 42
#define MQTT_EVENT_INPUT_CHANGED BIT(0)
#define MQTT_EVENT_SETTINGS_CHANGED BIT(1)
#define MQTT_THREAD_STACK_SIZE 4096
#define MQTT_THREAD_PRIORITY 7

static K_MUTEX_DEFINE(mqtt_state_lock);
static K_EVENT_DEFINE(mqtt_events);
static struct mqtt_settings requested_settings;
static struct mqtt_settings connection_settings;
static struct mqtt_client mqtt;
static struct sockaddr_storage broker_address;
static struct mqtt_utf8 mqtt_username;
static struct mqtt_utf8 mqtt_password;
static uint8_t mqtt_rx_buffer[MQTT_RX_BUFFER_SIZE];
static uint8_t mqtt_tx_buffer[MQTT_TX_BUFFER_SIZE];
static uint8_t mqtt_publish_buffer[MQTT_PUBLISH_BUFFER_SIZE];
static struct pollfd mqtt_pollfd;
static bool mqtt_connected;
static int mqtt_last_error;
static uint16_t mqtt_message_id = 1;
static K_THREAD_STACK_DEFINE(mqtt_thread_stack, MQTT_THREAD_STACK_SIZE);
static struct k_thread mqtt_thread;

static int configure_tls(void)
{
	int ret;

	ret = tls_credential_delete(MQTT_CA_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE);
	if (ret < 0 && ret != -ENOENT) {
		return ret;
	}

	if (!connection_settings.tls_enabled) {
		return 0;
	}

	return tls_credential_add(MQTT_CA_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE,
				  connection_settings.ca_certificate,
				  strlen(connection_settings.ca_certificate) + 1);
}

static int resolve_broker(void)
{
	struct addrinfo hints = {
		.ai_family = AF_INET,
		.ai_socktype = SOCK_STREAM,
	};
	struct addrinfo *result;
	char service[6];
	int ret;

	snprintk(service, sizeof(service), "%u", connection_settings.port);
	ret = getaddrinfo(connection_settings.broker_host, service, &hints, &result);
	if (ret != 0) {
		printk("Erreur %d : résolution du broker MQTT %s\n", ret,
		       connection_settings.broker_host);
		return -EHOSTUNREACH;
	}
	if (result == NULL || result->ai_addrlen > sizeof(broker_address)) {
		if (result != NULL) {
			freeaddrinfo(result);
		}
		return -EAFNOSUPPORT;
	}

	memcpy(&broker_address, result->ai_addr, result->ai_addrlen);
	freeaddrinfo(result);
	return 0;
}

static int mqtt_subscribe_command_topic(struct mqtt_client *client)
{
	struct mqtt_topic topic = {
		.topic = {
			.utf8 = (uint8_t *)connection_settings.command_topic,
			.size = strlen(connection_settings.command_topic),
		},
		.qos = connection_settings.qos,
	};
	const struct mqtt_subscription_list subscriptions = {
		.list = &topic,
		.list_count = 1,
		.message_id = mqtt_message_id++,
	};

	return mqtt_subscribe(client, &subscriptions);
}

static void handle_mqtt_publish(struct mqtt_client *client, const struct mqtt_evt *event)
{
	const struct mqtt_publish_param *publish = &event->param.publish;
	const struct mqtt_topic *topic = &publish->message.topic;
	bool output_active;
	int ret;

	if (topic->qos == MQTT_QOS_1_AT_LEAST_ONCE) {
		const struct mqtt_puback_param ack = {
			.message_id = publish->message_id,
		};

		ret = mqtt_publish_qos1_ack(client, &ack);
		if (ret < 0) {
			printk("Erreur %d : acquittement de commande MQTT\n", ret);
		}
	} else if (topic->qos == MQTT_QOS_2_EXACTLY_ONCE) {
		const struct mqtt_pubrec_param ack = {
			.message_id = publish->message_id,
		};

		ret = mqtt_publish_qos2_receive(client, &ack);
		if (ret < 0) {
			printk("Erreur %d : réception QoS 2 MQTT\n", ret);
		}
	}

	if (topic->topic.size != strlen(connection_settings.command_topic) ||
	    memcmp(topic->topic.utf8, connection_settings.command_topic,
		   topic->topic.size) != 0) {
		uint8_t discard[64];
		size_t remaining = publish->message.payload.len;

		while (remaining > 0) {
			size_t chunk = MIN(remaining, sizeof(discard));

			ret = mqtt_read_publish_payload(client, discard, chunk);
			if (ret <= 0) {
				printk("Erreur %d : lecture d'un message MQTT non pertinent\n", ret);
				return;
			}
			remaining -= ret;
		}
		return;
	}

	if (publish->message.payload.len >= sizeof(mqtt_publish_buffer)) {
		uint8_t discard[64];
		size_t remaining = publish->message.payload.len;

		while (remaining > 0) {
			size_t chunk = MIN(remaining, sizeof(discard));

			ret = mqtt_read_publish_payload(client, discard, chunk);
			if (ret <= 0) {
				printk("Erreur %d : lecture d'une commande MQTT trop longue\n", ret);
				return;
			}
			remaining -= ret;
		}
		printk("Commande MQTT rejetée : charge utile trop longue\n");
		return;
	}

	ret = mqtt_read_publish_payload(client, mqtt_publish_buffer,
					publish->message.payload.len);
	if (ret < 0 || ret != publish->message.payload.len) {
		printk("Erreur %d : lecture de la commande MQTT\n", ret);
		return;
	}
	mqtt_publish_buffer[ret] = '\0';

	ret = mqtt_command_parse((char *)mqtt_publish_buffer, ret, &output_active);
	if (ret < 0) {
		printk("Commande MQTT rejetée : JSON invalide\n");
		return;
	}

	ret = io_set_output(output_active);
	if (ret < 0) {
		printk("Erreur %d : application de la commande MQTT\n", ret);
	}
}

static void mqtt_event_handler(struct mqtt_client *client, const struct mqtt_evt *event)
{
	int ret;

	switch (event->type) {
	case MQTT_EVT_CONNACK:
		if (event->result != 0) {
			k_mutex_lock(&mqtt_state_lock, K_FOREVER);
			mqtt_last_error = event->result;
			k_mutex_unlock(&mqtt_state_lock);
			return;
		}

		ret = mqtt_subscribe_command_topic(client);
		if (ret < 0) {
			printk("Erreur %d : abonnement au topic de commande MQTT\n", ret);
			k_mutex_lock(&mqtt_state_lock, K_FOREVER);
			mqtt_last_error = ret;
			k_mutex_unlock(&mqtt_state_lock);
			return;
		}

		k_mutex_lock(&mqtt_state_lock, K_FOREVER);
		mqtt_connected = true;
		mqtt_last_error = 0;
		k_mutex_unlock(&mqtt_state_lock);
		k_event_post(&mqtt_events, MQTT_EVENT_INPUT_CHANGED);
		printk("Client MQTT connecté au broker %s:%u\n",
		       connection_settings.broker_host, connection_settings.port);
		break;

	case MQTT_EVT_DISCONNECT:
		k_mutex_lock(&mqtt_state_lock, K_FOREVER);
		mqtt_connected = false;
		if (event->result < 0) {
			mqtt_last_error = event->result;
		}
		k_mutex_unlock(&mqtt_state_lock);
		break;

	case MQTT_EVT_PUBLISH:
		handle_mqtt_publish(client, event);
		break;

	case MQTT_EVT_PUBREC: {
		const struct mqtt_pubrel_param release = {
			.message_id = event->param.pubrec.message_id,
		};

		ret = mqtt_publish_qos2_release(client, &release);
		if (ret < 0) {
			printk("Erreur %d : envoi PUBREL MQTT\n", ret);
		}
		break;
	}

	case MQTT_EVT_PUBREL: {
		const struct mqtt_pubcomp_param complete = {
			.message_id = event->param.pubrel.message_id,
		};

		ret = mqtt_publish_qos2_complete(client, &complete);
		if (ret < 0) {
			printk("Erreur %d : envoi PUBCOMP MQTT\n", ret);
		}
		break;
	}

	default:
		break;
	}
}

static void initialize_mqtt_client(void)
{
	mqtt_client_init(&mqtt);
	mqtt.broker = &broker_address;
	mqtt.evt_cb = mqtt_event_handler;
	mqtt.client_id.utf8 = (uint8_t *)connection_settings.client_id;
	mqtt.client_id.size = strlen(connection_settings.client_id);
	mqtt.keepalive = connection_settings.keepalive_seconds;
	mqtt.clean_session = connection_settings.clean_session;
	mqtt.protocol_version = MQTT_VERSION_3_1_1;
	mqtt.rx_buf = mqtt_rx_buffer;
	mqtt.rx_buf_size = sizeof(mqtt_rx_buffer);
	mqtt.tx_buf = mqtt_tx_buffer;
	mqtt.tx_buf_size = sizeof(mqtt_tx_buffer);

	if (connection_settings.username[0] != '\0') {
		mqtt_username.utf8 = (uint8_t *)connection_settings.username;
		mqtt_username.size = strlen(connection_settings.username);
		mqtt.user_name = &mqtt_username;
	}
	if (connection_settings.password[0] != '\0') {
		mqtt_password.utf8 = (uint8_t *)connection_settings.password;
		mqtt_password.size = strlen(connection_settings.password);
		mqtt.password = &mqtt_password;
	}

	if (connection_settings.tls_enabled) {
		static const sec_tag_t security_tags[] = { MQTT_CA_SEC_TAG };

		mqtt.transport.type = MQTT_TRANSPORT_SECURE;
		mqtt.transport.tls.config.peer_verify = TLS_PEER_VERIFY_REQUIRED;
		mqtt.transport.tls.config.cipher_list = NULL;
		mqtt.transport.tls.config.sec_tag_list = security_tags;
		mqtt.transport.tls.config.sec_tag_count = ARRAY_SIZE(security_tags);
		mqtt.transport.tls.config.hostname = connection_settings.broker_host;
	} else {
		mqtt.transport.type = MQTT_TRANSPORT_NON_SECURE;
	}
}

static int connect_mqtt(void)
{
	int ret;

	ret = mqtt_settings_validate(&connection_settings);
	if (ret < 0) {
		return ret;
	}

	if (connection_settings.broker_host[0] == '\0') {
		return -EDESTADDRREQ;
	}

	ret = configure_tls();
	if (ret < 0) {
		return ret;
	}
	ret = resolve_broker();
	if (ret < 0) {
		return ret;
	}

	initialize_mqtt_client();
	ret = mqtt_connect(&mqtt);
	if (ret < 0) {
		return ret;
	}

	if (mqtt.transport.type == MQTT_TRANSPORT_SECURE) {
		mqtt_pollfd.fd = mqtt.transport.tls.sock;
	} else {
		mqtt_pollfd.fd = mqtt.transport.tcp.sock;
	}
	mqtt_pollfd.events = POLLIN;

	ret = poll(&mqtt_pollfd, 1, 10000);
	if (ret > 0 && (mqtt_pollfd.revents & POLLIN) != 0) {
		ret = mqtt_input(&mqtt);
	} else if (ret == 0) {
		ret = -ETIMEDOUT;
	} else if (ret > 0) {
		ret = -ENOTCONN;
	}

	k_mutex_lock(&mqtt_state_lock, K_FOREVER);
	bool connected = mqtt_connected;
	k_mutex_unlock(&mqtt_state_lock);

	if (!connected) {
		(void)mqtt_abort(&mqtt);
		if (ret >= 0) {
			ret = -ECONNREFUSED;
		}
	}

	return ret;
}

static int publish_input_status(void)
{
	struct mqtt_publish_param publish = { 0 };
	struct io_state state;
	int length;

	io_get_state(&state);
	length = snprintk((char *)mqtt_publish_buffer, sizeof(mqtt_publish_buffer),
			  "{\"input\":%s}", state.input_active ? "true" : "false");
	if (length < 0 || length >= sizeof(mqtt_publish_buffer)) {
		return -EIO;
	}

	publish.message.topic.topic.utf8 = (uint8_t *)connection_settings.status_topic;
	publish.message.topic.topic.size = strlen(connection_settings.status_topic);
	publish.message.topic.qos = connection_settings.qos;
	publish.message.payload.data = mqtt_publish_buffer;
	publish.message.payload.len = length;
	publish.message_id = mqtt_message_id++;
	publish.retain_flag = connection_settings.retain_status;
	publish.dup_flag = 0;
	return mqtt_publish(&mqtt, &publish);
}

static void mqtt_thread_entry(void *arg1, void *arg2, void *arg3)
{
	bool publish_pending = false;
	int64_t next_publish_at = 0;

	ARG_UNUSED(arg1);
	ARG_UNUSED(arg2);
	ARG_UNUSED(arg3);

	while (true) {
		uint32_t events;
		int ret;

		k_mutex_lock(&mqtt_state_lock, K_FOREVER);
		connection_settings = requested_settings;
		k_mutex_unlock(&mqtt_state_lock);

		if (connection_settings.broker_host[0] == '\0') {
			k_mutex_lock(&mqtt_state_lock, K_FOREVER);
			mqtt_connected = false;
			mqtt_last_error = 0;
			k_mutex_unlock(&mqtt_state_lock);
			(void)k_event_wait(&mqtt_events,
					   MQTT_EVENT_INPUT_CHANGED |
					   MQTT_EVENT_SETTINGS_CHANGED,
					   true, K_FOREVER);
			continue;
		}

		ret = connect_mqtt();
		if (ret < 0) {
			k_mutex_lock(&mqtt_state_lock, K_FOREVER);
			mqtt_connected = false;
			mqtt_last_error = ret;
			k_mutex_unlock(&mqtt_state_lock);
			printk("Erreur %d : connexion au broker MQTT\n", ret);
			(void)tls_credential_delete(MQTT_CA_SEC_TAG,
						    TLS_CREDENTIAL_CA_CERTIFICATE);
			(void)k_event_wait(&mqtt_events,
					   MQTT_EVENT_INPUT_CHANGED |
					   MQTT_EVENT_SETTINGS_CHANGED,
					   true, K_SECONDS(MQTT_RETRY_SECONDS));
			continue;
		}

		publish_pending = true;
		if (connection_settings.publish_period_seconds != 0) {
			next_publish_at = k_uptime_get() +
				(int64_t)connection_settings.publish_period_seconds *
				MSEC_PER_SEC;
		} else {
			next_publish_at = 0;
		}

		while (true) {
			int64_t now = k_uptime_get();
			int timeout = MQTT_POLL_MAX_MS;

			if (connection_settings.publish_period_seconds != 0) {
				int64_t until_publish = next_publish_at - now;

				if (until_publish < timeout) {
					timeout = MAX(0, (int)until_publish);
				}
			}

			ret = poll(&mqtt_pollfd, 1, timeout);
			if (ret < 0) {
				ret = -errno;
				break;
			}
			if (ret > 0) {
				if ((mqtt_pollfd.revents & POLLIN) != 0) {
					ret = mqtt_input(&mqtt);
					if (ret < 0) {
						break;
					}
				}
				if ((mqtt_pollfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
					ret = -ENOTCONN;
					break;
				}
			}

			ret = mqtt_live(&mqtt);
			if (ret < 0 && ret != -EAGAIN) {
				break;
			}

			events = k_event_wait(&mqtt_events,
					      MQTT_EVENT_INPUT_CHANGED |
					      MQTT_EVENT_SETTINGS_CHANGED,
					      true, K_NO_WAIT);
			if ((events & MQTT_EVENT_SETTINGS_CHANGED) != 0) {
				ret = -ECANCELED;
				break;
			}
			if ((events & MQTT_EVENT_INPUT_CHANGED) != 0) {
				publish_pending = true;
			}

			now = k_uptime_get();
			if (connection_settings.publish_period_seconds != 0 &&
			    now >= next_publish_at) {
				publish_pending = true;
			}
			if (publish_pending) {
				ret = publish_input_status();
				if (ret < 0) {
					break;
				}
				publish_pending = false;
				if (connection_settings.publish_period_seconds != 0) {
					next_publish_at = now +
						(int64_t)connection_settings.publish_period_seconds *
						MSEC_PER_SEC;
				}
			}
		}

		(void)mqtt_abort(&mqtt);
		(void)tls_credential_delete(MQTT_CA_SEC_TAG,
					    TLS_CREDENTIAL_CA_CERTIFICATE);
		k_mutex_lock(&mqtt_state_lock, K_FOREVER);
		mqtt_connected = false;
		if (ret != -ECANCELED) {
			mqtt_last_error = ret;
		}
		k_mutex_unlock(&mqtt_state_lock);
		if (ret != -ECANCELED) {
			printk("Erreur %d : connexion MQTT interrompue\n", ret);
			(void)k_event_wait(&mqtt_events,
					   MQTT_EVENT_INPUT_CHANGED |
					   MQTT_EVENT_SETTINGS_CHANGED,
					   true, K_SECONDS(MQTT_RETRY_SECONDS));
		}
	}
}

int mqtt_service_init(void)
{
	int ret;

	mqtt_settings_defaults(&requested_settings);
	ret = storage_load_mqtt(&requested_settings);
	if (ret != 0 && ret != -ENOENT) {
		return ret;
	}

	k_thread_create(&mqtt_thread, mqtt_thread_stack,
			K_THREAD_STACK_SIZEOF(mqtt_thread_stack),
			mqtt_thread_entry, NULL, NULL, NULL,
			K_PRIO_PREEMPT(MQTT_THREAD_PRIORITY), 0, K_NO_WAIT);
	k_thread_name_set(&mqtt_thread, "mqtt_client");
	return 0;
}

int mqtt_client_update_settings(const struct mqtt_settings *settings)
{
	int ret = mqtt_settings_validate(settings);

	if (ret < 0) {
		return ret;
	}

	k_mutex_lock(&mqtt_state_lock, K_FOREVER);
	requested_settings = *settings;
	mqtt_last_error = 0;
	k_mutex_unlock(&mqtt_state_lock);
	k_event_post(&mqtt_events, MQTT_EVENT_SETTINGS_CHANGED);
	return 0;
}

void mqtt_client_input_changed(void)
{
	k_event_post(&mqtt_events, MQTT_EVENT_INPUT_CHANGED);
}

void mqtt_client_get_status(struct mqtt_settings *settings, bool *connected,
			    int *last_error)
{
	k_mutex_lock(&mqtt_state_lock, K_FOREVER);
	*settings = requested_settings;
	*connected = mqtt_connected;
	*last_error = mqtt_last_error;
	k_mutex_unlock(&mqtt_state_lock);
}
