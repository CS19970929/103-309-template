#ifndef PROJECT_STORAGE_FLASH_H
#define PROJECT_STORAGE_FLASH_H

#include "SocEnhance.h"
#include "ConfigStore.h"

#define FLASH_ADDR_IAP_START             0x08000000
#define FLASH_ADDR_APP_START             0x08004800

/* Reserved persistent-storage pages start at 0x0801C000. */
#define FLASH_ADDR_SH367309_VALUE        0x0801E000
#define FLASH_ADDR_SH367309_FLAG         0x0801E800
#define FLASH_ADDR_UPGRADE_PARAM_FLAG    ((UINT32)0x0801F000)
#define FLASH_ADDR_FACTORY_AGING_FLAG    ((UINT32)0x0801F400)
#define FLASH_ADDR_UPDATE_FLAG           0x0801F800
#define FLASH_ADDR_SLEEP_FLAG            0x0801FC00

#if defined(STM32F10X_MD)
#define FLASH_STORAGE_PAGE_SIZE          ((UINT32)0x00000400)
#else
#define FLASH_STORAGE_PAGE_SIZE          ((UINT32)0x00000800)
#endif
#define FLASH_STORAGE_SLOT_SIZE          FLASH_STORAGE_PAGE_SIZE

#define FLASH_ADDR_STORAGE_CONFIG_SLOT_A    ((UINT32)0x0801C000)
#define FLASH_ADDR_STORAGE_CONFIG_SLOT_B    ((UINT32)0x0801C800)
#define FLASH_ADDR_STORAGE_LOG_SLOT_A    ((UINT32)0x0801D000)
#define FLASH_ADDR_STORAGE_LOG_SLOT_B    ((UINT32)0x0801D800)
#define FLASH_ADDR_STORAGE_SOC_SLOT_A    FLASH_ADDR_SH367309_VALUE
#define FLASH_ADDR_STORAGE_SOC_SLOT_B    FLASH_ADDR_SH367309_FLAG
#define FLASH_ADDR_STORAGE_SN_SLOT_A     ((UINT32)0x0801E400)
#define FLASH_ADDR_STORAGE_SN_SLOT_B     ((UINT32)0x0801EC00)

#define FLASH_STORAGE_LOG_RECORD_COUNT   ((UINT16)100)

#define FLASH_309_RTC_RTC_VALUE          ((UINT16)0x1222)
#define FLASH_309_RTC_NORMAL_VALUE       ((UINT16)0x2333)
#define FLASH_309_NORMAL_NORMAL_VALUE    ((UINT16)0xFFFF)

/* App->IAP request uses the SRAM mailbox at 0x20004FE0; these legacy values are not boot gates. */
#define FLASH_TO_IAP_VALUE               ((UINT16)0x00AB)
#define FLASH_TO_APP_VALUE               ((UINT16)0xFFFF)
#define FLASH_UPGRADE_PARAM_FLAG_RESET   ((UINT16)0xFFFF)
#define FLASH_FACTORY_AGING_DONE_VALUE   ((UINT16)0xA93D)
#define FLASH_FACTORY_AGING_RESET_VALUE  ((UINT16)0xFFFF)
#define FLASH_FACTORY_AGING_STATE_RUNNING ((UINT16)0xA931)
#define FLASH_FACTORY_AGING_STATE_STOPPED ((UINT16)0xA930)
#define FLASH_FACTORY_AGING_STATE_DONE   FLASH_FACTORY_AGING_DONE_VALUE

#define FLASH_NORMAL_SLEEP_VALUE         ((UINT16)0x1234)
#define FLASH_DEEP_SLEEP_VALUE           ((UINT16)0x1235)
#define FLASH_HICCUP_SLEEP_VALUE         ((UINT16)0x1236)
#define FLASH_SLEEP_CHARGER_WAKE_VALUE   ((UINT16)0x1237)
#define FLASH_SLEEP_RESET_VALUE          ((UINT16)0xFFFF)

#define BOOT_FLAG_RESET_VALUE            FLASH_SLEEP_RESET_VALUE
typedef SocSnapshot STORAGE_FLASH_SOC_DATA;

UINT8 AppUpgrade_RequestIap(void);
UINT8 AppUpgrade_IsPending(void);

UINT8 StorageFlash_LoadSerial(UINT8 *data, UINT16 length);
UINT8 StorageFlash_SaveSerial(const UINT8 *data, UINT16 length);
UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data);
UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data);
UINT8 StorageFlash_LoadConfig(BmsConfig *data);
UINT8 StorageFlash_SaveConfig(const BmsConfig *data);
UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[FLASH_STORAGE_LOG_RECORD_COUNT][2]);
UINT8 StorageFlash_AppendLogs(const UINT8 records[FLASH_STORAGE_LOG_RECORD_COUNT][2], UINT8 start, UINT8 count);
UINT8 StorageFlash_ClearLog(void);
UINT8 StorageFlash_IsBusy(void);

void StorageFlash_PrintBootCheck(void);
void App_FlashUpdate(void);
void APP_To_IAP_Jump(void);
void InitAreaSelect(void);

#endif
