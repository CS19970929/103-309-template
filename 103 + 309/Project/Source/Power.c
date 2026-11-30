#include "main.h"

#define POWER_UV_STOP_TICKS 18000U
#define POWER_FAULT_STOP_TICKS 30000U
#define POWER_IDLE_TICKS (PROJECT_CFG_RTC_IDLE_SECONDS * 100U)
#define POWER_RTC_SECONDS 3U
#define POWER_OFF_RTC_SECONDS 10U
#define POWER_ACTIVITY_A10 2U
#define POWER_UV_MARGIN_MV 20U

#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
#define KEY_SLEEP_TICKS 5U
#define KEY_WAKE_STEPS 5U
#else
#define KEY_SLEEP_TICKS 300U
#define KEY_WAKE_STEPS 100U
#endif
enum { KEY_READY, KEY_TIMING, KEY_WAIT_RELEASE };

static BMS_MODE s_mode;
/* Enabled EXTI wake sources share a preemption priority. Foreground exchange
 * masks interrupts so a serviced edge cannot be lost before WFI. */
static volatile UINT8 s_wake_events;
static UINT8 s_rtc_ready;
static UINT8 s_product_off;
static UINT8 s_manual_stop;
static UINT8 s_key_state;
static UINT8 s_uv_zeroed, s_uv_tracking, s_fault_tracking;
static UINT32 s_key_since, s_idle_since, s_rtc_since, s_uv_since, s_fault_since;

static UINT8 Power_ChargerActive(void)
{
    return (UINT8)(GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN) == Bit_SET);
}

static UINT8 Power_KeyPressed(void)
{
    return (UINT8)(MCUI_ENI_DI1 == 0);
}

BMS_MODE Power_Mode(void)
{
    return s_mode;
}

UINT8 Power_MosBlocked(void)
{
    return (UINT8)(s_product_off || s_mode == BMS_STOP);
}

void Power_RecordWake(UINT8 event)
{
    s_wake_events |= event;
}

UINT8 Power_WakePending(void)
{
    return (UINT8)(s_wake_events != 0U);
}

static UINT8 Power_TakeWake(void)
{
    UINT8 events;
    UINT32 primask = __get_PRIMASK();
    __disable_irq();
    events = s_wake_events;
    s_wake_events = 0U;
    if (primask == 0U)
        __enable_irq();
    return events;
}

void Power_RecordActivity(void)
{
    s_idle_since = SysTime_Get10msTickCount();
}

void Power_InitRtc(void)
{
#if PROJECT_CFG_RTC_ENABLE
    s_rtc_ready = Init_RTC();
#endif
}

void Power_RequestStop(void)
{
    s_manual_stop = 1U;
}

/* DR1 belongs to RTC. DR2/3 mark protective reset, DR4/5 mark unsaved SOC. */
#define POWER_SOC_SAVE_FAILED ((UINT16)0x5346U)

static void Power_WriteBackupPair(UINT16 reg, UINT16 value)
{
    BKP_WriteBackupRegister(reg, value);
    BKP_WriteBackupRegister(reg + 4U, (UINT16)~value);
}

static UINT16 Power_ReadBackupPair(UINT16 reg)
{
    UINT16 value = BKP_ReadBackupRegister(reg);
    return (UINT16)(value ^ BKP_ReadBackupRegister(reg + 4U)) == 0xFFFFU ?
        value : BOOT_FLAG_RESET_VALUE;
}

UINT16 BootFlag_Read(void)
{
    UINT16 flag;
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
    PWR_BackupAccessCmd(ENABLE);
    flag = Power_ReadBackupPair(BKP_DR2);
    switch (flag)
    {
    case FLASH_NORMAL_SLEEP_VALUE:
    case FLASH_HICCUP_SLEEP_VALUE:
    case FLASH_DEEP_SLEEP_VALUE:
    case FLASH_SLEEP_CHARGER_WAKE_VALUE:
    case FLASH_UNDERVOLTAGE_SLEEP_VALUE:
        return flag;
    default:
        return BOOT_FLAG_RESET_VALUE;
    }
}

static UINT8 Power_OffWakeConfirmed(void)
{
    UINT8 held;
    if (Power_ChargerActive())
        return 1U;
    if (!Power_KeyPressed())
    {
        s_key_state = KEY_READY;
        return 0U;
    }
    if (s_key_state == KEY_WAIT_RELEASE)
        return 0U;
    for (held = 0U; held < KEY_WAKE_STEPS; ++held)
    {
        __delay_ms(10U); /* The RUN timer is stopped during qualification. */
        Feed_IWatchDog;
        if (Power_ChargerActive())
            return 1U;
        if (!Power_KeyPressed())
        {
            s_key_state = KEY_READY;
            return 0U;
        }
    }
    return 1U;
}

void Power_WaitForStopWake(UINT16 flag)
{
    UINT8 soc_save_failed = (UINT8)(Power_ReadBackupPair(BKP_DR4) == POWER_SOC_SAVE_FAILED);
    if (soc_save_failed)
        StorageFlash_ReportSocFailure();
    if (flag != FLASH_DEEP_SLEEP_VALUE && flag != FLASH_UNDERVOLTAGE_SLEEP_VALUE)
        return;

    s_mode = BMS_STOP;
    /* An already-accounted UV must not erase newly charged capacity. */
    s_uv_zeroed = (UINT8)(flag == FLASH_UNDERVOLTAGE_SLEEP_VALUE && !soc_save_failed);
    IOstatus_DeepMode();
    LowPower_DisableWakeupExti();
    (void)RTC_DisableStopWakeup();
    s_key_state = Power_KeyPressed() ? KEY_WAIT_RELEASE : KEY_READY;
    Board_ArmStopWake(0U);
    for (;;)
    {
        (void)Power_TakeWake();
        if (Power_OffWakeConfirmed())
            break;
        /* This boot path runs before starting the application IWDG. */
        Sys_StopMode();
    }
    LowPower_DisableWakeupExti();
    Power_WriteBackupPair(BKP_DR2, Power_ChargerActive() ?
        FLASH_SLEEP_CHARGER_WAKE_VALUE : BOOT_FLAG_RESET_VALUE);
    s_key_state = Power_KeyPressed() ? KEY_WAIT_RELEASE : KEY_READY;
    s_mode = BMS_RUN;
}

void Power_ObserveUv(UINT8 status_valid, UINT8 sample_valid)
{
    UINT16 min_mv = g_stCellInfoReport.u16VCellMin;
    if (status_valid && !SH367309_Reg_Store.REG_BSTATUS1.bits.UV)
        s_uv_zeroed = 0U;
    if (!status_valid || !sample_valid || !SH367309_Reg_Store.REG_BSTATUS1.bits.UV)
    {
        s_uv_tracking = 0U;
        return;
    }
    if (s_uv_tracking || (!s_uv_zeroed && (min_mv == 0U || min_mv >
        (UINT32)AFE_Parameters_RS485_Struction.u16VcellUvp.curValue + POWER_UV_MARGIN_MV)))
        return;

    s_uv_since = SysTime_Get10msTickCount();
    s_uv_tracking = 1U;
    if (!s_uv_zeroed)
    {
        SOC_NotifyOverdischarge();
        s_uv_zeroed = 1U;
    }
}

static void Power_CommitStop(UINT8 uv)
{
    UINT8 conf;
    close_ctlc();
    (void)Fault_ApplyMosPermits(0U, 0U);
    /* Avoid saving repeatedly when an unpowered AFE cannot enter sleep. */
    if (MTPRead(MTP_CONF, 1U, &conf) && !(conf & 0x70U))
    {
        LogRecord_AppendSleep();
        Power_WriteBackupPair(BKP_DR4,
            StorageFlash_SaveRuntime() ? 0U : POWER_SOC_SAVE_FAILED);
        if (AFE_Sleep())
        {
            Power_WriteBackupPair(BKP_DR2,
                uv ? FLASH_UNDERVOLTAGE_SLEEP_VALUE : FLASH_DEEP_SLEEP_VALUE);
            s_mode = BMS_STOP;
            MCU_RESET();
            return;
        }
    }
    SystemError_SetActive(ERROR_AFE1, 1U);
    s_manual_stop = 0U;
    s_idle_since = s_fault_since = s_uv_since = SysTime_Get10msTickCount();
}

static void Power_UpdateSwitch(UINT32 now)
{
    UINT8 pressed = Power_KeyPressed();
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
    UINT8 request = (UINT8)(!pressed && !Power_ChargerActive());
#else
    UINT8 request = pressed;
#endif
    if (s_product_off)
    {
        if (Power_OffWakeConfirmed())
        {
            s_product_off = 0U;
            s_key_state = Power_KeyPressed() ? KEY_WAIT_RELEASE : KEY_READY;
            Power_RecordActivity();
        }
        return;
    }
    if (!request)
        s_key_state = KEY_READY;
    else if (s_key_state == KEY_READY)
    {
        s_key_state = KEY_TIMING;
        s_key_since = now;
    }
    else if (s_key_state == KEY_TIMING && now - s_key_since >= KEY_SLEEP_TICKS)
    {
        s_key_state = pressed ? KEY_WAIT_RELEASE : KEY_READY;
        s_product_off = 1U;
        close_ctlc();
        (void)Fault_ApplyMosPermits(0U, 0U);
    }
}

static void Power_RtcStep(void)
{
    UINT8 events = 0U;
    UINT8 was_off = s_product_off;
    UINT8 alarm_ok = RTC_ArmStopWakeup(s_product_off ? POWER_OFF_RTC_SECONDS : POWER_RTC_SECONDS);
    if (alarm_ok)
    {
        Board_ReleaseAfeBus();
        MCUO_DEBUG_LED1 = 1;
        Feed_IWatchDog;
        if (!Power_ChargerActive() && (s_product_off || !Power_KeyPressed()))
            Sys_StopMode();
        else if (!s_product_off && Power_KeyPressed())
            events = POWER_WAKE_KEY;
        Feed_IWatchDog;
        MCUO_DEBUG_LED1 = 0;
        events |= Power_TakeWake();
        if (s_product_off)
        {
            if (Power_OffWakeConfirmed())
                s_product_off = 0U;
            else if (AFE_RtcNeedsRun(0U) == 0U && (events || RTC_IsStopWakeup()))
                return;
        }
        else if (!(events & POWER_WAKE_RS485) &&
                 (!(events & POWER_WAKE_KEY) || !Power_KeyPressed()) &&
                 !Power_ChargerActive() && AFE_RtcNeedsRun(1U) == 0U &&
                 (events || RTC_IsStopWakeup()))
            return;
    }
    else
        s_rtc_ready = 0U; /* Keep diagnostics live if the alarm cannot be armed. */

    if (RTC_DisableStopWakeup())
        LogRecord_AddElapsedSeconds(RTC_GetCounter() - s_rtc_since);
    LowPower_DisableWakeupExti();
    (void)Power_TakeWake();
    InitRunAfterStopWakeup();
    s_mode = BMS_RUN;
    Power_RecordActivity();
    s_key_state = Power_KeyPressed() ? KEY_WAIT_RELEASE : KEY_READY;
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_PUSHBUTTON
    if (!was_off && (events & POWER_WAKE_KEY) && Power_KeyPressed() &&
        !Power_ChargerActive())
    {
        s_key_state = KEY_TIMING;
        s_key_since = s_idle_since;
    }
#endif
    (void)was_off;
}

void Power_Run(UINT8 core_initialized)
{
    UINT32 now;
    UINT8 fault, active, uv_stop, measurements_ready;

    if (s_mode == BMS_RTC)
    {
        Power_RtcStep();
        return;
    }
    if (!core_initialized || s_mode == BMS_STOP)
        return;

    now = SysTime_Get10msTickCount();
    fault = (UINT8)(SystemError_IsActive(ERROR_STATUS_AFE1) || AFE_HasDataFault() ||
        SystemError_IsActive(ERROR_STATUS_EEPROM_STORE) ||
        SystemError_IsActive(ERROR_STATUS_EEPROM_COM) ||
        SystemError_IsActive(ERROR_STATUS_TEMP_BREAK));
    if (!fault)
        s_fault_tracking = 0U;
    else if (!s_fault_tracking)
    {
        s_fault_since = now;
        s_fault_tracking = 1U;
    }

    uv_stop = (UINT8)(s_uv_tracking && now - s_uv_since >= POWER_UV_STOP_TICKS &&
        AFE_RunSampleOk() && !Power_ChargerActive() &&
        g_stCellInfoReport.u16Ichg < POWER_ACTIVITY_A10);
    if (Sci_IsAnyPortBusy() || u8FlashUpdateFlag || StorageFlash_ConfigRestartPending())
    {
        s_idle_since = now;
        return;
    }
    if (s_manual_stop || uv_stop ||
        (s_fault_tracking && now - s_fault_since >= POWER_FAULT_STOP_TICKS))
    {
        Power_CommitStop((UINT8)(s_uv_zeroed && s_uv_tracking));
        return;
    }

    Power_UpdateSwitch(now);
    measurements_ready = (UINT8)(!fault && AFE_RunReady() && AFE_RunSampleOk());
    active = (UINT8)(!measurements_ready ||
        g_stCellInfoReport.unMdlFault_Second.all || g_stCellInfoReport.unMdlFault_Third.all ||
        SH367309_Reg_Store.REG_BSTATUS1.all || SOC_HasPendingFull() ||
        g_stCellInfoReport.u16Ichg >= POWER_ACTIVITY_A10 ||
        g_stCellInfoReport.u16IDischg >= POWER_ACTIVITY_A10 ||
        Power_ChargerActive() || Power_KeyPressed() || s_key_state == KEY_TIMING);
    if (active)
        s_idle_since = now;
    if (!s_rtc_ready || !measurements_ready)
        return;
    if (s_product_off ? (Power_ChargerActive() || SH367309_Reg_Store.REG_BSTATUS1.all) :
        now - s_idle_since < POWER_IDLE_TICKS)
        return;

    s_rtc_since = RTC_GetCounter();
    s_mode = BMS_RTC;
    (void)Power_TakeWake();
    LowPower_DisableWakeupExti();
    IOstatus_RTCMode();
    AFE_PauseRunSampling();
    Board_ArmStopWake((UINT8)!s_product_off);
}
