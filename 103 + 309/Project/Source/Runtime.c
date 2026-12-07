#include "main.h"
#include "Runtime.h"

UINT8 SeriesNum = 7;

void Runtime_Boot(void)
{
	Init_RTC();

	InitDelay();
	Power_Boot();

	jtag_disableAndConfIO();

	InitNVIC();
	InitIO();
	InitSystemMonitorData_EEPROM();
	ConfigStore_Init();
	LogRecord_Init();
	InitAFE1();
	InitCan();
	InitADC();

	InitData_SOC();

	InitTimer();
	__enable_irq();


	InitUSART_CommonUpper();

	SystemRuntime_MarkBootReady();
	SystemRuntime_SetProjectVersion(1U);
	InitProID();

	EnableLowPowerDebug();
	LogRecord_RequestStartup();
	Init_IWDG();
}

void Runtime_RunOnce(void)
{
    SysTime_LatchTaskFlags();

    App_CommonUpper();
    App_Can();
    App_FlashUpdate();

    /* Keep serving the ACK while the IAP deadline is pending. No AFE
     * reconfiguration, low-power entry or periodic application work. */
    if (AppUpgrade_IsPending()) {
        Feed_IWatchDog;
        return;
    }

    App_AFEGet();
    App_AnlogCal();
    App_LogRecord();
    Power_Process();

    Feed_IWatchDog;
}
