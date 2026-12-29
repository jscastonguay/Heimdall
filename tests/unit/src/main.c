#include <errno.h>
#include <string.h>

#include <zephyr/fff.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/sys/printk.h>
#include <zephyr/ztest.h>

#include "device_name.h"
#include "mqtt_config.h"
#include "network_config.h"
#include "storage.h"

DEFINE_FFF_GLOBALS;
FAKE_VALUE_FUNC(int, storage_load_name, char *, size_t);
FAKE_VALUE_FUNC(int, storage_save_name, const char *);

static char fake_stored_name[DEVICE_NAME_BUFFER_SIZE];

static int fake_load_name(char *name, size_t name_size)
{
    size_t length = strlen(fake_stored_name) + 1;

    if (length > name_size) {
        return -ENOSPC;
    }

    memcpy(name, fake_stored_name, length);
    return length;
}

static void reset_name_fakes(void *unused)
{
    ARG_UNUSED(unused);

    RESET_FAKE(storage_load_name);
    RESET_FAKE(storage_save_name);
    FFF_RESET_HISTORY();
    fake_stored_name[0] = '\0';
    storage_load_name_fake.return_val = -ENOENT;
    storage_save_name_fake.return_val = 0;
    zassert_ok(device_name_init());
}

ZTEST_SUITE(heimdall_unit, NULL, NULL, reset_name_fakes, NULL, NULL);

ZTEST(heimdall_unit, test_parse_dhcp_preserves_last_static_values)
{
    char payload[] = "{\"mode\":\"dhcp\"}";
    struct network_settings current = { .mode = NETWORK_MODE_STATIC };
    struct network_settings parsed;

    zassert_ok(net_addr_pton(NET_AF_INET, "192.0.2.10", &current.address));
    zassert_ok(net_addr_pton(NET_AF_INET, "255.255.255.0", &current.netmask));
    zassert_ok(net_addr_pton(NET_AF_INET, "192.0.2.1", &current.gateway));
    zassert_ok(network_settings_parse(payload, strlen(payload), &current, &parsed));

    zassert_equal(parsed.mode, NETWORK_MODE_DHCP);
    zassert_mem_equal(&parsed.address, &current.address, sizeof(current.address));
    zassert_mem_equal(&parsed.netmask, &current.netmask, sizeof(current.netmask));
    zassert_mem_equal(&parsed.gateway, &current.gateway, sizeof(current.gateway));
}

ZTEST(heimdall_unit, test_parse_valid_static_settings)
{
    char payload[] = "{\"mode\":\"static\",\"address\":\"192.0.2.20\","
             "\"netmask\":\"255.255.255.0\",\"gateway\":\"192.0.2.1\"}";
    struct network_settings current = { .mode = NETWORK_MODE_DHCP };
    struct network_settings parsed;
    struct net_in_addr expected;

    zassert_ok(network_settings_parse(payload, strlen(payload), &current, &parsed));
    zassert_equal(parsed.mode, NETWORK_MODE_STATIC);
    zassert_ok(net_addr_pton(NET_AF_INET, "192.0.2.20", &expected));
    zassert_mem_equal(&parsed.address, &expected, sizeof(expected));
    zassert_ok(net_addr_pton(NET_AF_INET, "255.255.255.0", &expected));
    zassert_mem_equal(&parsed.netmask, &expected, sizeof(expected));
    zassert_ok(net_addr_pton(NET_AF_INET, "192.0.2.1", &expected));
    zassert_mem_equal(&parsed.gateway, &expected, sizeof(expected));
}

ZTEST(heimdall_unit, test_parse_rejects_noncontiguous_mask)
{
    char payload[] = "{\"mode\":\"static\",\"address\":\"192.0.2.20\","
             "\"netmask\":\"255.0.255.0\",\"gateway\":\"192.0.2.1\"}";
    struct network_settings current = { 0 };
    struct network_settings parsed;

    zassert_equal(network_settings_parse(payload, strlen(payload), &current, &parsed),
              -EINVAL);
}

ZTEST(heimdall_unit, test_parse_rejects_missing_fields_and_unknown_mode)
{
    char missing_fields[] = "{\"mode\":\"static\",\"address\":\"192.0.2.20\"}";
    char unknown_mode[] = "{\"mode\":\"automatic\"}";
    struct network_settings current = { 0 };
    struct network_settings parsed;

    zassert_equal(network_settings_parse(missing_fields, strlen(missing_fields),
                         &current, &parsed), -EINVAL);
    zassert_equal(network_settings_parse(unknown_mode, strlen(unknown_mode),
                         &current, &parsed), -EINVAL);
}

ZTEST(heimdall_unit, test_parse_rejects_invalid_ipv4_address)
{
    char payload[] = "{\"mode\":\"static\",\"address\":\"not-an-ip\","
             "\"netmask\":\"255.255.255.0\",\"gateway\":\"192.0.2.1\"}";
    struct network_settings current = { 0 };
    struct network_settings parsed;

    zassert_true(network_settings_parse(payload, strlen(payload), &current, &parsed) < 0);
}

ZTEST(heimdall_unit, test_name_uses_default_when_storage_is_empty)
{
    char name[DEVICE_NAME_BUFFER_SIZE];

    zassert_ok(device_name_copy(name, sizeof(name)));
    zassert_equal(strcmp(name, "Heimdall"), 0);
    zassert_equal(storage_load_name_fake.call_count, 1);
}

ZTEST(heimdall_unit, test_name_restores_stored_value)
{
    char name[DEVICE_NAME_BUFFER_SIZE];

    snprintk(fake_stored_name, sizeof(fake_stored_name), "atelier");
    storage_load_name_fake.custom_fake = fake_load_name;

    zassert_ok(device_name_init());
    zassert_ok(device_name_copy(name, sizeof(name)));
    zassert_equal(strcmp(name, "atelier"), 0);
}

ZTEST(heimdall_unit, test_name_persists_before_updating_memory)
{
    char name[DEVICE_NAME_BUFFER_SIZE];

    zassert_ok(device_name_update("laboratoire"));
    zassert_equal(storage_save_name_fake.call_count, 1);
    zassert_equal(strcmp(storage_save_name_fake.arg0_val, "laboratoire"), 0);
    zassert_ok(device_name_copy(name, sizeof(name)));
    zassert_equal(strcmp(name, "laboratoire"), 0);
}

ZTEST(heimdall_unit, test_name_storage_error_leaves_current_value_unchanged)
{
    char name[DEVICE_NAME_BUFFER_SIZE];

    storage_save_name_fake.return_val = -EIO;
    zassert_equal(device_name_update("non-conserve"), -EIO);
    zassert_ok(device_name_copy(name, sizeof(name)));
    zassert_equal(strcmp(name, "Heimdall"), 0);
}

ZTEST(heimdall_unit, test_name_rejects_empty_or_oversized_values)
{
    char oversized[DEVICE_NAME_BUFFER_SIZE + 1];
    char unterminated[DEVICE_NAME_BUFFER_SIZE];

    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = '\0';
    memset(unterminated, 'x', sizeof(unterminated));
    zassert_equal(device_name_update(""), -EINVAL);
    zassert_equal(device_name_update(oversized), -EINVAL);
    zassert_equal(device_name_update(unterminated), -EINVAL);
    zassert_equal(storage_save_name_fake.call_count, 0);
}

ZTEST(heimdall_unit, test_mqtt_defaults_are_valid_when_broker_is_disabled)
{
    struct mqtt_settings settings;

    mqtt_settings_defaults(&settings);
    zassert_ok(mqtt_settings_validate(&settings));
    zassert_equal(settings.publish_period_seconds, 10);
    zassert_equal(settings.port, 1883);
    zassert_equal(settings.keepalive_seconds, 30);
    zassert_false(settings.tls_enabled);
}

ZTEST(heimdall_unit, test_mqtt_configuration_requires_ca_for_enabled_tls)
{
    struct mqtt_settings settings;

    mqtt_settings_defaults(&settings);
    snprintk(settings.broker_host, sizeof(settings.broker_host), "broker.example");
    settings.tls_enabled = true;
    zassert_equal(mqtt_settings_validate(&settings), -EINVAL);
}

ZTEST(heimdall_unit, test_mqtt_configuration_validation_rejects_bad_options)
{
    struct mqtt_settings settings;

    mqtt_settings_defaults(&settings);
    settings.qos = 3;
    zassert_equal(mqtt_settings_validate(&settings), -EINVAL);

    mqtt_settings_defaults(&settings);
    settings.publish_period_seconds = 0;
    zassert_ok(mqtt_settings_validate(&settings));

    settings.publish_period_seconds = 86401;
    zassert_equal(mqtt_settings_validate(&settings), -EINVAL);
}

ZTEST(heimdall_unit, test_mqtt_command_requires_json_boolean)
{
    char turn_on[] = "{\"output\":true}";
    char turn_off[] = "{\"output\":false}";
    char invalid[] = "{\"output\":\"on\"}";
    bool output = false;

    zassert_ok(mqtt_command_parse(turn_on, strlen(turn_on), &output));
    zassert_true(output);
    zassert_ok(mqtt_command_parse(turn_off, strlen(turn_off), &output));
    zassert_false(output);
    zassert_equal(mqtt_command_parse(invalid, strlen(invalid), &output), -EINVAL);
}

ZTEST(heimdall_unit, test_mqtt_parser_preserves_secret_unless_cleared)
{
    char payload[] = "{\"broker_host\":\"mqtt.example\",\"client_id\":\"heimdall\","
		     "\"username\":\"operator\",\"password\":\"\","
		     "\"status_topic\":\"heimdall/status\","
		     "\"command_topic\":\"heimdall/command\","
		     "\"port\":8883,\"qos\":1,\"keepalive_seconds\":60,"
		     "\"publish_period_seconds\":15,\"tls_enabled\":1,"
		     "\"clean_session\":1,\"retain_status\":0,"
		     "\"clear_password\":0,\"clear_ca_certificate\":0}";
    struct mqtt_settings current;
    struct mqtt_settings parsed;

    mqtt_settings_defaults(&current);
    snprintk(current.broker_host, sizeof(current.broker_host), "mqtt.example");
    snprintk(current.username, sizeof(current.username), "operator");
    snprintk(current.password, sizeof(current.password), "hidden");
    snprintk(current.ca_certificate, sizeof(current.ca_certificate),
	     "-----BEGIN CERTIFICATE-----\\nAQID\\n-----END CERTIFICATE-----");

    zassert_ok(mqtt_settings_parse(payload, strlen(payload), &current, &parsed));
    zassert_equal(strcmp(parsed.password, "hidden"), 0);
    zassert_equal(strcmp(parsed.ca_certificate, current.ca_certificate), 0);
    zassert_equal(parsed.qos, 1);
    zassert_equal(parsed.publish_period_seconds, 15);
}
