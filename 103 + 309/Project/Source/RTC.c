#include "main.h"

typedef struct RTC_RUNTIME_TAG
{
	volatile bool wake;
	UINT32 stop_start_counter;
	UINT32 last_wakeup_seconds;
} RTC_RUNTIME;

static RTC_RUNTIME s_rtc;
struct RTC_ELEMENT RTC_time;

#define RTC_WAIT_TIMEOUT         ((UINT32)0x00FFFFFFU)
#define RTC_WAKEUP_DEFAULT_SECONDS ((UINT32)3U)

static void RTC_EnableBackupAccess(void)
{
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
	PWR_BackupAccessCmd(ENABLE);
}

static UINT8 RTC_WaitForLastTaskSafe(void)
{
	UINT32 timeout = RTC_WAIT_TIMEOUT;

	while ((RTC->CRL & RTC_FLAG_RTOFF) == (uint16_t)RESET)
	{
		if (timeout-- == 0U)
		{
			return 0U;
		}
	}

	return 1U;
}

static UINT8 RTC_WaitForSynchroSafe(void)
{
	UINT32 timeout = RTC_WAIT_TIMEOUT;

	RTC->CRL &= (uint16_t)~RTC_FLAG_RSF;
	while ((RTC->CRL & RTC_FLAG_RSF) == (uint16_t)RESET)
	{
		if (timeout-- == 0U)
		{
			return 0U;
		}
	}

	return 1U;
}

static UINT8 RTC_EnableLsiOscillator(void)
{
	UINT32 timeout = RTC_WAIT_TIMEOUT;

	RCC_LSICmd(ENABLE);
	while (RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET)
	{
		if (timeout-- == 0U)
		{
			return 0U;
		}
	}

	return 1U;
}

// 此函数为——Linux源码中的mktime算法修改为——易读懂型
// 1970年1月1日0时为UNIX TIME的纪元时间
UINT32 Seccond_Cal(struct RTC_ELEMENT *RTC_t)
{
	UINT32 Y_day, M_day, D_day;
	UINT32 X_day, T_sec;

	if (0 >= (int)(RTC_t->RTC_Time_Month -= 2))
	{ // 前两个月被推到上一年去
		RTC_t->RTC_Time_Month += 12;
		RTC_t->RTC_Time_Year -= 1;
	}
	Y_day = (RTC_t->RTC_Time_Year - 1) * 365 + RTC_t->RTC_Time_Year / 4 - RTC_t->RTC_Time_Year / 100 + RTC_t->RTC_Time_Year / 400;
	M_day = 367 * RTC_t->RTC_Time_Month / 12 - 30 + 59;
	D_day = RTC_t->RTC_Time_Day - 1;
	X_day = (UINT32)(Y_day + M_day + D_day) - 719162; // 719162为0年0月0日0时到纪元时间的天数
	T_sec = ((X_day * 24 + RTC_t->RTC_Time_Hour) * 60 + RTC_t->RTC_Time_Minute) * 60 + RTC_t->RTC_Time_Second;

	return T_sec;
}

static UINT8 RTC_ClearAlarmPending(void)
{
    RTC_ClearITPendingBit(RTC_IT_ALR);
    RTC_ClearFlag(RTC_FLAG_ALR);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    EXTI_ClearITPendingBit(EXTI_Line17);
    NVIC_ClearPendingIRQ(RTCAlarm_IRQn);
    return 1U;
}

static UINT8 RTC_DisableSecondInterrupt(void)
{
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ITConfig(RTC_IT_SEC, DISABLE);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ClearITPendingBit(RTC_IT_SEC);
    return RTC_WaitForLastTaskSafe();
}

static UINT8 RTC_DisableAlarmInterrupt(void)
{
    RTC_ITConfig(RTC_IT_ALR, DISABLE);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    return RTC_ClearAlarmPending();
}

static UINT8 RTC_EnableAlarmAfterSeconds(UINT32 wake_seconds)
{
    UINT32 start_counter;
    if (wake_seconds == 0U) wake_seconds = 1U;
    if (!RTC_ClearAlarmPending()) return 0U;
    start_counter = RTC_GetCounter();
    s_rtc.stop_start_counter = start_counter;
    s_rtc.last_wakeup_seconds = 0U;
    RTC_SetAlarm(start_counter + wake_seconds);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ITConfig(RTC_IT_ALR, ENABLE);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    NVIC_ClearPendingIRQ(RTCAlarm_IRQn);
    return 1U;
}

void RTC_AlarmConfig(void)
{
	NVIC_InitTypeDef NVIC_InitStructure;
	EXTI_InitTypeDef EXTI_InitStructure;

	//------------EXTI17 配置 -------------------
	EXTI_InitStructure.EXTI_Line = EXTI_Line17;
	EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
	EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising;
	EXTI_InitStructure.EXTI_LineCmd = ENABLE;
	EXTI_Init(&EXTI_InitStructure);
	//------------设置 中断-------------------
	NVIC_InitStructure.NVIC_IRQChannel = RTCAlarm_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
}

UINT32 RTC_GetWakeupPeriodSeconds(void)
{
	if(g_stLowPowerRtcStatus.mode == NORMAL_MODE)
	{
		return 10; /* IWDG keeps running in STOP; leave LSI tolerance margin. */
	}
	return RTC_WAKEUP_DEFAULT_SECONDS;
}

UINT32 RTC_GetLastWakeupPeriodSeconds(void)
{
	return s_rtc.last_wakeup_seconds;
}

UINT8 RTC_WKTimeConfig(void)
{
    UINT32 wake_seconds;
    RTC_EnableBackupAccess();
    if (!RTC_DisableSecondInterrupt() || !RTC_DisableAlarmInterrupt())
        goto failed;
    wake_seconds = RTC_GetWakeupPeriodSeconds();
    if (!RTC_EnableAlarmAfterSeconds(wake_seconds))
        goto failed;
    return 1U;
failed:
    (void)RTC_DisableAlarmInterrupt();
    // SystemError_SetActive(ERROR_LSE, 1U);
    return 0U;
}

void RTC_DisableStopWakeup(void)
{
	RTC_EnableBackupAccess();
	RTC_DisableAlarmInterrupt();
}

UINT8 Init_RTC(void)
{
    struct RTC_ELEMENT initial_time = {2018, 12, 31, 23, 59, 30};
    UINT32 bdcr, source, previous_counter=0U;
    UINT8 valid_time, preserve_counter=0U;

    RTC_EnableBackupAccess();
    if (!RTC_EnableLsiOscillator()) return 0U;
    bdcr=RCC->BDCR;
    source=bdcr & RCC_BDCR_RTCSEL;
    valid_time=(UINT8)((bdcr & RCC_BDCR_RTCEN) != 0U &&
        BKP_ReadBackupRegister(BKP_DR1)==RTC_BKP_DATA);

    if (source != 0U && source != RCC_BDCR_RTCSEL_LSI) {
        UINT16 backup[(BKP_DR10-BKP_DR2)/4U+1U];
        UINT16 reg;
        /* Changing RTCSEL resets the backup domain. Keep the App's
         * sleep reason, SOC-save result and fault snapshot in DR2-DR10. */
        if (valid_time && source==RCC_BDCR_RTCSEL_LSE &&
            (bdcr & RCC_BDCR_LSERDY) != 0U && RTC_WaitForSynchroSafe()) {
            previous_counter=RTC_GetCounter();
            preserve_counter=1U;
        }
        for (reg=BKP_DR2; reg<=BKP_DR10; reg+=4U)
            backup[(reg-BKP_DR2)/4U]=BKP_ReadBackupRegister(reg);
        BKP_DeInit();
        for (reg=BKP_DR2; reg<=BKP_DR10; reg+=4U)
            BKP_WriteBackupRegister(reg, backup[(reg-BKP_DR2)/4U]);
        valid_time=0U;
    }

    RCC_LSEConfig(RCC_LSE_OFF);
    RCC_RTCCLKConfig(RCC_RTCCLKSource_LSI);
    RCC_RTCCLKCmd(ENABLE);
    if (!RTC_WaitForSynchroSafe() || !RTC_WaitForLastTaskSafe()) return 0U;
    if (!valid_time) {
        RTC_SetPrescaler(39999U);
        if (!RTC_WaitForLastTaskSafe()) return 0U;
        RTC_SetCounter(preserve_counter ?
            previous_counter : Seccond_Cal(&initial_time)-TIME_ZOOM);
        if (!RTC_WaitForLastTaskSafe()) return 0U;
        BKP_WriteBackupRegister(BKP_DR1, RTC_BKP_DATA);
    }
    if (!RTC_DisableSecondInterrupt() || !RTC_DisableAlarmInterrupt()) return 0U;
    RTC_AlarmConfig();
    return 1U;
}

UINT8 RTC_IsStopWakeup(void)
{
	return s_rtc.wake ? 1U : 0U;
}

void RTC_ClearStopWakeup(void)
{
	s_rtc.wake = false;
}

static void RTC_HandleAlarmWakeup(void)
{
	UINT8 had_alarm = 0;

	if (RTC_GetITStatus(RTC_IT_ALR) != RESET)
	{
		RTC_ClearITPendingBit(RTC_IT_ALR);
		RTC_WaitForLastTaskSafe();
		had_alarm = 1;
	}

	if (EXTI_GetITStatus(EXTI_Line17) != RESET)
	{
		EXTI_ClearITPendingBit(EXTI_Line17);
		had_alarm = 1;
	}

	if (had_alarm)
	{
		/*
		 * Use the RTC counter delta instead of the configured/default wake
		 * period. Unsigned subtraction also handles the 32-bit counter wrap.
		 */
		s_rtc.last_wakeup_seconds = RTC_GetCounter() - s_rtc.stop_start_counter;
		s_rtc.wake = true;
	}
}

void RTCAlarm_IRQHandler(void)
{
	RTC_HandleAlarmWakeup();
}
