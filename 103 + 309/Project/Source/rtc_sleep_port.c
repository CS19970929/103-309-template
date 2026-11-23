#include "main.h"
#include "LowPowerSleep.h"
#include "rtc_sleep_afe_port.h"
#include "rtc_sleep_port.h"

UINT8 RtcSleep_PortIsOneSecondTick(void)
{
    return g_st_SysTimeFlag.bits.b1Sys1000msFlag;
}

UINT16 RtcSleep_PortGetCellMinMv(void)
{
    return g_stCellInfoReport.u16VCellMin;
}

UINT16 RtcSleep_PortGetChargeCurrentMa(void)
{
    return g_stCellInfoReport.u16Ichg;
}

UINT16 RtcSleep_PortGetDischargeCurrentMa(void)
{
    return g_stCellInfoReport.u16IDischg;
}

UINT16 RtcSleep_PortGetLowVoltageSleepMv(void)
{
    return OtherElement.u16Sleep_Vlow;
}

UINT8 RtcSleep_PortIsMcuWakeActive(void)
{
    return (UINT8)(MCUI_ENI_DI1==0);
}

UINT8 RtcSleep_PortGetExternalCommCounter(void)
{
    return SleepDeal_GetExternalCommCounter();
}

UINT8 RtcSleep_PortUpdateRtcData(void)
{
    return RtcSleep_AfePortUpdateRtcData();
}

UINT8 RtcSleep_PortHasCurrentWake(enum irqWakeup *source)
{
    return RtcSleep_AfePortHasCurrentWake(source);
}

UINT8 RtcSleep_PortHasAfeWake(enum irqWakeup *source)
{
    return RtcSleep_AfePortHasAfeWake(source);
}

void RtcSleep_PortCommitResetSleep(UINT8 sleep_mode)
{
    SleepDeal_Continue(sleep_mode);
}

void RtcSleep_PortEnterStop(void)
{
    GPIO_InitTypeDef bus;

    bus.GPIO_Pin = BOARD_IO_PIN(BOARD_IO_AFE_SCL) | BOARD_IO_PIN(BOARD_IO_AFE_SDA);
    bus.GPIO_Mode = GPIO_Mode_AIN;
    bus.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(BOARD_AFE_I2C_GPIO, &bus);
    Feed_IWatchDog;
    /* The LED is active low. Keep the pulse within the existing wake work. */
    MCUO_DEBUG_LED1 = 1;
    Sys_StopMode();
    MCUO_DEBUG_LED1 = 0;
    Feed_IWatchDog;
}

void RtcSleep_PortDisableStopWakeup(void)
{
    LowPower_DisableWakeupExti();
    RTC_DisableStopWakeup();
}

void RtcSleep_PortRestoreAfterStop(void)
{
    InitRunAfterStopWakeup();
}


UINT32 RtcSleep_PortGetLastWakeupSeconds(void)
{
    return RTC_GetLastWakeupPeriodSeconds();
}

void RtcSleep_PortAddRuntimeSeconds(UINT32 seconds)
{
    extern UINT32 su32_Interval_S_Tcnt;

    su32_Interval_S_Tcnt += seconds;
}

void cpu_frequency_conf(void)
{
#if PROJECT_CFG_SYSCLK_USE_HSE
    if (RCC_GetSYSCLKSource() != RCC_CFGR_SWS_HSE) {
        UINT32 timeout = HSE_STARTUP_TIMEOUT;
        RCC_HSEConfig(RCC_HSE_ON);
        if (RCC_WaitForHSEStartUp() == SUCCESS) {
            RCC_SYSCLKConfig(RCC_SYSCLKSource_HSE);
            while (RCC_GetSYSCLKSource() != RCC_CFGR_SWS_HSE && timeout != 0U) --timeout;
            if (RCC_GetSYSCLKSource() != RCC_CFGR_SWS_HSE)
                RCC_SYSCLKConfig(RCC_SYSCLKSource_HSI);
        }
    }
#endif
    SystemCoreClockUpdate();
    InitDelay();
}
