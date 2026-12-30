#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/data/json.h>
#include <zephyr/kernel.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/sys/printk.h>

#include "device_name.h"
#include "io.h"
#include "mqtt_client.h"
#include "mqtt_config.h"
#include "network.h"
#include "network_config.h"
#include "storage.h"
#include "web.h"

#define DEVICE_NAME_JSON_BUFFER_SIZE (DEVICE_NAME_BUFFER_SIZE * 6 + 16)

struct name_request {
    char name[DEVICE_NAME_BUFFER_SIZE];
};

struct mqtt_status_response {
    char broker_host[MQTT_BROKER_HOST_MAX];
    char client_id[MQTT_CLIENT_ID_MAX];
    char username[MQTT_USERNAME_MAX];
    char status_topic[MQTT_TOPIC_MAX];
    char command_topic[MQTT_TOPIC_MAX];
    int32_t port;
    int32_t qos;
    int32_t keepalive_seconds;
    int32_t publish_period_seconds;
    int32_t tls_enabled;
    int32_t clean_session;
    int32_t retain_status;
    int32_t has_password;
    int32_t has_ca_certificate;
    int32_t connected;
    int32_t error;
};

static uint16_t http_port = 80;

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
    struct io_state state;
    int length;

    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    io_get_state(&state);
    length = snprintf(response, sizeof(response),
              "{\"input\":%s,\"output\":%s}",
              state.input_active ? "true" : "false",
              state.output_active ? "true" : "false");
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

    ret = io_set_output(request_value == '1');
    request_length = 0;
    invalid_request = false;
    if (ret < 0) {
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

static const struct json_obj_descr name_request_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct name_request, name, JSON_TOK_STRING_BUF),
};

static const struct json_obj_descr name_response_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct name_request, name, JSON_TOK_STRING_BUF),
};

static int name_status_handler(struct http_client_ctx *client,
                   enum http_transaction_status status,
                   const struct http_request_ctx *request_ctx,
                   struct http_response_ctx *response_ctx, void *user_data)
{
    static char response[DEVICE_NAME_JSON_BUFFER_SIZE];
    struct name_request current_name = { 0 };
    int ret;

    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    ret = device_name_copy(current_name.name, sizeof(current_name.name));
    if (ret < 0) {
        return ret;
    }

    ret = json_obj_encode_buf(name_response_descr, ARRAY_SIZE(name_response_descr),
                  &current_name, response, sizeof(response));
    if (ret < 0) {
        return ret;
    }

    response_ctx->status = HTTP_200_OK;
    response_ctx->body = (const uint8_t *)response;
    response_ctx->body_len = strlen(response);
    response_ctx->final_chunk = true;
    return 0;
}

static struct http_resource_detail_dynamic name_status_resource_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_GET),
        .content_type = "application/json",
    },
    .cb = name_status_handler,
};

static int name_config_handler(struct http_client_ctx *client,
                   enum http_transaction_status status,
                   const struct http_request_ctx *request_ctx,
                   struct http_response_ctx *response_ctx, void *user_data)
{
    static char payload[DEVICE_NAME_JSON_BUFFER_SIZE];
    static size_t payload_length;
    static bool invalid_payload;
    static const uint8_t saved_response[] = "{\"saved\":true}";
    static const uint8_t invalid_response[] = "{\"error\":\"nom invalide\"}";
    static const uint8_t storage_error_response[] = "{\"error\":\"sauvegarde impossible\"}";
    struct name_request requested = { 0 };
    int64_t fields;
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
        fields = -EINVAL;
    } else {
        payload[payload_length] = '\0';
        fields = json_obj_parse(payload, payload_length, name_request_descr,
                    ARRAY_SIZE(name_request_descr), &requested);
    }
    payload_length = 0;
    invalid_payload = false;

    if (fields < 0 || (fields & BIT(0)) == 0 || requested.name[0] == '\0') {
        response_ctx->status = HTTP_400_BAD_REQUEST;
        response_ctx->body = invalid_response;
        response_ctx->body_len = sizeof(invalid_response) - 1;
        response_ctx->final_chunk = true;
        return 0;
    }

    ret = device_name_update(requested.name);
    if (ret < 0) {
        printk("Erreur %d : sauvegarde du nom dans ZMS\n", ret);
        response_ctx->status = HTTP_500_INTERNAL_SERVER_ERROR;
        response_ctx->body = storage_error_response;
        response_ctx->body_len = sizeof(storage_error_response) - 1;
        response_ctx->final_chunk = true;
        return 0;
    }

    response_ctx->status = HTTP_200_OK;
    response_ctx->body = saved_response;
    response_ctx->body_len = sizeof(saved_response) - 1;
    response_ctx->final_chunk = true;
    return 0;
}

static struct http_resource_detail_dynamic name_config_resource_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_POST),
        .content_type = "application/json",
    },
    .cb = name_config_handler,
};

static int network_status_handler(struct http_client_ctx *client,
                  enum http_transaction_status status,
                  const struct http_request_ctx *request_ctx,
                  struct http_response_ctx *response_ctx, void *user_data)
{
    static char response[192];
    struct network_status network;
    char address[NET_IPV4_ADDR_LEN];
    char netmask[NET_IPV4_ADDR_LEN];
    char gateway[NET_IPV4_ADDR_LEN];
    int length;

    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    network_get_status(&network);
    net_addr_ntop(NET_AF_INET, &network.settings.address, address, sizeof(address));
    net_addr_ntop(NET_AF_INET, &network.settings.netmask, netmask, sizeof(netmask));
    net_addr_ntop(NET_AF_INET, &network.settings.gateway, gateway, sizeof(gateway));

    length = snprintf(response, sizeof(response),
              "{\"mode\":\"%s\",\"ip\":\"%s\","
              "\"address\":\"%s\",\"netmask\":\"%s\","
              "\"gateway\":\"%s\",\"pending\":%s,\"error\":%d}",
              network.settings.mode == NETWORK_MODE_STATIC ? "static" : "dhcp",
              network.current_ipv4, address, netmask, gateway,
              network.pending ? "true" : "false", network.error);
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

static int decode_network_request(char *payload, size_t length,
                  struct network_settings *settings)
{
    struct network_status current;

    network_get_status(&current);
    return network_settings_parse(payload, length, &current.settings, settings);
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

    ret = network_submit_settings(&requested);
    if (ret == -EBUSY) {
        response_ctx->status = HTTP_409_CONFLICT;
        response_ctx->body = busy_response;
        response_ctx->body_len = sizeof(busy_response) - 1;
        response_ctx->final_chunk = true;
        return 0;
    }
    if (ret < 0) {
        response_ctx->status = ret == -EINVAL ? HTTP_400_BAD_REQUEST :
            HTTP_500_INTERNAL_SERVER_ERROR;
        response_ctx->body = ret == -EINVAL ? invalid_response :
            internal_error_response;
        response_ctx->body_len = ret == -EINVAL ?
            sizeof(invalid_response) - 1 : sizeof(internal_error_response) - 1;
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

static const struct json_obj_descr mqtt_status_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, broker_host, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, client_id, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, username, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, status_topic, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, command_topic, JSON_TOK_STRING_BUF),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, port, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, qos, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, keepalive_seconds, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, publish_period_seconds, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, tls_enabled, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, clean_session, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, retain_status, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, has_password, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, has_ca_certificate, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, connected, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct mqtt_status_response, error, JSON_TOK_NUMBER),
};

static int mqtt_status_handler(struct http_client_ctx *client,
                   enum http_transaction_status status,
                   const struct http_request_ctx *request_ctx,
                   struct http_response_ctx *response_ctx, void *user_data)
{
    static char response[1024];
    static struct mqtt_settings settings;
    static struct mqtt_status_response status_data;
    bool connected;
    int error;
    int ret;

    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    memset(&status_data, 0, sizeof(status_data));
    mqtt_client_get_status(&settings, &connected, &error);
    snprintk(status_data.broker_host, sizeof(status_data.broker_host), "%s",
             settings.broker_host);
    snprintk(status_data.client_id, sizeof(status_data.client_id), "%s",
             settings.client_id);
    snprintk(status_data.username, sizeof(status_data.username), "%s",
             settings.username);
    snprintk(status_data.status_topic, sizeof(status_data.status_topic), "%s",
             settings.status_topic);
    snprintk(status_data.command_topic, sizeof(status_data.command_topic), "%s",
             settings.command_topic);
    status_data.port = settings.port;
    status_data.qos = settings.qos;
    status_data.keepalive_seconds = settings.keepalive_seconds;
    status_data.publish_period_seconds = settings.publish_period_seconds;
    status_data.tls_enabled = settings.tls_enabled;
    status_data.clean_session = settings.clean_session;
    status_data.retain_status = settings.retain_status;
    status_data.has_password = settings.password[0] != '\0';
    status_data.has_ca_certificate = settings.ca_certificate[0] != '\0';
    status_data.connected = connected;
    status_data.error = error;

    ret = json_obj_encode_buf(mqtt_status_descr, ARRAY_SIZE(mqtt_status_descr),
                  &status_data, response, sizeof(response));
    if (ret < 0) {
        return ret;
    }

    response_ctx->status = HTTP_200_OK;
    response_ctx->body = (const uint8_t *)response;
    response_ctx->body_len = strlen(response);
    response_ctx->final_chunk = true;
    return 0;
}

static struct http_resource_detail_dynamic mqtt_status_resource_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_GET),
        .content_type = "application/json",
    },
    .cb = mqtt_status_handler,
};

static int mqtt_config_handler(struct http_client_ctx *client,
                   enum http_transaction_status status,
                   const struct http_request_ctx *request_ctx,
                   struct http_response_ctx *response_ctx, void *user_data)
{
    static char payload[8192];
    static size_t payload_length;
    static bool invalid_payload;
    static const uint8_t saved_response[] = "{\"saved\":true}";
    static const uint8_t invalid_response[] = "{\"error\":\"configuration MQTT invalide\"}";
    static const uint8_t storage_error_response[] = "{\"error\":\"sauvegarde MQTT impossible\"}";
    static struct mqtt_settings current;
    static struct mqtt_settings requested;
    bool connected;
    int last_error;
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
        mqtt_client_get_status(&current, &connected, &last_error);
        ret = mqtt_settings_parse(payload, payload_length, &current, &requested);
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

    ret = storage_save_mqtt(&requested);
    if (ret < 0) {
        printk("Erreur %d : sauvegarde de la configuration MQTT dans ZMS\n", ret);
        response_ctx->status = HTTP_500_INTERNAL_SERVER_ERROR;
        response_ctx->body = storage_error_response;
        response_ctx->body_len = sizeof(storage_error_response) - 1;
        response_ctx->final_chunk = true;
        return 0;
    }

    ret = mqtt_client_update_settings(&requested);
    if (ret < 0) {
        printk("Erreur %d : application de la configuration MQTT\n", ret);
        response_ctx->status = HTTP_500_INTERNAL_SERVER_ERROR;
        response_ctx->body = storage_error_response;
        response_ctx->body_len = sizeof(storage_error_response) - 1;
        response_ctx->final_chunk = true;
        return 0;
    }

    response_ctx->status = HTTP_200_OK;
    response_ctx->body = saved_response;
    response_ctx->body_len = sizeof(saved_response) - 1;
    response_ctx->final_chunk = true;
    return 0;
}

static struct http_resource_detail_dynamic mqtt_config_resource_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_POST),
        .content_type = "application/json",
    },
    .cb = mqtt_config_handler,
};

HTTP_SERVICE_DEFINE(heimdall_http_service, NULL, &http_port, 1, 1, NULL, NULL, NULL);

HTTP_RESOURCE_DEFINE(index_html_resource, heimdall_http_service, "/",
             &index_html_resource_detail);
HTTP_RESOURCE_DEFINE(name_status_resource, heimdall_http_service, "/api/name",
             &name_status_resource_detail);
HTTP_RESOURCE_DEFINE(name_config_resource, heimdall_http_service, "/api/name/config",
             &name_config_resource_detail);
HTTP_RESOURCE_DEFINE(state_resource, heimdall_http_service, "/api/state",
             &state_resource_detail);
HTTP_RESOURCE_DEFINE(output_resource, heimdall_http_service, "/api/output",
             &output_resource_detail);
HTTP_RESOURCE_DEFINE(network_status_resource, heimdall_http_service, "/api/network",
             &network_status_resource_detail);
HTTP_RESOURCE_DEFINE(network_config_resource, heimdall_http_service, "/api/network/config",
             &network_config_resource_detail);
HTTP_RESOURCE_DEFINE(mqtt_status_resource, heimdall_http_service, "/api/mqtt",
             &mqtt_status_resource_detail);
HTTP_RESOURCE_DEFINE(mqtt_config_resource, heimdall_http_service, "/api/mqtt/config",
             &mqtt_config_resource_detail);

int web_server_start(void)
{
    return http_server_start();
}

int web_server_stop(void)
{
    return http_server_stop();
}

int web_start(void)
{
    int ret = web_server_start();

    if (ret < 0) {
        printk("Erreur %d : démarrage du serveur HTTP\n", ret);
        return ret;
    }

    printk("Heimdall — serveur HTTP en écoute sur le port %u\n", http_port);
    return 0;
}
