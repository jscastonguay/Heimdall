#ifndef HEIMDALL_MQTT_CLIENT_H
#define HEIMDALL_MQTT_CLIENT_H

#include "mqtt_config.h"

int mqtt_service_init(void);
int mqtt_client_update_settings(const struct mqtt_settings *settings);
void mqtt_client_input_changed(void);
void mqtt_client_get_status(struct mqtt_settings *settings, bool *connected,
			    int *last_error);

#endif
