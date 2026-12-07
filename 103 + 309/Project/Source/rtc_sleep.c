#include "main.h"
#include "rtc_sleep_port.h"
#include "LowPowerSleep.h"

#ifdef TERNARYLI
#define FORCE_LOW_MV 2750U
#else
#define FORCE_LOW_MV 2650U
#endif
#define FORCE_LOW_SECONDS 60U
#define UV_SLEEP_SECONDS 180U
#define STORAGE_FAIL_SLEEP_SECONDS 300U

volatile enum irqWakeup g_irq_t = NO_IRQ;
volatile struct LOW_POWER_RTC_STATUS g_stLowPowerRtcStatus = { NO_SLEEP };
volatile struct LOW_POWER_BLOCK_DEBUG g_stLowPowerBlockDebug;
static UINT16 uv_seconds;
static UINT16 store_error_seconds;

static bool charger_present(void)
{
    return GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN) == Bit_SET;
}

static bool has_fault(void)
{
    return AFE_PARAM_WRITE_Flag != 0 ||
           !s_system_status.bits.b1Status_AFE1 ||
           Protection_HasTrip() ||
           SH367309_Reg_Store.REG_BSTATUS1.bits.SC;
}

uint32_t LP_GetBlockReason(void)
{
    uint32_t reason = 0U;
    INT32 ma = AfeCurrent_GetCurrent_mA();
    UINT8 comm = SleepDeal_GetExternalCommCounter();
    if (ma >= CURRENT_DEADBAND_MA || charger_present()) reason |= LP_BLOCK_CHARGE;
    if (ma <= -(INT32)CURRENT_DEADBAND_MA) reason |= LP_BLOCK_DISCHARGE;
    if (Sci_IsAnyPortBusy() || Can_IsBusy()) reason |= LP_BLOCK_COMM;
    if (StorageFlash_IsBusy()) reason |= LP_BLOCK_FLASH_BUSY;
    if (AppUpgrade_IsPending()) reason |= LP_BLOCK_UPGRADE;
    if (has_fault()) reason |= LP_BLOCK_FAULT;
    if (comm != g_stLowPowerRtcStatus.comm) {
        g_stLowPowerRtcStatus.comm = comm;
        reason |= LP_BLOCK_EXT_COMM;
    }
    return reason;
}

static void publish_block(uint32_t reason)
{
    g_stLowPowerRtcStatus.block = reason;
    g_stLowPowerRtcStatus.idleMax = sys_time.time_enter_rtc;
    g_stLowPowerBlockDebug.charge_current = (reason & LP_BLOCK_CHARGE) != 0U;
    g_stLowPowerBlockDebug.discharge_current = (reason & LP_BLOCK_DISCHARGE) != 0U;
    g_stLowPowerBlockDebug.comm_busy = (reason & LP_BLOCK_COMM) != 0U;
    g_stLowPowerBlockDebug.key_active = (reason & LP_BLOCK_KEY) != 0U;
    g_stLowPowerBlockDebug.external_comm = (reason & LP_BLOCK_EXT_COMM) != 0U;
    g_stLowPowerBlockDebug.flash_busy = (reason & LP_BLOCK_FLASH_BUSY) != 0U;
    g_stLowPowerBlockDebug.upgrade = (reason & LP_BLOCK_UPGRADE) != 0U;
    g_stLowPowerBlockDebug.fault = (reason & LP_BLOCK_FAULT) != 0U;
}

void LowPower_Request(enum _SLEEP_MODE mode)
{
    if (mode == NORMAL_MODE) mode = DEEP_MODE;
    if (mode == NO_SLEEP || mode == HICCUP_MODE || mode == DEEP_MODE)
        g_stLowPowerRtcStatus.mode = mode;
}

static void reset_low_counters(void)
{
    uv_seconds = 0U;
    g_stLowPowerRtcStatus.force = 0U;
    g_stLowPowerRtcStatus.vlow = 0U;
    store_error_seconds = 0U;
}

/* Low voltage timers run only in RUN, with a valid sample and no current. */
static bool low_voltage_pending(void)
{
    UINT16 mv = g_stCellInfoReport.u16VCellMin;
    if (!s_system_status.bits.b1Status_AFE1 || AFE_PARAM_WRITE_Flag) {
        reset_low_counters();
        return false;
    }
    if (g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp ||
        g_stCellInfoReport.unMdlFault_Third.bits.b1BatUvp) {
        g_stLowPowerRtcStatus.force = 0U;
        g_stLowPowerRtcStatus.vlow = 0U;
        if (++uv_seconds >= UV_SLEEP_SECONDS) LowPower_Request(DEEP_MODE);
        return true;
    }
    uv_seconds = 0U;
    if (mv <= FORCE_LOW_MV) {
        g_stLowPowerRtcStatus.vlow = 0U;
        if (++g_stLowPowerRtcStatus.force >= FORCE_LOW_SECONDS)
            LowPower_Request(DEEP_MODE);
        return true;
    }
    g_stLowPowerRtcStatus.force = 0U;
    if (mv <= OtherElement.u16Sleep_Vlow) {
        if (++g_stLowPowerRtcStatus.vlow >= (UINT32)OtherElement.u16Sleep_TimeVlow * 60U)
            LowPower_Request(DEEP_MODE);
        return true;
    }
    g_stLowPowerRtcStatus.vlow = 0U;
    return false;
}

static void rtc_idle(void)
{
    enum irqWakeup source;
    if (!AFE_SetBalance(0U)) { LowPower_Request(NO_SLEEP); return; }
    g_stLowPowerRtcStatus.cycles = 0U;
    g_stLowPowerRtcStatus.sleep = 0U;
    g_irq_t = NO_IRQ;
    LowPowerSleep_SaveCoreState();
    IOstatus_RTCMode();
    LowPower_ClearWakeupPending();
    InitWakeUp_RTCMode();

    while (g_irq_t == NO_IRQ && !charger_present()) {
        RTC_ClearStopWakeup();
        RTC_WKTimeConfig();
        if (g_irq_t != NO_IRQ || charger_present()) break;
        RtcSleep_PortEnterStop();
        if (g_irq_t != NO_IRQ || !RTC_IsStopWakeup() || charger_present()) break;
        ++g_stLowPowerRtcStatus.cycles;
        g_stLowPowerRtcStatus.sleep += RTC_GetLastWakeupPeriodSeconds();
        initAFE1_IIC();
        if (!RtcSleep_PortUpdateRtcData() ||
            RtcSleep_PortHasCurrentWake(&source) ||
            RtcSleep_PortHasAfeWake(&source) ||
            g_stCellInfoReport.u16VCellMin <= OtherElement.u16Sleep_Vlow ||
            g_stCellInfoReport.u16VCellMin <= FORCE_LOW_MV)
            break;
        SOC_RtcElapsed(RTC_GetLastWakeupPeriodSeconds());
        g_stLowPowerRtcStatus.test_sample_voltage = g_stCellInfoReport.u16VCell[0];
    }
    g_stLowPowerRtcStatus.rtc = RTC_IsStopWakeup();
    RtcSleep_PortDisableStopWakeup();
    LowPower_Request(NO_SLEEP);
    RtcSleep_PortRestoreAfterStop();
    RTC_ClearStopWakeup();
    g_stLowPowerRtcStatus.last = g_stLowPowerRtcStatus.sleep;
    RtcSleep_PortAddRuntimeSeconds(g_stLowPowerRtcStatus.sleep);
    reset_low_counters();
    App_SOC(0U);
}

void rtc_sleep(void)
{
    uint32_t reason;
    bool low_pending;
    if (AppUpgrade_IsPending()) return;
    if (g_stLowPowerRtcStatus.mode == DEEP_MODE) {
        RtcSleep_PortCommitResetSleep(DEEP_MODE);
        return;
    }
    if (!RtcSleep_PortIsOneSecondTick()) return;
    reason = LP_GetBlockReason();
    publish_block(reason);
#ifdef _DI_SWITCH_SYS_ONOFF
    if (MCUI_ENI_DI1 != 0 && !(reason & (LP_BLOCK_CHARGE | LP_BLOCK_DISCHARGE |
          LP_BLOCK_COMM | LP_BLOCK_EXT_COMM | LP_BLOCK_FLASH_BUSY | LP_BLOCK_UPGRADE))) {
        LowPower_Request(DEEP_MODE);
        RtcSleep_PortCommitResetSleep(DEEP_MODE);
        return;
    }
#endif
    if (reason & (LP_BLOCK_CHARGE | LP_BLOCK_DISCHARGE)) {
        reset_low_counters();
        g_stLowPowerRtcStatus.idle = 0U;
        return;
    }
    low_pending = low_voltage_pending();
    if (s_system_status.bits.b1Status_AFE1 &&
        System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE)) {
        if (++store_error_seconds >= STORAGE_FAIL_SLEEP_SECONDS) LowPower_Request(DEEP_MODE);
        low_pending = true;
    } else store_error_seconds = 0U;
    if (g_stLowPowerRtcStatus.mode == DEEP_MODE) {
        RtcSleep_PortCommitResetSleep(DEEP_MODE);
        return;
    }
    if (low_pending || reason != 0U) {
        g_stLowPowerRtcStatus.idle = 0U;
        return;
    }
    if (++g_stLowPowerRtcStatus.idle >= sys_time.time_enter_rtc) {
        g_stLowPowerRtcStatus.idle = 0U;
        LowPower_Request(HICCUP_MODE);
        rtc_idle();
    }
}
