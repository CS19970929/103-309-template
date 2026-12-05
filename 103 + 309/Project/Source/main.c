#include "main.h"
#include "afe.h"

UINT8 SeriesNum = 16;
const unsigned char SeriesSelect_AFE1[16][16] = {
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 1�?
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 2�?
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 3
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 4
	{0, 1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 5
	{0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 6
	{0, 1, 2, 3, 4, 5, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0},	   // 7
	{0, 1, 2, 3, 4, 5, 6, 7, 0, 0, 0, 0, 0, 0, 0, 0},	   // 8
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0, 0, 0, 0},	   // 9
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 0, 0, 0, 0, 0},	   // 10
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 0, 0, 0, 0},	   // 11
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 0, 0, 0},	   // 12
	{0, 1, 2, 3, 4, 5, 6, 7, 9, 9, 10, 11, 12, 0, 0, 0},   // 13
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0, 0},  // 14
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0}, // 15
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15} // 16
};

void InitVar(void);
void InitDevice(void);
void InitSci(void);
void App_Sci(void);
void InitSystemWakeUp(void);
int main(void)
{
	InitDevice(); // 初�?�化外�??
	InitVar();	  // 初�?�化变�??
	(void)afe_init();
	while (1)
	{
		App_SysTime();
		if (!afe_is_configured() && g_st_SysTimeFlag.bits.b1Sys1000msFlag3)
		{
			(void)afe_init();
		}
		App_AFEGet();
		if (bms_sample_valid())
		{
			App_WarnCtrl();
			SH_AFE_GetProtectStatus();
			if (g_st_SysTimeFlag.bits.b1Sys200msFlag3)
				App_MOS_Relay_Ctrl();
		}

		App_SOC();
		App_Sci();
		App_FlashUpdate();
		App_E2promDeal();
		App_CellBalance();
#ifdef __FUNC__CAN__
		App_Can();
#endif					 // __FUNC__CAN__
		App_SleepDeal();

#ifdef __FUNC__HEAT__
		App_Heat_Cool_Ctrl();
#endif
		App_LogRecord();
		App_ProID_Deal();

#ifdef wdog_enable
		Feed_IWatchDog;
#endif
	}
}

void InitDevice(void)
{
	SystemInit(); // HSE默�?�倍�?��??2MHz，�?�果�?HSE切回HSI怎么处理�?前还没了�?

	InitDelay();
	IsSleepStartUp();

	jtag_disableAndConfIO();

	InitNVIC();
	InitIO();
#ifdef ELOG_OUTPUT_ENABLE
	InitUSART_CommonUpper();
	elogInit();
#endif
	InitSystemWakeUp();
	InitE2PROM(); // 决定把这�?放在前面，优先级提高，因为�?�户串口初�?�化，有�?能�?��?�其�?己的数�??
				  // InitAFE1();
#ifdef __FUNC__CAN__
	InitCan();
#endif // __FUNC__CAN__
	// InitADC();
	InitSci();

#ifdef __FUNC__HEAT__
	InitHeat_Cool();
#endif

	InitMosRelay_DOx();
	InitData_SOC(); // 必须放在读完eeprom数据后面


#ifdef wdog_enable
	Init_IWDG();
#endif // !1
	InitTimer();
	log_w("init over");

}

void InitVar(void)
{
	// SystemMonitorResetData_EEPROM();							//这个函数的初始化默�?�需求功能修改了，�?�修改EEPROM的上电标志位
	InitSystemMonitorData_EEPROM();
	AFE3520_SyncSeriesNum(OtherElement.u16Sys_SeriesNum);
	AFE3520_UpdateSenseResScaleSafe();

	SystemStatus.bits.b1StartUpBMS = 0; // 去掉开机时�?
	SystemStatus.bits.b1Status_ToSleep = 1;

	// SystemStatus.bits.b4Status_ProjectVer = 1;
	LogRecord_Flag.bits.Log_StartUp = 1;
}

void InitSystemWakeUp(void)
{
}

void InitSci(void)
{
	InitUSART_CommonUpper();
}

void App_Sci(void)
{
	App_CommonUpper();
}
