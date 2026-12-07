#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H
/* Fixed Modbus windows; no external EEPROM driver. */
#define E2P_PARA_NUM_PROTECT 65U
#define E2P_PARA_NUM_OTHER_ELEMENT1 32U
#define E2P_PARA_NUM_RTC 12U
void ConfigStore_Init(void);
UINT8 ConfigStore_Save(void);
#endif
