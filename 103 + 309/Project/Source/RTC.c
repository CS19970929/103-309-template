#include "main.h"

static volatile UINT8 s_rtc_wake;
struct RTC_ELEMENT RTC_time;

/* RSF and RTOFF take only a few RTCCLK cycles with LSI running. */
#define RTC_WAIT_TIMEOUT 100000U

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
static UINT32 Seccond_Cal(struct RTC_ELEMENT *RTC_t)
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

static UINT8 RTC_DisableSecondInterrupt(void)
{
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ITConfig(RTC_IT_SEC, DISABLE);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ClearITPendingBit(RTC_IT_SEC);
    return 1U;
}

static UINT8 RTC_DisableAlarmInterrupt(void)
{
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ITConfig(RTC_IT_ALR, DISABLE);
    if (!RTC_WaitForLastTaskSafe()) return 0U;
    RTC_ClearITPendingBit(RTC_IT_ALR);
    EXTI_ClearITPendingBit(EXTI_Line17);
    NVIC_ClearPendingIRQ(RTCAlarm_IRQn);
    return 1U;
}

static void RTC_AlarmConfig(void)
{
    EXTI_InitTypeDef exti = {EXTI_Line17, EXTI_Mode_Interrupt, EXTI_Trigger_Rising, ENABLE};
    NVIC_InitTypeDef nvic = {RTCAlarm_IRQn, 0U, 0U, ENABLE};
    EXTI_Init(&exti);
    EXTI->IMR &= ~EXTI_Line17;
    NVIC_Init(&nvic);
}

UINT8 RTC_ArmStopWakeup(UINT32 seconds)
{
    s_rtc_wake = 0U;
    EXTI->IMR &= ~EXTI_Line17;
    /* The APB1 RTC registers need resynchronization after hardware STOP. */
    if (!RTC_WaitForSynchroSafe() || !RTC_DisableAlarmInterrupt())
        return 0U;
    RTC_SetAlarm(RTC_GetCounter() + seconds);
    if (!RTC_WaitForLastTaskSafe())
        return 0U;
    EXTI->IMR |= EXTI_Line17;
    RTC_ITConfig(RTC_IT_ALR, ENABLE);
    return RTC_WaitForLastTaskSafe();
}

UINT8 RTC_DisableStopWakeup(void)
{
    EXTI->IMR &= ~EXTI_Line17;
    EXTI_ClearITPendingBit(EXTI_Line17);
    NVIC_ClearPendingIRQ(RTCAlarm_IRQn);
    s_rtc_wake = 0U;
    return (UINT8)((RCC->BDCR & RCC_BDCR_RTCEN) != 0U &&
        RTC_WaitForSynchroSafe() && RTC_DisableAlarmInterrupt());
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
    return s_rtc_wake;
}

void RTCAlarm_IRQHandler(void)
{
    /* APB1 RTC flags are synchronized by the foreground after STOP. */
    if (EXTI_GetITStatus(EXTI_Line17) != RESET)
    {
        EXTI_ClearITPendingBit(EXTI_Line17);
        s_rtc_wake = 1U;
    }
}
