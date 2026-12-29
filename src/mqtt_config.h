#ifndef HEIMDALL_MQTT_CONFIG_H
#define HEIMDALL_MQTT_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MQTT_BROKER_HOST_MAX 128
#define MQTT_CLIENT_ID_MAX 64
#define MQTT_USERNAME_MAX 64
#define MQTT_PASSWORD_MAX 96
#define MQTT_TOPIC_MAX 128
#define MQTT_CA_CERT_MAX 3072
#define MQTT_COMMAND_PAYLOAD_MAX 128

struct mqtt_settings {
	char broker_host[MQTT_BROKER_HOST_MAX];
	char client_id[MQTT_CLIENT_ID_MAX];
	char username[MQTT_USERNAME_MAX];
	char password[MQTT_PASSWORD_MAX];
	char status_topic[MQTT_TOPIC_MAX];
	char command_topic[MQTT_TOPIC_MAX];
	char ca_certificate[MQTT_CA_CERT_MAX];
	uint32_t port;
	uint32_t qos;
	uint32_t keepalive_seconds;
	uint32_t publish_period_seconds;
	bool tls_enabled;
	bool clean_session;
	bool retain_status;
};

struct mqtt_input_status {
	bool input;
};

void mqtt_settings_defaults(struct mqtt_settings *settings);
int mqtt_settings_validate(const struct mqtt_settings *settings);
int mqtt_settings_parse(char *payload, size_t length,
			const struct mqtt_settings *current,
			struct mqtt_settings *settings);
int mqtt_command_parse(char *payload, size_t length, bool *output_active);

#endif
