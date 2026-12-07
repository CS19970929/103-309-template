#include "main.h"

#ifdef TERNARYLI
#define FORCE_LOW_MV 2750U
#else
#define FORCE_LOW_MV 2650U
#endif
#define FORCE_LOW_SECONDS 60U
#define UV_SLEEP_SECONDS 180U
#define STORAGE_FAIL_SECONDS 300U
#define STOP_ACK_TICKS 50U

enum { BLOCK_CHG=1U, BLOCK_DSG=2U, BLOCK_COMM=4U, BLOCK_FLASH=8U, BLOCK_FAULT=16U };
enum { LOW_NONE, LOW_UV, LOW_FORCE, LOW_CONFIG };
volatile enum irqWakeup g_irq_t=NO_IRQ;
volatile PowerStatus g_power={BMS_RUN,0U,0U,0U,0U,0U};
static uint8_t low_kind, woke_from_stop, stop_requested;
static uint16_t storage_seconds;
static uint32_t stop_tick;
static uint8_t comm_count, seen_comm;

static bool charger_present(void)
{
    return GPIO_ReadInputDataBit(GPIO_CHG_IN,PIN_CHG_IN)==Bit_SET;
}

static void backup_access(void)
{
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR|RCC_APB1Periph_BKP,ENABLE);
    PWR_BackupAccessCmd(ENABLE);
}

static void boot_flag_write(uint16_t flag)
{
    backup_access();
    BKP_WriteBackupRegister(BKP_DR2,flag);
    BKP_WriteBackupRegister(BKP_DR3,(uint16_t)~flag);
}

void Power_Boot(void)
{
    uint16_t flag, inverse;
    backup_access();
    flag=BKP_ReadBackupRegister(BKP_DR2);
    inverse=BKP_ReadBackupRegister(BKP_DR3);
    if (flag==FLASH_DEEP_SLEEP_VALUE && (uint16_t)(flag^inverse)==0xFFFFU) {
        woke_from_stop=1U;
        g_power.mode=BMS_STOP;
        RTC_DisableStopWakeup();
        IOstatus_DeepMode();
        LowPower_ClearWakeupPending();
        g_irq_t=NO_IRQ;
        InitWakeUp_DeepMode();
        /* An already-held key is not a new wake event; wait for an edge. */
        while (!charger_present()) {
            if (g_irq_t==NO_IRQ) Sys_StopMode();
            if (g_irq_t!=NO_IRQ && MCUI_ENI_DI1==0) break;
            g_irq_t=NO_IRQ;
        }
        LowPower_DisableWakeupExti();
        RTC_RestoreRunInterrupts();
    }
    boot_flag_write(BOOT_FLAG_RESET_VALUE);
    g_power.mode=BMS_RUN;
    g_irq_t=NO_IRQ;
}

uint8_t Power_WokeFromStop(void) { return woke_from_stop; }
void Power_RecordComm(void) { ++comm_count; }

static void request_stop(uint8_t manual)
{
    if (!stop_requested) stop_tick=SysTime_Get10msTickCount();
    if (manual || !stop_requested) stop_requested=manual?2U:1U;
}

void Power_RequestStop(void) { request_stop(1U); }

static void enter_deep(void)
{
    uint8_t attempt;
    if (AppUpgrade_IsPending()) return;
    g_power.mode=BMS_STOP;
    Can_PrepareSleep();
    LogRecord_RequestSleep();
    /* Bounded best effort: each domain is independent. */
    for (attempt=0U;attempt<3U;++attempt) {
        if (SOC_SaveSnapshotBeforeSleep()) break;
        Feed_IWatchDog;
    }
    for (attempt=0U;attempt<3U;++attempt) {
        if (LogRecord_Flush()) break;
        Feed_IWatchDog;
    }
    AFE_Sleep();
    boot_flag_write(FLASH_DEEP_SLEEP_VALUE);
    MCU_RESET();
}

static uint32_t block_reason(void)
{
    uint32_t reason=0U;
    INT32 ma=AfeCurrent_GetCurrent_mA();
    if (ma>=CURRENT_DEADBAND_MA || charger_present()) reason|=BLOCK_CHG;
    if (ma<=-(INT32)CURRENT_DEADBAND_MA) reason|=BLOCK_DSG;
    if (Sci_IsAnyPortBusy() || Can_IsBusy() || comm_count!=seen_comm) reason|=BLOCK_COMM;
    seen_comm=comm_count;
    if (StorageFlash_IsBusy()) reason|=BLOCK_FLASH;
    if (AFE_PARAM_WRITE_Flag || !s_system_status.bits.b1Status_AFE1 ||
        Protection_HasTrip() || SH367309_Reg_Store.REG_BSTATUS1.bits.PF)
        reason|=BLOCK_FAULT;
    return reason;
}

static void low_reset(void)
{
    low_kind=LOW_NONE;
    g_power.low_seconds=0U;
}

static bool low_update(void)
{
    uint16_t mv=g_stCellInfoReport.u16VCellMin;
    uint8_t kind=LOW_NONE;
    uint32_t limit=0U;
    if (s_system_status.bits.b1Status_AFE1) {
        /* An actual zero/very low sample is a sleep reason, not a SOC anchor. */
        if (mv<500U) { kind=LOW_FORCE; limit=1U; }
        else if (g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp ||
                 g_stCellInfoReport.unMdlFault_Third.bits.b1BatUvp) {
            kind=LOW_UV; limit=UV_SLEEP_SECONDS;
        } else if (mv<=FORCE_LOW_MV) { kind=LOW_FORCE; limit=FORCE_LOW_SECONDS; }
        else if (mv<=OtherElement.u16Sleep_Vlow) {
            kind=LOW_CONFIG; limit=(uint32_t)OtherElement.u16Sleep_TimeVlow*60U;
        }
    }
    if (kind!=low_kind) { g_power.low_seconds=0U; low_kind=kind; }
    if (kind==LOW_NONE) { low_reset(); return false; }
    if (g_power.low_seconds<limit) ++g_power.low_seconds;
    if (g_power.low_seconds>=limit) request_stop(0U);
    return true;
}

static void enter_rtc(void)
{
    uint32_t seconds;
    if (!AFE_SetBalance(0U)) return;
    g_power.mode=BMS_RTC;
    g_power.rtc_cycles=0U;
    g_power.rtc_seconds=0U;
    g_irq_t=NO_IRQ;
    Protection_Interrupt();
    SOC_RtcElapsed(0U);
    Can_PrepareSleep();
    IOstatus_RTCMode();
    LowPower_ClearWakeupPending();
    InitWakeUp_RTCMode();
    while (g_irq_t==NO_IRQ && !charger_present()) {
        RTC_ClearStopWakeup();
        RTC_WKTimeConfig();
        if (g_irq_t!=NO_IRQ || charger_present()) break;
        Feed_IWatchDog;
        Sys_StopMode();
        Feed_IWatchDog;
        if (g_irq_t!=NO_IRQ || !RTC_IsStopWakeup() || charger_present()) break;
        seconds=RTC_GetLastWakeupPeriodSeconds();
        ++g_power.rtc_cycles;
        g_power.rtc_seconds+=seconds;
        initAFE1_IIC();
        if (!Measure_Update() || AfeCurrent_GetCurrent_mA()!=0 ||
            Protection_RtcWake() || SH367309_Reg_Store.REG_BSTATUS1.bits.PF ||
            g_stCellInfoReport.u16VCellMin<=OtherElement.u16Sleep_Vlow ||
            g_stCellInfoReport.u16VCellMin<=FORCE_LOW_MV) break;
        SOC_RtcElapsed(seconds);
    }
    LowPower_DisableWakeupExti();
    RTC_DisableStopWakeup();
    g_power.mode=BMS_RUN;
    InitRunAfterStopWakeup();
    RTC_ClearStopWakeup();
    g_irq_t=NO_IRQ;
    LogRecord_AddSeconds(g_power.rtc_seconds);
    low_reset();
}

void Power_Process(void)
{
    bool low;
    uint32_t reason;
    if (AppUpgrade_IsPending()) return;
    /* A manual/automatic request gets a bounded ACK window; never blocks IAP. */
    if (stop_requested) {
        INT32 ma=AfeCurrent_GetCurrent_mA();
        if (stop_requested==1U && (charger_present() ||
            ma>=CURRENT_DEADBAND_MA || ma<=-(INT32)CURRENT_DEADBAND_MA)) {
            stop_requested=0U;
            low_reset(); storage_seconds=0U; g_power.idle_seconds=0U;
            return;
        }
        if ((!Sci_IsAnyPortBusy() && !Can_IsBusy()) ||
            (uint32_t)(SysTime_Get10msTickCount()-stop_tick)>=STOP_ACK_TICKS)
            enter_deep();
        return;
    }
    if (!g_st_SysTimeFlag.bits.b1Sys1000msFlag) return;
    reason=block_reason();
    g_power.block=reason;
    if (reason&(BLOCK_CHG|BLOCK_DSG)) {
        low_reset(); storage_seconds=0U; g_power.idle_seconds=0U; return;
    }
    low=low_update();
    if (System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE)) {
        if (storage_seconds<STORAGE_FAIL_SECONDS) ++storage_seconds;
        if (storage_seconds>=STORAGE_FAIL_SECONDS) request_stop(0U);
        low=true;
    } else storage_seconds=0U;
#ifdef _DI_SWITCH_SYS_ONOFF
    if (MCUI_ENI_DI1!=0 && !(reason&(BLOCK_COMM|BLOCK_FLASH))) request_stop(0U);
#endif
    if (stop_requested || low || reason) { g_power.idle_seconds=0U; return; }
    if (++g_power.idle_seconds>=sys_time.time_enter_rtc) {
        g_power.idle_seconds=0U;
        enter_rtc();
    }
}
