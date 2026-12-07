#include "main.h"
#include "Runtime.h"

UINT8 SeriesNum = 7;

void Runtime_Boot(void)
{
	Init_RTC();

	InitDelay();
	SleepDeal_HandleBootSleepStartup();

	jtag_disableAndConfIO();

	InitNVIC();
	InitIO();
	InitUSART_CommonUpper();
	ConfigStore_Init();
	InitAFE1();
	InitCan();
	InitADC();

	InitData_SOC();

	InitTimer();
	__enable_irq();


	InitSystemMonitorData_EEPROM();
	g_u32CS_Res_AFE = ((UINT32)OtherElement.u16Sys_CS_Res_Num * 1000) / OtherElement.u16Sys_CS_Res;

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
    rtc_sleep();

    Feed_IWatchDog;
}
