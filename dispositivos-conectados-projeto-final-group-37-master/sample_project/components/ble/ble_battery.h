#pragma once

/** Battery Service 0x180F, Nivel da bateria 0x2A19. */
void ble_battery_init(void);

/** Chamado a cada leitura nova: notifica os subscritores quando o nível muda. */
void ble_battery_update(void);
