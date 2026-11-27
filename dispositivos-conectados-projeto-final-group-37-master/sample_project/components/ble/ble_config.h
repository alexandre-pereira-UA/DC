#pragma once
/* Private header of the ble component: proprietary configuration service (RF9) used for
 * field provisioning (RF10). Not in include/: only ble_gap.c and ble_task.c use it. */
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_uuid.h"

/** @brief Builds the service UUIDs from config (ble_uuid_base), registers the GATT
 *         service and creates the command queue. Call before the NimBLE host starts. */
esp_err_t ble_config_init(void);

/** @brief Queue of commands accepted by GATT writes; drained by ble_task (not by the
 *         NimBLE host task), so slow SD writes never block the BLE stack. */
QueueHandle_t ble_config_get_cmd_queue(void);

/** @brief Executes one queued command (period change or apply network). ble_task context. */
void ble_config_process_next_cmd(void);

/** @brief Notifies subscribed clients that the provisioning status changed. */
void ble_config_notify_status(void);

/** @brief 128-bit service UUID for the scan response, or NULL if the service is disabled. */
const ble_uuid128_t *ble_config_get_service_uuid(void);