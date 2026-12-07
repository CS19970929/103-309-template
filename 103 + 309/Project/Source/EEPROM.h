#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H
/* Fixed Modbus windows; no external EEPROM driver. */
#define E2P_PARA_NUM_PROTECT 65U
#define E2P_PARA_NUM_OTHER_ELEMENT1 32U
#define E2P_PARA_NUM_RTC 12U
void InitE2PROM(void);
UINT8 EEPROM_SaveRWParametersToFlash(void);
#endif
