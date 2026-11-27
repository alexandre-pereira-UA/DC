#pragma once

#include "esp_err.h"

/**
 * @brief Starts telemetry (MQTT over mqtt:// or ws://) and its task.
 *
 * RF5'/RF17: the records come from the persistent SD queue (storage API), not from the
 * sample hub. The task is woken by a task notification from storage (signal only) and a
 * record is acknowledged with storage_ack_up_to() only after its PUBACK (QoS 1).
 * Must be called after storage_start_task().
 */
esp_err_t telemetry_start(void);