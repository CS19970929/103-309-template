#include "main.h"
#include "Runtime.h"

UINT8 SeriesNum = 7;
enum RUNTIME_MODE {
    RUNTIME_STARTUP,
    RUNTIME_RUN,
    RUNTIME_STORAGE_FAULT_AT_BOOT,
    RUNTIME_STORAGE_FAULT_IN_RUN
};
static enum RUNTIME_MODE s_runtime_mode;

static UINT8 Runtime_CanRun(void)
{
    if (s_runtime_mode==RUNTIME_RUN && SystemError_IsActive(ERROR_STATUS_EEPROM_STORE)) {
        s_runtime_mode=RUNTIME_STORAGE_FAULT_IN_RUN;
        (void)Fault_ApplyMosPermits(0U, 0U);
    }
    return (UINT8)(s_runtime_mode==RUNTIME_RUN);
}

void Runtime_Boot(void)
{
	UINT32 reset_cause=RCC->CSR;
	UINT16 sleep_flag=BootFlag_Read();
	UINT8 attempt, storage_ready=0U;
    /* Read BKP evidence before RTC fallback can reinitialize the domain. */
    SystemRuntime_CaptureFaultSnapshot();
	RCC_ClearFlag();
	/* Capture reset evidence before RTC setup can clear RCC/backup state. */
	StorageFlash_InitStatistics(reset_cause,sleep_flag);
	Init_RTC();

	InitDelay();
	SleepDeal_HandleBootSleepStartup();

	jtag_disableAndConfIO();

	InitNVIC();
	InitIO();
	/* Give temporary programming failures a bounded retry before exposing service. */
	for (attempt=0U; attempt<3U; ++attempt) {
		if (StorageFlash_InitParameters()) { storage_ready=1U; break; }
		__delay_ms(20U);
	}
	storage_ready=(UINT8)(storage_ready && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
	if (storage_ready) InitAFE1();
	InitCan();

	if (storage_ready && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE)) InitData_SOC();
	storage_ready=(UINT8)(storage_ready && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
	if (!storage_ready) {
		UINT8 cell;
		close_ctlc();
		SystemError_SetActive(ERROR_EEPROM_STORE, 1U);
		for (cell=0U; cell<sizeof(g_stCellInfoReport.u16VCell)/sizeof(g_stCellInfoReport.u16VCell[0]); ++cell)
			g_stCellInfoReport.u16VCell[cell]=61001U;
	}

	InitTimer();
	InitUSART_CommonUpper();
	if (storage_ready) InitADC();
	__enable_irq();


	InitSystemMonitorData_EEPROM();
	if (storage_ready) {
		g_u32CS_Res_AFE = ((UINT32)OtherElement.u16Sys_CS_Res_Num * 1000) / OtherElement.u16Sys_CS_Res;
		SystemRuntime_MarkBootReady();
	}
	SystemRuntime_SetProjectVersion(1U);
	InitProID();

	ClearLowPowerDebug();
	if (storage_ready) LogRecord_RequestStartup();
	Init_IWDG();
	s_runtime_mode=storage_ready ? RUNTIME_RUN : RUNTIME_STORAGE_FAULT_AT_BOOT;
}

void Runtime_RunOnce(void)
{
	SysTime_LatchTaskFlags();

	if (Runtime_CanRun()) {
		ADC_Task();
		DataLoad_MosTemperature();
		App_AFEGet();
	}
	/* Preserve the RUN fault timeout. A failed boot has no initialized SOC to
	 * save, so it stays in service instead of running the DEEP save path. */
	if (s_runtime_mode!=RUNTIME_STORAGE_FAULT_AT_BOOT)
		SystemRuntime_ObservePersistentFailures();
	if (Runtime_CanRun() && g_stLowPowerRtcStatus.mode==DEEP_MODE) {
		rtc_sleep();
		return;
	}
	App_CommonUpper();

	if (Runtime_CanRun()) rtc_sleep();

	App_Can();
	App_FlashUpdate();

	if (Runtime_CanRun()) {
		App_LogRecord();
		if (Runtime_CanRun()) StorageFlash_StatisticsTask();
	}
	(void)Runtime_CanRun();
	if (s_runtime_mode==RUNTIME_STORAGE_FAULT_IN_RUN &&
		g_stLowPowerRtcStatus.mode==DEEP_MODE && !Sci_IsAnyPortBusy() && !Can_IsBusy())
		rtc_sleep();

	Feed_IWatchDog;

}
