#pragma once

/** RF19: Battery Service 0x180F, Battery Level 0x2A19 (uint8 0..100, read + notify). */
void ble_battery_init(void);

/** Chamado a cada leitura nova: notifica os subscritores quando o nível muda. */
void ble_battery_update(void);
