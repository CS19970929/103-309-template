#include "main.h"

volatile union SLEEP_MODE Sleep_Mode;
enum SLEEP_STATUS Sleep_Status = SLEEP_HICCUP_SHIFT;
volatile UINT8 RTC_ExtComCnt;
UINT8 gu8_SleepStatus;
uint8_t reset_sleep_state;

#define SLEEP_FORCE_DEEP_VCELL_MV 2750u
#define SLEEP_FORCE_DEEP_DELAY_S 180u

/* Preserve the installed bootloader's sleep flags and the board wakeup wiring.
   A sleep request is processed once here, never in the AFE sampling routine. */
static void sleep_enter(enum _SLEEP_MODE mode)
{
    UINT16 flag;
    if (u8FlashUpdateFlag || u8FlashUpdateE2PROM)
        return;
    flag = mode == DEEP_MODE ? FLASH_DEEP_SLEEP_VALUE :
           mode == HICCUP_MODE ? FLASH_HICCUP_SLEEP_VALUE : FLASH_NORMAL_SLEEP_VALUE;

    if (!afe_sleep())
    {
        (void)afe_init();
        Sleep_Mode.all = 0;
        Sleep_Status = SLEEP_HICCUP_SHIFT;
        return;
    }
    if (FLASH_COMPLETE != FlashWriteOneHalfWord(FLASH_ADDR_SLEEP_FLAG, flag))
    {
        (void)afe_init();
        Sleep_Mode.all = 0;
        Sleep_Status = SLEEP_HICCUP_SHIFT;
        return;
    }
    LogRecord_Flag.bits.Log_Sleep = 1;
    LogEvent_Record(LogRecord_Flag.bits.Log_Sleep, BMS_SLEEP, &su32_Interval_S_Tcnt);
    MCU_RESET();
}

void IsSleepStartUp(void)
{
	switch (FlashReadOneHalfWord(FLASH_ADDR_SLEEP_FLAG))
	{
	case FLASH_HICCUP_SLEEP_VALUE:
		if (FLASH_COMPLETE == FlashWriteOneHalfWord(FLASH_ADDR_SLEEP_FLAG, FLASH_SLEEP_RESET_VALUE))
		{
			IOstatus_RTCMode();
			InitWakeUp_RTCMode();

			Sys_StopMode();
			IORecover_RTCMode();
		}
		break;
	case FLASH_NORMAL_SLEEP_VALUE:
		if (FLASH_COMPLETE == FlashWriteOneHalfWord(FLASH_ADDR_SLEEP_FLAG, FLASH_SLEEP_RESET_VALUE))
		{
			IOstatus_NormalMode();
			InitWakeUp_NormalMode();
			Sys_StopMode();
			IORecover_NormalMode();
		}
		break;
	case FLASH_DEEP_SLEEP_VALUE:
		if (FLASH_COMPLETE == FlashWriteOneHalfWord(FLASH_ADDR_SLEEP_FLAG, FLASH_SLEEP_RESET_VALUE))
		{
			IOstatus_DeepMode();
			InitWakeUp_DeepMode();
			// Sys_StandbyMode();		//銝�憭IO嚗��?
			Sys_StopMode();
			IORecover_DeepMode();
		}
		break;
	case FLASH_SLEEP_RESET_VALUE:
		// 銝�憭�
		break;
	default:
		break;
	}
}

void App_SleepDeal(void)
{
    static UINT32 idle_s, low_s, deep_s;
    static UINT8 last_com;
    bool activity;
    bool communication;
    UINT16 vmin;

    if (u8FlashUpdateFlag || u8FlashUpdateE2PROM)
        return;

    if (Sleep_Mode.bits.b1ForceToSleep_L3)
    {
        sleep_enter(DEEP_MODE);
        return;
    }
    if (Sleep_Mode.bits.b1ForceToSleep_L2)
    {
        sleep_enter(NORMAL_MODE);
        return;
    }
    if (Sleep_Mode.bits.b1ForceToSleep_L1)
    {
        sleep_enter(HICCUP_MODE);
        return;
    }
    if (!gu8_1000msAccClock_Flag)
        return;
    gu8_1000msAccClock_Flag = 0;

    communication = (last_com != RTC_ExtComCnt);
    last_com = RTC_ExtComCnt;
    activity = !bms_sample_valid() || g_stCellInfoReport.u16Ichg >= 2u ||
               g_stCellInfoReport.u16IDischg >= 2u || is_charger_online();
    if (activity)
    {
        idle_s = low_s = deep_s = 0;
        return;
    }

    vmin = g_stCellInfoReport.u16VCellMin;
    if (vmin < SLEEP_FORCE_DEEP_VCELL_MV)
    {
        if (++deep_s >= SLEEP_FORCE_DEEP_DELAY_S)
        {
            deep_s = 0;
            sleep_enter(DEEP_MODE);
            return;
        }
    }
    else
        deep_s = 0;

    if (vmin < OtherElement.u16Sleep_Vlow)
    {
        idle_s = 0;
        if (OtherElement.u16Sleep_TimeVlow &&
            ++low_s >= (UINT32)OtherElement.u16Sleep_TimeVlow * 60u)
        {
            low_s = 0;
            sleep_enter(DEEP_MODE);
        }
        return;
    }

    low_s = 0;
    if (communication)
        idle_s = 0;
    else if (OtherElement.u16Sleep_TimeNormal &&
             ++idle_s >= (UINT32)OtherElement.u16Sleep_TimeNormal * 60u)
    {
        idle_s = 0;
        sleep_enter(NORMAL_MODE);
    }
}
