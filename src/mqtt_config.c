#include <errno.h>
#include <string.h>

#include <zephyr/data/json.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "mqtt_config.h"

struct mqtt_settings_request {
	char broker_host[MQTT_BROKER_HOST_MAX];
	char client_id[MQTT_CLIENT_ID_MAX];
	char username[MQTT_USERNAME_MAX];
	char password[MQTT_PASSWORD_MAX];
	char status_topic[MQTT_TOPIC_MAX];
	char command_topic[MQTT_TOPIC_MAX];
	char ca_certificate[MQTT_CA_CERT_MAX];
	int32_t port;
	int32_t qos;
	int32_t keepalive_seconds;
	int32_t publish_period_seconds;
	int32_t tls_enabled;
	int32_t clean_session;
	int32_t retain_status;
	int32_t clear_password;
	int32_t clear_ca_certificate;
};

struct mqtt_command_request {
	bool output;
};

static const struct json_obj_descr mqtt_settings_request_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, broker_host, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, client_id, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, username, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, password, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, status_topic, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, command_topic, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, ca_certificate, JSON_TOK_STRING_BUF),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, port, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, qos, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, keepalive_seconds, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, publish_period_seconds, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, tls_enabled, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, clean_session, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, retain_status, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, clear_password, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct mqtt_settings_request, clear_ca_certificate, JSON_TOK_NUMBER),
};

static const struct json_obj_descr mqtt_command_true_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct mqtt_command_request, output, JSON_TOK_TRUE),
};

static bool has_terminator(const char *string, size_t capacity)
{
	return memchr(string, '\0', capacity) != NULL;
}

static bool has_ascii_whitespace(const char *string)
{
	for (; *string != '\0'; string++) {
		if (*string <= 0x20 || *string == 0x7f) {
			return true;
		}
	}

	return false;
}

void mqtt_settings_defaults(struct mqtt_settings *settings)
{
	memset(settings, 0, sizeof(*settings));
	settings->port = 1883;
	settings->qos = 0;
	settings->keepalive_seconds = 30;
	settings->publish_period_seconds = 10;
	settings->tls_enabled = false;
	settings->clean_session = true;
	snprintk(settings->client_id, sizeof(settings->client_id), "heimdall");
	snprintk(settings->status_topic, sizeof(settings->status_topic),
		 "heimdall/status");
	snprintk(settings->command_topic, sizeof(settings->command_topic),
		 "heimdall/command");
}

int mqtt_settings_validate(const struct mqtt_settings *settings)
{
	size_t certificate_length;

	if (settings == NULL ||
	    !has_terminator(settings->broker_host, sizeof(settings->broker_host)) ||
	    !has_terminator(settings->client_id, sizeof(settings->client_id)) ||
	    !has_terminator(settings->username, sizeof(settings->username)) ||
	    !has_terminator(settings->password, sizeof(settings->password)) ||
	    !has_terminator(settings->status_topic, sizeof(settings->status_topic)) ||
	    !has_terminator(settings->command_topic, sizeof(settings->command_topic)) ||
	    !has_terminator(settings->ca_certificate, sizeof(settings->ca_certificate))) {
		return -EINVAL;
	}

	if (settings->broker_host[0] != '\0' &&
	    has_ascii_whitespace(settings->broker_host)) {
		return -EINVAL;
	}
	if (settings->client_id[0] == '\0' || settings->status_topic[0] == '\0' ||
	    settings->command_topic[0] == '\0' ||
	    has_ascii_whitespace(settings->status_topic) ||
	    has_ascii_whitespace(settings->command_topic) ||
	    strchr(settings->status_topic, '+') != NULL ||
	    strchr(settings->status_topic, '#') != NULL ||
	    strchr(settings->command_topic, '+') != NULL ||
	    strchr(settings->command_topic, '#') != NULL) {
		return -EINVAL;
	}

	if (settings->port == 0 || settings->port > UINT16_MAX ||
	    settings->qos > 2 || settings->keepalive_seconds < 10 ||
	    settings->keepalive_seconds > UINT16_MAX ||
	    settings->publish_period_seconds > 86400) {
		return -EINVAL;
	}

	if (settings->username[0] == '\0' && settings->password[0] != '\0') {
		return -EINVAL;
	}

	certificate_length = strlen(settings->ca_certificate);
	if (settings->broker_host[0] != '\0' && settings->tls_enabled &&
	    (certificate_length == 0 ||
	     strstr(settings->ca_certificate, "-----BEGIN CERTIFICATE-----") == NULL ||
	     strstr(settings->ca_certificate, "-----END CERTIFICATE-----") == NULL)) {
		return -EINVAL;
	}

	return 0;
}

int mqtt_settings_parse(char *payload, size_t length,
			const struct mqtt_settings *current,
			struct mqtt_settings *settings)
{
	struct mqtt_settings_request request = { 0 };
	int64_t fields;

	if (payload == NULL || current == NULL || settings == NULL || length == 0) {
		return -EINVAL;
	}

	fields = json_obj_parse(payload, length, mqtt_settings_request_descr,
				ARRAY_SIZE(mqtt_settings_request_descr), &request);
	if (fields < 0 ||
	    (fields & (BIT(0) | BIT(1) | BIT(2) | BIT(4) | BIT(5) |
		       BIT(7) | BIT(8) | BIT(9) | BIT(10) | BIT(11) |
		       BIT(12) | BIT(13) | BIT(14) | BIT(15))) !=
		    (BIT(0) | BIT(1) | BIT(2) | BIT(4) | BIT(5) |
		     BIT(7) | BIT(8) | BIT(9) | BIT(10) | BIT(11) |
		     BIT(12) | BIT(13) | BIT(14) | BIT(15)) ||
	    request.tls_enabled < 0 || request.tls_enabled > 1 ||
	    request.clean_session < 0 || request.clean_session > 1 ||
	    request.retain_status < 0 || request.retain_status > 1 ||
	    request.clear_password < 0 || request.clear_password > 1 ||
	    request.clear_ca_certificate < 0 || request.clear_ca_certificate > 1) {
		return -EINVAL;
	}

	*settings = *current;
	snprintk(settings->broker_host, sizeof(settings->broker_host), "%s",
		 request.broker_host);
	snprintk(settings->client_id, sizeof(settings->client_id), "%s", request.client_id);
	snprintk(settings->username, sizeof(settings->username), "%s", request.username);
	snprintk(settings->status_topic, sizeof(settings->status_topic), "%s",
		 request.status_topic);
	snprintk(settings->command_topic, sizeof(settings->command_topic), "%s",
		 request.command_topic);

	if ((fields & BIT(3)) != 0 && request.password[0] != '\0') {
		snprintk(settings->password, sizeof(settings->password), "%s",
			 request.password);
	} else if (request.clear_password != 0 ||
		   ((fields & BIT(3)) != 0 && request.username[0] == '\0')) {
		settings->password[0] = '\0';
	}

	if ((fields & BIT(6)) != 0 && request.ca_certificate[0] != '\0') {
		snprintk(settings->ca_certificate, sizeof(settings->ca_certificate), "%s",
			 request.ca_certificate);
	} else if (request.clear_ca_certificate != 0) {
		settings->ca_certificate[0] = '\0';
	}

	settings->port = request.port;
	settings->qos = request.qos;
	settings->keepalive_seconds = request.keepalive_seconds;
	settings->publish_period_seconds = request.publish_period_seconds;
	settings->tls_enabled = request.tls_enabled != 0;
	settings->clean_session = request.clean_session != 0;
	settings->retain_status = request.retain_status != 0;

	return mqtt_settings_validate(settings);
}

int mqtt_command_parse(char *payload, size_t length, bool *output_active)
{
	struct mqtt_command_request request = { 0 };
	int64_t fields;

	if (payload == NULL || output_active == NULL || length == 0) {
		return -EINVAL;
	}

	fields = json_obj_parse(payload, length, mqtt_command_true_descr,
				ARRAY_SIZE(mqtt_command_true_descr), &request);
	if (fields >= 0 && (fields & BIT(0)) != 0) {
		*output_active = request.output;
		return 0;
	}

	return -EINVAL;
}
