/* Uses real Flash, Runtime and SOC. Sleep-policy timing is tested separately. */
#include "Power.h"
static struct { UINT32 CSR; } host_rcc;
#define RCC (&host_rcc)
static UINT8 ctl_low, afe_initialized, uart_initialized, timer_initialized;
static UINT32 mos_closes, samples, uart_polls, iap_polls, power_polls;
static BMS_MODE test_mode;
static UINT8 power_core_initialized;
static volatile UINT8 u8FlashUpdateFlag;
static unsigned resets, fault_irq_disabled;

UINT16 BootFlag_Read(void) { return FLASH_NORMAL_SLEEP_VALUE; }
static void RCC_ClearFlag(void) { RCC->CSR=0U; }
void Power_InitRtc(void) {}
static void InitDelay(void) {}
void Power_WaitForStopWake(UINT16 flag) { assert(flag==FLASH_NORMAL_SLEEP_VALUE); }
static void jtag_disableAndConfIO(void) {}
static void InitNVIC(void) {}
static void InitIO(void) { ctl_low=1U; }
static void __delay_ms(UINT16 ms) { assert(ms==20U || (ms==10U && ctl_low && u8FlashUpdateFlag)); }
static void __disable_fault_irq(void) { fault_irq_disabled=1U; }
static void MCU_RESET(void)
{
    assert(!u8FlashUpdateFlag && fault_irq_disabled && ctl_low);
    ++resets;
}
static void InitAFE1(void) { ++afe_initialized; assert(ctl_low); }
static void InitTimer(void) { timer_initialized=1U; }
static void InitUSART_CommonUpper(void) { uart_initialized=1U; }
static void InitADC(void) {}
static void __enable_irq(void) {}
static void InitProID(void) {}
static void ClearLowPowerDebug(void) {}
static void Init_IWDG(void) {}
static void SysTime_LatchTaskFlags(void) { assert(timer_initialized); }
static void ADC_Task(void) { assert(afe_initialized); ++samples; }
static void DataLoad_MosTemperature(void) {}
static void App_AFEGet(void) {}
static void close_ctlc(void) { ctl_low=1U; }
static void App_CommonUpper(void) { assert(uart_initialized); ++uart_polls; }
static void host_apply_flash_update(void);
void App_FlashUpdate(void) { ++iap_polls; host_apply_flash_update(); }
static void App_LogRecord(void) {}
BMS_MODE Power_Mode(void) { return test_mode; }
void Power_Run(UINT8 core_initialized) { ++power_polls; power_core_initialized=core_initialized; }

void SystemRuntime_CaptureFaultSnapshot(void) {}
void InitSystemMonitorData_EEPROM(void) {}
void SystemRuntime_MarkBootReady(void) {}
void SystemRuntime_SetProjectVersion(UINT8 version) { assert(version==1U); }
static UINT8 Fault_ApplyMosPermits(UINT8 charge, UINT8 discharge)
{
    assert(!charge && !discharge);
    close_ctlc();
    ++mos_closes;
    return 1U;
}

/* IAP_SOURCE */
/* RUNTIME_SOURCE */

static void test_storage_runtime(void)
{
    ctl_low=afe_initialized=uart_initialized=timer_initialized=0U;
    mos_closes=samples=uart_polls=iap_polls=power_polls=0U;
    test_mode=BMS_RUN;
    memset((void *)FLASH_STORAGE_BEGIN,0xFF,8192U);
    *(UINT16 *)FLASH_CONFIG_A=0x1111U;
    RCC->CSR=RCC_CSR_SFTRSTF;
    cut_after=0; /* Actual failure to initialize CONFIG, independent of its prior format. */
    Runtime_Boot();
    cut_after=-1;
    assert(!s_core_initialized && ctl_low && !afe_initialized);
    assert(SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    assert(g_stCellInfoReport.u16VCell[31]==61001U);
    Runtime_RunOnce();
    assert(uart_polls==1U && iap_polls==1U && !samples && power_polls==1U && !power_core_initialized);

    assert(StorageFlash_ResetConfig()); mos_closes=0U;
    RCC->CSR=RCC_CSR_IWDGRSTF;
    cut_after=mutations; /* Statistics failure must not prevent entering RUN. */
    Runtime_Boot();
    assert(s_core_initialized && afe_initialized && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    StorageFlash_FlushStatistics();
    assert(StorageFlash_GetDiagnostics() & STORAGE_ERROR_STATS);
    Runtime_RunOnce();
    assert(samples==1U && uart_polls==2U && iap_polls==2U);

    assert(!StorageFlash_SetBaudMode(3U));
    {
        const STORAGE_FLASH_LOG_DATA log={1U, {{7U,8U}}};
        assert(!StorageFlash_SaveLogData(&log));
    }
    StorageFlash_ReportSocFailure();
    assert((StorageFlash_GetDiagnostics() & 15U)==15U);
    Runtime_RunOnce();
    assert(s_core_initialized && samples==2U && !mos_closes);
    cut_after=-1;

    assert(Storage_SaveConfig(0)==0);
    SystemError_SetActive(ERROR_EEPROM_STORE,1U);
    tick=UINT32_MAX-100U;
    Runtime_RunOnce();
    assert(s_core_initialized && power_core_initialized && ctl_low);
    assert(samples==2U && uart_polls==4U && iap_polls==4U);
    test_mode=BMS_RTC;
    Runtime_RunOnce();
    assert(samples==2U && uart_polls==4U && iap_polls==4U && power_polls==5U);
    puts("PASS runtime: Flash-domain isolation, boot diagnostics/IAP service and RTC skips RUN workload");
}

static void test_iap_snapshots(void)
{
    STORAGE_FLASH_SOC_DATA soc;
    UINT32 counts[FLASH_STATISTICS_COUNT], running_capacity;
    UINT8 events[200];
    const UINT32 sram_base=0x20000000U;

    assert(VirtualAlloc((void *)(uintptr_t)sram_base,0x5000U,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)
           ==(void *)(uintptr_t)sram_base);
    memset((void *)FLASH_STORAGE_BEGIN,0xFF,8192U);
    persistence_boot(); reload_log();
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    assert(SOC_RequestSetOnce(80U));
    persistence_current_ma=-5000; tick+=20U; App_SOC(1U);
    running_capacity=s_soc.now_as10;
    LogRecord_Append(BMS_START_UP);
    cut_after=mutations; StorageFlash_UpdateFaultStatistics(1U); cut_after=-1;
    assert(s_statistics.state==STATS_DIRTY);
    assert(AppUpgrade_RequestIap() && AppUpgrade_MailboxMatches(0U));
    resets=ctl_low=0U; mutations=0;
    App_FlashUpdate();
    assert(!resets && !mutations && !AppUpgrade_MailboxMatches(APP_UPGRADE_MAILBOX_MAGIC));
    u8FlashUpdateFlag=APP_RESTART_IAP;
    App_FlashUpdate();
    assert(resets==1U && AppUpgrade_MailboxMatches(APP_UPGRADE_MAILBOX_MAGIC));
    assert(StorageFlash_LoadSocData(&soc) && soc.remaining_as10==running_capacity);
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(events);
    assert(events[0]==BMS_START_UP && events[1]==0U);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==1U && counts[10]==1U);

    /* A storage failure cannot strand the product in RUN or erase the old image. */
    persistence_current_ma=-5000; tick+=20U; App_SOC(1U);
    LogRecord_Append(CHG_OTP);
    assert(AppUpgrade_RequestIap());
    cut_after=mutations; u8FlashUpdateFlag=APP_RESTART_IAP; App_FlashUpdate(); cut_after=-1;
    assert(resets==2U && AppUpgrade_MailboxMatches(APP_UPGRADE_MAILBOX_MAGIC));
    assert(StorageFlash_LoadSocData(&soc) && soc.remaining_as10==running_capacity);
    assert((StorageFlash_GetDiagnostics() & (STORAGE_ERROR_SOC | STORAGE_ERROR_LOG)) ==
           (STORAGE_ERROR_SOC | STORAGE_ERROR_LOG));

    assert(StorageFlash_ResetConfig() && StorageFlash_ConfigRestartPending());
    u8FlashUpdateFlag=APP_RESTART_CONFIG; App_FlashUpdate();
    assert(resets==3U && !AppUpgrade_MailboxMatches(APP_UPGRADE_MAILBOX_MAGIC));
    assert(StorageFlash_LoadSocData(&soc) && soc.remaining_as10==s_soc.now_as10);
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(events);
    assert(events[0]==CHG_OTP);
    assert(AppUpgrade_RequestIap());
    AppUpgrade_Mailbox()->request_inv^=1U;
    u8FlashUpdateFlag=APP_RESTART_IAP;
    App_FlashUpdate();
    assert(resets==3U && !u8FlashUpdateFlag &&
           !AppUpgrade_MailboxMatches(APP_UPGRADE_MAILBOX_MAGIC) && SystemError_IsActive(ERROR_APP));
    puts("PASS IAP/config reset: ACK-gated mail, SOC/log/stats first, aborted and corrupt mail stay in APP");
}
