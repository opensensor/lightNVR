/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_HA_COMMAND_H
#define LIGHTNVR_HA_COMMAND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/authorization.h"
#include "core/camera_selector.h"
#include "database/db_auth.h"

struct mosquitto;

/*
 * Inbound Home Assistant command handling (G12B).
 *
 * Home Assistant sends commands on three topic shapes (prefix = the MQTT
 * topic prefix, e.g. "lightnvr"; <slug> is the lowercase HA-safe stream slug
 * from ha_discovery_slug()):
 *
 *   <prefix>/lightnvr/<slug>/recording/set   payload ON|OFF (case-insensitive)
 *   <prefix>/lightnvr/<slug>/detection/set   payload ON|OFF (case-insensitive)
 *   <prefix>/lightnvr/<slug>/preset/<preset-slug>/press
 *                                           payload "" / "{}" / "PRESS"
 *
 * Every command is authorized against a dedicated, scoped API token stored in
 * system_settings (see ha_commands_enabled / ha_command_token_uuid), created
 * from Settings → Home Assistant. The token carries only AUTHZ_CAMERA_CONFIGURE
 * and AUTHZ_PTZ_CONTROL and is never exposed to clients. The same
 * authorization pipeline as the REST API is used: the token identity becomes
 * the principal, the fleet camera row is resolved by stream name, and the
 * action is evaluated with authorization_evaluate(). Commands are audited via
 * audit_log_operation() with action "ha.command".
 *
 * After a successful command the per-stream state document
 *   <prefix>/lightnvr/<slug>/state
 * is published as {"recording":"ON"|"OFF","detection":"ON"|"OFF"} (retained),
 * matching the value_template contract emitted by ha_discovery.c.
 *
 * Fail-closed: when the feature flag is unset or the token is missing, inactive
 * or inactive user, every command is rejected and audited; a log line is
 * rate-limited to one per minute.
 */

typedef enum {
    HA_AUTHZ_OK = 0,          /* token + policy + scope all allow the action */
    HA_AUTHZ_DISABLED,        /* ha_commands_enabled is not '1'               */
    HA_AUTHZ_NO_TOKEN,        /* no token uuid stored, or token not active   */
    HA_AUTHZ_UNKNOWN_STREAM,  /* no stream (fleet camera) with that name      */
    HA_AUTHZ_DENIED,          /* policy/scope decision: deny                  */
    HA_AUTHZ_ERROR            /* evaluation or lookup failure (fail closed)   */
} ha_command_authz_result_t;

void ha_command_publish_state(const char *stream_name);

/* True when the ha_commands_enabled system setting is "1". */
bool ha_command_enabled(void);

/*
 * Provision the dedicated scoped token and flip the feature flag on.
 * Idempotent: a no-op when already enabled with a live token; otherwise a new
 * token is created (any previous token is revoked first) and stored.
 * Returns 0 on success, -1 on failure (feature stays disabled).
 */
int ha_command_enable(const user_t *actor);

/* Revoke the scoped token (if any) and clear the feature flag. Returns 0. */
int ha_command_disable(const user_t *actor);

/*
 * Subscribe to the HA command topics on the given mosquitto client. Called
 * from the MQTT on_connect path after the HA discovery setup. Returns 0 when
 * all three subscriptions were issued, -1 otherwise (logged).
 */
int ha_command_init(struct mosquitto *mosq);

/*
 * Evaluate authorization for an action against the named stream's fleet
 * camera, using the scoped HA token as the principal. Returns HA_AUTHZ_OK and
 * fills user/camera/evaluation on success; otherwise returns a failure code
 * and leaves the outputs zeroed.
 */
ha_command_authz_result_t ha_command_authorize(authorization_action_t action,
                                                const char *stream_name,
                                                user_t *user_out,
                                                fleet_camera_t *camera_out,
                                                authorization_evaluation_t *evaluation_out);

/*
 * Handle one MQTT message. Returns true when the topic matched an HA command
 * topic (consumed, whatever the outcome), false otherwise so the caller can
 * fall through to other handlers.
 */
bool ha_command_handle_message(const char *topic, const void *payload,
                               size_t payload_len);

#endif /* LIGHTNVR_HA_COMMAND_H */
