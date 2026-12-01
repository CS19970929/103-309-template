#ifndef PROJECT_STORAGE_FLASH_H
#define PROJECT_STORAGE_FLASH_H

#define FLASH_ADDR_IAP_START             0x08000000
#define FLASH_ADDR_APP_START             0x08004800

/* Confirmed STM32F103CB: 128 KiB Flash, 1 KiB erase page. */
#define FLASH_STORAGE_PAGE_SIZE ((UINT32)0x400U)

/* Counts shared by runtime parameters and host register windows. */
#define E2P_PARA_NUM_PROTECT 65
#define E2P_PARA_NUM_RTC 12
#define E2P_PARA_NUM_OTHER_ELEMENT1 32

#define FLASH_STORAGE_AFE_WORD_COUNT     ((UINT16)24)
#define FLASH_STORAGE_LOG_RECORD_COUNT   ((UINT16)100)
#include "Config.h"
#define SOC_SNAPSHOT_MANUAL_OVERRIDE 1U
#define FLASH_NORMAL_SLEEP_VALUE         ((UINT16)0x1234)
#define FLASH_DEEP_SLEEP_VALUE           ((UINT16)0x1235)
#define FLASH_HICCUP_SLEEP_VALUE         ((UINT16)0x1236)
#define FLASH_SLEEP_CHARGER_WAKE_VALUE   ((UINT16)0x1237)
#define FLASH_UNDERVOLTAGE_SLEEP_VALUE   ((UINT16)0x1238)
#define FLASH_SLEEP_RESET_VALUE          ((UINT16)0xFFFF)

#define BOOT_FLAG_RESET_VALUE            FLASH_SLEEP_RESET_VALUE

typedef struct STORAGE_FLASH_SOC_DATA {
    UINT32 remaining_as10, basis_as10, cycles_x100, discharged_remainder_as10;
    UINT32 low_entry_as10;
    UINT16 low_context_start_mv, low_context_afe_uv_mv, low_context_series_count;
    UINT16 flags;
} STORAGE_FLASH_SOC_DATA;

/* STM32F103CB: eight 1 KiB pages. Statistics are outside parameter resets. */
#define FLASH_STORAGE_BEGIN             ((UINT32)0x0801E000U)
#define FLASH_STORAGE_END               ((UINT32)0x08020000U)
#define FLASH_CONFIG_A                  FLASH_STORAGE_BEGIN
#define FLASH_CONFIG_B                  ((UINT32)0x0801E400U)
#define FLASH_STATE_A                   ((UINT32)0x0801E800U)
#define FLASH_STATE_B                   ((UINT32)0x0801EC00U)
#define FLASH_LOG_A                     ((UINT32)0x0801F000U)
#define FLASH_LOG_B                     ((UINT32)0x0801F400U)
#define FLASH_STATS_A                   ((UINT32)0x0801F800U)
#define FLASH_STATS_B                   ((UINT32)0x0801FC00U)

UINT16 StorageFlash_GetDiagnostics(void);
void StorageFlash_ReportSocFailure(void);
UINT8 StorageFlash_InitParameters(void);
UINT8 StorageFlash_SaveParameters(void);
UINT8 StorageFlash_ResetConfig(void);
UINT8 StorageFlash_ConfigRestartPending(void);
UINT16 StorageFlash_GetBaudMode(void);
UINT8 StorageFlash_SetBaudMode(UINT16 mode);
UINT8 StorageFlash_ReadSerialNumber(UINT8 *serial, UINT16 length);
UINT8 StorageFlash_WriteSerialNumber(const UINT8 *serial, UINT16 length);
UINT8 StorageFlash_ReadBatteryNumber(UINT8 number[BATTERY_NUMBER_LENGTH]);
UINT8 StorageFlash_WriteBatteryNumber(const UINT8 number[BATTERY_NUMBER_LENGTH]);
UINT8 StorageFlash_AppendLog(UINT8 event, UINT8 delta);
UINT8 StorageFlash_ClearLog(void);
UINT8 StorageFlash_IsLogReadable(void);
#define FLASH_STATISTICS_COUNT 11U
void StorageFlash_InitStatistics(UINT32 reset_cause, UINT16 sleep_flag);
void StorageFlash_UpdateFaultStatistics(UINT16 active_faults);
UINT8 StorageFlash_ReadStatistics(UINT32 counts[FLASH_STATISTICS_COUNT]);
UINT8 StorageFlash_ClearFaultStatistics(void);
void StorageFlash_FlushStatistics(void);

#define APP_RESTART_IAP 1U
#define APP_RESTART_CONFIG 2U
UINT8 AppUpgrade_RequestIap(void);

UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data);
UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data);
UINT8 StorageFlash_SaveAfeData(const UINT16 *values, UINT16 word_count);
UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[FLASH_STORAGE_LOG_RECORD_COUNT][2]);

void App_FlashUpdate(void);

#endif
