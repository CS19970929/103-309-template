/* Uses the real Flash, Runtime, SOC and persistent-failure timer. Only board
 * peripherals and the transport polling functions are replaced on the host. */
static struct { UINT32 CSR; } host_rcc;
#define RCC (&host_rcc)
static UINT32 s_persistent_error_tick;
static UINT8 s_persistent_error_tracking;
static UINT8 ctl_low, afe_initialized, uart_initialized, timer_initialized;
static UINT8 uart_busy;
static UINT32 mos_closes, samples, uart_polls, iap_polls, deep_entries;

static UINT16 BootFlag_Read(void) { return FLASH_NORMAL_SLEEP_VALUE; }
static void RCC_ClearFlag(void) { RCC->CSR=0U; }
static void Init_RTC(void) {}
static void InitDelay(void) {}
static void SleepDeal_HandleBootSleepStartup(void) {}
static void jtag_disableAndConfIO(void) {}
static void InitNVIC(void) {}
static void InitIO(void) { ctl_low=1U; }
static void __delay_ms(UINT16 ms) { assert(ms==20U); }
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
static void App_FlashUpdate(void) { ++iap_polls; }
static void App_LogRecord(void) {}
static void LowPower_Request(int mode) { g_stLowPowerRtcStatus.mode=(UINT8)mode; }
static UINT8 Sci_IsAnyPortBusy(void) { return uart_busy; }
static void rtc_sleep(void) { if (g_stLowPowerRtcStatus.mode==DEEP_MODE) ++deep_entries; }
#define Feed_IWatchDog ((void)0)

void SystemRuntime_CaptureFaultSnapshot(void) {}
void InitSystemMonitorData_EEPROM(void) {}
void SystemRuntime_MarkBootReady(void) {}
void SystemRuntime_SetProjectVersion(UINT8 version) { assert(version==1U); }
static UINT8 Fault_ApplyMosPermits(UINT8 charge, UINT8 discharge)
{
    assert(!charge && !discharge && afe_initialized);
    close_ctlc();
    ++mos_closes;
    return 1U;
}

/* RUNTIME_AND_DELAY_SOURCE */

static void test_storage_runtime(const UINT8 *backup)
{
    const UINT32 flash_base=0x08000000U;
    const UINT32 stats_offset=FLASH_STATS_A-flash_base;

    g_stLowPowerRtcStatus.mode=NO_SLEEP;
    /* Use valid empty statistics for the synthetic case only. */
    if (!Storage_RecordValid(FLASH_STATS_A,STORAGE_STATS_MAGIC,sizeof(STORAGE_STATS_DATA)))
        memset((void *)FLASH_STATS_A,0xFF,2048);
    RCC->CSR=RCC_CSR_SFTRSTF;
    Runtime_Boot();
    assert(s_runtime_mode==RUNTIME_STORAGE_FAULT_AT_BOOT);
    assert(SystemError_IsActive(ERROR_STATUS_EEPROM_STORE) && ctl_low);
    assert(!afe_initialized && g_stCellInfoReport.u16VCell[31]==61001U);
    tick=30000U;
    Runtime_RunOnce();
    assert(uart_polls==1U && iap_polls==1U && !samples && !deep_entries);

    memcpy((void *)flash_base,backup,0x20000);
    if (!Storage_RecordValid(FLASH_STATS_A,STORAGE_STATS_MAGIC,sizeof(STORAGE_STATS_DATA)))
        memset((void *)FLASH_STATS_A,0xFF,2048);
    test_reset_generation=1U;
    RCC->CSR=RCC_CSR_SFTRSTF;
    cut_after=mutations;
    Runtime_Boot();
    assert(s_runtime_mode==RUNTIME_STORAGE_FAULT_AT_BOOT && ctl_low && !afe_initialized);
    cut_after=-1;
    assert(memcmp((const void *)flash_base,backup,stats_offset)==0);
    RCC->CSR=RCC_CSR_SFTRSTF;
    Runtime_Boot();
    assert(s_runtime_mode==RUNTIME_RUN && afe_initialized && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    Runtime_RunOnce();
    assert(samples==1U && uart_polls==2U && iap_polls==2U);

    cut_after=mutations;
    assert(!StorageFlash_SetBaudMode(3U));
    assert(!StorageFlash_AppendLog(7U,8U));
    StorageFlash_UpdateFaultStatistics(1U);
    StorageFlash_ReportSocFailure();
    assert(!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    assert((StorageFlash_GetDiagnostics() & 15U)==15U);
    Runtime_RunOnce();
    assert(s_runtime_mode==RUNTIME_RUN && samples==2U && !mos_closes);
    cut_after=-1;

    /* Only losing the trusted core configuration may force this mode. */
    SystemError_SetActive(ERROR_EEPROM_STORE, 1U);
    tick=UINT32_MAX-100U;
    Runtime_RunOnce();
    assert(s_runtime_mode==RUNTIME_STORAGE_FAULT_IN_RUN && mos_closes==1U);
    assert(samples==2U && uart_polls==4U && iap_polls==4U);
    tick+=29999U;
    Runtime_RunOnce();
    assert(!deep_entries);
    ++tick;
    uart_busy=1U;
    Runtime_RunOnce();
    assert(!deep_entries);
    uart_busy=0U;
    Runtime_RunOnce();
    assert(deep_entries==1U && mos_closes==1U);

    memcpy((void *)flash_base,backup,0x20000);
    test_reset_generation=0U;
    g_stLowPowerRtcStatus.mode=NO_SLEEP;
    tick=0U;
    mutations=0;
    puts("PASS storage fault runtime: UART and IAP polled, busy UART delays RUN DEEP entry");
}
