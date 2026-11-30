/* Power policy and AFE RTC probe are production C. Only hardware is replaced. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef int32_t INT32;
#include "conf/Project_Config.h"
#include "Power.h"
#include "Flash.h"

#define RCC_APB1Periph_PWR 1U
#define RCC_APB1Periph_BKP 2U
#define ENABLE 1U
#define GPIO_CHG_IN 0U
#define PIN_CHG_IN 1U
#define Bit_SET 1U
#define BKP_DR2 8U
#define BKP_DR4 16U
#define MTP_CONF 0x40U
#define MTP_BSTATUS1 0x43U
#define ERROR_AFE1 0
#define ERROR_STATUS_AFE1 ERROR_AFE1
#define ERROR_STATUS_EEPROM_STORE 1
#define ERROR_STATUS_EEPROM_COM 2
#define ERROR_STATUS_TEMP_BREAK 3

static UINT32 tick, rtc_counter, saved_elapsed_s, irq_mask;
static UINT16 backup[12];
static UINT8 charger, key, rtc_init_ok, rtc_alarm_ok, rtc_event, key_bounce;
static UINT8 runtime_ready, runtime_valid, data_fault, pending_restart, power_status[3], bus_ok, sleep_ok;
static UINT8 busy, u8FlashUpdateFlag, next_events, comm_wake, ct, adc_on, current_wake, afe_sample_result;
#define AFE_SAMPLE_OK 0U
static UINT8 MCUI_ENI_DI1, MCUO_DEBUG_LED1, errors[4], pending_full, snapshot_ok;
static UINT8 deep_wait, deep_key_script;
static unsigned arms, stops, restores, watchdog, delays, resets, saves, logs, reported, zeroes;
static unsigned reads, current_reads, current_publications, stage;
static UINT32 period;
static struct {
    UINT16 u16VCellMin, u16Ichg, u16IDischg;
    union { UINT16 all; } unMdlFault_Second,unMdlFault_Third;
} g_stCellInfoReport;
static struct {
    union { UINT8 all; struct { UINT8 ov:1, UV:1; } bits; } REG_BSTATUS1;
} SH367309_Reg_Store;
static struct { struct { UINT16 curValue; } u16VcellUvp; } AFE_Parameters_RS485_Struction;

#define Feed_IWatchDog (++watchdog)
static UINT32 SysTime_Get10msTickCount(void) { return tick; }
static UINT32 __get_PRIMASK(void) { return irq_mask; }
static void __disable_irq(void) { irq_mask=1U; }
static void __enable_irq(void) { irq_mask=0U; }
static void RCC_APB1PeriphClockCmd(unsigned clocks,unsigned enabled) {}
static void PWR_BackupAccessCmd(unsigned enabled) {}
static void BKP_WriteBackupRegister(UINT16 reg, UINT16 value) { backup[reg/4U]=value; }
static UINT16 BKP_ReadBackupRegister(UINT16 reg) { return backup[reg/4U]; }
static UINT8 GPIO_ReadInputDataBit(unsigned port,unsigned pin) { return charger; }
static void set_key(UINT8 pressed) { key=pressed; MCUI_ENI_DI1=(UINT8)!key; }
static void __delay_ms(UINT16 ms) {
    assert(ms==10U);
    ++delays;
    if (key_bounce) set_key(0U);
}
static UINT8 Init_RTC(void) { return rtc_init_ok; }
static UINT32 RTC_GetCounter(void) { return rtc_counter; }
static UINT8 RTC_ArmStopWakeup(UINT32 seconds) {
    ++arms;
    assert(!adc_on);
    period=seconds;
    return rtc_alarm_ok;
}
static UINT8 RTC_DisableStopWakeup(void) { rtc_event=0U; return 1U; }
static UINT8 RTC_IsStopWakeup(void) { return rtc_event; }
static void Board_ReleaseAfeBus(void) { assert(!adc_on); }
static void IOstatus_RTCMode(void) { assert(!Power_MosBlocked() || !ct); adc_on=0U; }
static void IOstatus_DeepMode(void) { adc_on=ct=0U; }
static void LowPower_DisableWakeupExti(void) { comm_wake=0U; }
static void Board_ArmStopWake(UINT8 communication) { comm_wake=communication; }
static void Sys_StopMode(void) {
    assert(!adc_on);
    ++stops;
    if (deep_wait)
    {
        assert(!comm_wake && !arms && BootFlag_Read()==FLASH_UNDERVOLTAGE_SLEEP_VALUE);
        assert(stops <= 3U);
        if (deep_key_script) {
            if (stops==2U) set_key(0U);
            if (stops==3U) { set_key(1U); Power_RecordWake(POWER_WAKE_KEY); }
        } else {
            if (stops==1U) Power_RecordWake(POWER_WAKE_RS485); /* Invalid in STOP. */
            if (stops==2U) charger=1U;
        }
    }
    else
    {
        if (rtc_event) rtc_counter+=period;
        Power_RecordWake(next_events);
    }
}
static void InitRunAfterStopWakeup(void) { ++restores; adc_on=1U; tick=0U; }
static void AFE_PauseRunSampling(void) { assert(!adc_on); runtime_valid=0U; }
static UINT8 AFE_RunReady(void) { return runtime_ready; }
static UINT8 AFE_RunSampleOk(void) { return runtime_valid; }
static UINT8 AFE_HasDataFault(void) { return data_fault; }
static UINT8 Sci_IsAnyPortBusy(void) { return busy; }
static UINT8 StorageFlash_ConfigRestartPending(void) { return pending_restart; }
static UINT8 SOC_HasPendingFull(void) { return pending_full; }
static void SOC_NotifyOverdischarge(void) { ++zeroes; }
static UINT8 SystemError_IsActive(unsigned code) { return errors[code]; }
static void SystemError_SetActive(unsigned code, UINT8 active) { errors[code]=active; }
static void close_ctlc(void) { ct=0U; }
static UINT8 Fault_ApplyMosPermits(UINT8 charge, UINT8 discharge) {
    assert(!charge && !discharge && !ct);
    if (stage==0U) stage=1U;
    return 1U;
}
static void LogRecord_AppendSleep(void) { assert(!ct && stage==1U); ++logs; stage=2U; }
static void LogRecord_AddElapsedSeconds(UINT32 seconds) { saved_elapsed_s+=seconds; }
UINT8 StorageFlash_SaveRuntime(void) { assert(!ct && stage==2U); ++saves; stage=3U; return snapshot_ok; }
void StorageFlash_ReportSocFailure(void) { ++reported; }
static UINT8 AFE_Sleep(void) { assert(!ct && stage==3U); stage=4U; return sleep_ok; }
static void MCU_RESET(void) { assert(!ct && stage==4U && Power_Mode()==BMS_STOP); ++resets; }
static void initAFE1_IIC(void) { assert(!adc_on); }
static UINT8 MTPRead(UINT8 addr, UINT8 len, UINT8 *buffer) {
    ++reads;
    if (!bus_ok) return 0;
    if (addr==MTP_CONF) { assert(len==1U); *buffer=0x08U; }
    else { assert(!adc_on && addr==MTP_BSTATUS1 && len==3U); memcpy(buffer,power_status,3); }
    return 1U;
}
static UINT8 UpdateVoltageFromBqMaximo(void) {
    ++current_reads; assert(!adc_on);
    return afe_sample_result;
}
static void DataLoad_Current(void) {
    ++current_publications; assert(!adc_on);
    g_stCellInfoReport.u16Ichg=(UINT16)(current_wake==1U ? 2U : 0U);
    g_stCellInfoReport.u16IDischg=(UINT16)(current_wake==2U ? 2U : 0U);
}
/* AFE_WAKE_SOURCE */
/* POWER_SOURCE */

static void reset_case(void)
{
    s_mode=BMS_RUN;
    s_wake_events=s_product_off=s_manual_stop=s_key_state=0U;
    s_uv_zeroed=s_uv_tracking=s_fault_tracking=0U;
    s_key_since=s_idle_since=s_rtc_since=s_uv_since=s_fault_since=0U;
    memset(backup,0,sizeof(backup));
    memset(errors,0,sizeof(errors));
    memset(power_status,0,sizeof(power_status));
    memset(&g_stCellInfoReport,0,sizeof(g_stCellInfoReport));
    SH367309_Reg_Store.REG_BSTATUS1.all=0U;
    AFE_Parameters_RS485_Struction.u16VcellUvp.curValue=3000U;
    tick=saved_elapsed_s=rtc_counter=irq_mask=0U;
    arms=stops=restores=watchdog=delays=resets=saves=logs=reported=zeroes=reads=current_reads=current_publications=stage=0U;
    rtc_init_ok=rtc_alarm_ok=runtime_ready=runtime_valid=ct=adc_on=bus_ok=sleep_ok=snapshot_ok=1U;
    charger=key_bounce=busy=u8FlashUpdateFlag=next_events=comm_wake=current_wake=0U;
    data_fault=pending_restart=pending_full=deep_wait=deep_key_script=afe_sample_result=0U;
    rtc_event=1U;
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
    set_key(1U); /* A closed maintained switch holds RUN. */
#else
    set_key(0U);
#endif
    Power_InitRtc();
}

static void enter_rtc_for_probe(void)
{
    /* Directly enter the already-qualified idle state for both switch builds. */
    set_key(0U);
    adc_on=0U;
    s_mode=BMS_RTC;
}

static void test_rtc(void)
{
    unsigned i;
    reset_case();
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_PUSHBUTTON
    tick=100U;
    Power_RecordActivity();
    tick+=POWER_IDLE_TICKS-1U; Power_Run(1U);
    assert(Power_Mode()==BMS_RUN);
    ++tick; Power_Run(1U);
    assert(Power_Mode()==BMS_RTC && comm_wake && !adc_on && ct);
#else
    tick=POWER_IDLE_TICKS; Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && !arms);
    enter_rtc_for_probe();
#endif
    for (i=0;i<100U;++i) Power_Run(1U);
    assert(Power_Mode()==BMS_RTC && period==3U && stops==100U && !adc_on && !saves);
    next_events=POWER_WAKE_RS485|POWER_WAKE_KEY;
    Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && adc_on && ct && !saves && !zeroes && !comm_wake);
    assert(saved_elapsed_s==303U && arms==101U && restores==1U && !Power_WakePending());

    for (i=1;i<=2;++i) {
        reset_case(); enter_rtc_for_probe(); current_wake=(UINT8)i;
        Power_Run(1U); assert(Power_Mode()==BMS_RUN && restores==1U);
    }
    reset_case(); enter_rtc_for_probe(); power_status[0]=2U;
    Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && !zeroes && !saves && !s_uv_tracking && !current_reads);
    reset_case(); enter_rtc_for_probe(); bus_ok=0U;
    Power_Run(1U); assert(Power_Mode()==BMS_RUN && !current_reads && !saves);
    reset_case(); enter_rtc_for_probe(); afe_sample_result=3U;
    Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && current_reads==1U && !current_publications && !zeroes && !saves);
    reset_case(); enter_rtc_for_probe(); charger=1U;
    Power_Run(1U); assert(Power_Mode()==BMS_RUN && !stops && !reads);
    reset_case(); enter_rtc_for_probe(); rtc_alarm_ok=0U;
    Power_Run(1U); assert(Power_Mode()==BMS_RUN && !stops && !s_rtc_ready && ct);
    assert(!saves && !zeroes);
    puts("PASS RTC: idle, repeated alarm, charge/discharge, PB12/key, UV/AFE fault and alarm failure; no RUN business or save");
}

static void test_switch(void)
{
    reset_case();
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
    set_key(0U);
#else
    set_key(1U);
#endif
    tick=UINT32_MAX-10U; Power_Run(1U);
    tick+=KEY_SLEEP_TICKS-1U; Power_Run(1U); assert(!Power_MosBlocked() && ct);
    ++tick; Power_Run(1U);
    assert(Power_MosBlocked() && !ct && Power_Mode()==BMS_RTC && !comm_wake);
    next_events=POWER_WAKE_RS485; Power_Run(1U);
    assert(Power_Mode()==BMS_RTC && period==10U && !delays && !saves);
    set_key(0U); next_events=POWER_WAKE_KEY; Power_Run(1U);
    assert(Power_Mode()==BMS_RTC && !delays);
    key_bounce=1U; set_key(1U); Power_Run(1U);
    assert(Power_Mode()==BMS_RTC && delays==1U);
    key_bounce=0U; set_key(1U); Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && !Power_MosBlocked() && !ct && delays==KEY_WAKE_STEPS+1U);
    tick=400U; Power_Run(1U); assert(!Power_MosBlocked()); /* Held wake does not re-toggle. */

    reset_case(); enter_rtc_for_probe(); s_product_off=1U; ct=0U; charger=1U;
    Power_Run(1U); assert(Power_Mode()==BMS_RUN && !Power_MosBlocked() && !ct);
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_PUSHBUTTON
    reset_case(); enter_rtc_for_probe(); set_key(1U);
    Power_Run(1U);
    assert(Power_Mode()==BMS_RUN && !delays && s_key_state==KEY_TIMING && ct);
    runtime_valid=1U; tick=KEY_SLEEP_TICKS;
    Power_Run(1U); assert(Power_MosBlocked() && !ct);
#else
    set_key(0U); Power_Run(1U); assert(!Power_MosBlocked());
    charger=0U; runtime_valid=1U; Power_Run(1U); tick+=KEY_SLEEP_TICKS; Power_Run(1U);
    assert(Power_MosBlocked());
#endif
    assert(!saves && !resets);
    puts("PASS product switch: debounced off, release and qualified press, charger wake, no Flash writes, no spurious CTL release");
}

static void uv_sample(UINT8 active, UINT8 valid, UINT16 minimum)
{
    SH367309_Reg_Store.REG_BSTATUS1.bits.UV=active;
    g_stCellInfoReport.u16VCellMin=minimum;
    Power_ObserveUv(1U,valid);
}

static void test_stop_policy(void)
{
    reset_case(); s_rtc_ready=0U;
    uv_sample(0U,1U,2300U); tick=30U*24U*360000U; Power_Run(1U);
    assert(!resets && !zeroes); /* Low voltage alone and long idle are insufficient. */
    uv_sample(1U,0U,2900U); Power_Run(1U);
    assert(!s_uv_tracking && !zeroes);
    uv_sample(1U,1U,3300U); Power_Run(1U);
    assert(!s_uv_tracking && !zeroes);
    uv_sample(1U,1U,2990U); assert(zeroes==1U);
    tick+=10000U; uv_sample(1U,1U,2990U); assert(zeroes==1U);
    uv_sample(1U,0U,2990U); assert(!s_uv_tracking && zeroes==1U);
    tick+=8001U; uv_sample(1U,1U,3030U); Power_Run(1U);
    assert(!resets && s_uv_tracking && zeroes==1U);
    uv_sample(0U,1U,3300U); tick+=8001U; Power_Run(1U);
    assert(!s_uv_tracking && !resets);
    tick=UINT32_MAX-4000U; uv_sample(1U,1U,2990U); assert(zeroes==2U);
    tick+=17999U; Power_Run(1U); assert(!resets && ct);
    ++tick; busy=1U; Power_Run(1U); assert(!resets);
    busy=0U; charger=1U; Power_Run(1U); assert(!resets);
    charger=0U; snapshot_ok=0U; Power_Run(1U);
    assert(Power_Mode()==BMS_STOP && resets==1U && saves==1U && logs==1U && !ct);
    assert(BootFlag_Read()==FLASH_UNDERVOLTAGE_SLEEP_VALUE && backup[BKP_DR4/4U]==POWER_SOC_SAVE_FAILED);

    reset_case(); s_rtc_ready=0U; data_fault=1U;
    tick=100U; Power_Run(1U);
    tick+=29999U; Power_Run(1U); assert(!resets);
    data_fault=0U; Power_Run(1U); assert(!resets && !s_fault_tracking);
    data_fault=1U; Power_Run(1U); tick+=30000U; Power_Run(1U);
    assert(resets==1U && BootFlag_Read()==FLASH_DEEP_SLEEP_VALUE);

    reset_case(); Power_RequestStop();
    u8FlashUpdateFlag=APP_RESTART_IAP; Power_Run(1U); assert(!resets);
    u8FlashUpdateFlag=0U; bus_ok=0U; Power_Run(1U);
    assert(!resets && !saves && !ct && errors[ERROR_AFE1] && Power_Mode()==BMS_RUN);
    Power_RequestStop(); bus_ok=1U; sleep_ok=0U; Power_Run(1U);
    assert(!resets && saves==1U && errors[ERROR_AFE1] && Power_Mode()==BMS_RUN);
    puts("PASS STOP: verified UV for 180 s, recovery, wrap, separate 300 s fault, IAP/TX priority and bounded sleep failure");
}

static void test_boot_wait(void)
{
    unsigned via_key;
    for (via_key=0;via_key<=1;++via_key)
    {
        reset_case();
        Power_WriteBackupPair(BKP_DR2,FLASH_UNDERVOLTAGE_SLEEP_VALUE);
        Power_WriteBackupPair(BKP_DR4,POWER_SOC_SAVE_FAILED);
        if (via_key) ++backup[BKP_DR4/4U+1U]; /* Torn result pair. */
        deep_wait=1U; deep_key_script=(UINT8)via_key; set_key(1U);
        Power_WaitForStopWake(BootFlag_Read());
        assert(Power_Mode()==BMS_RUN && !arms && !adc_on && !ct);
        assert(stops==2U+via_key && reported==1U-via_key);
        assert(BootFlag_Read()==(via_key ? BOOT_FLAG_RESET_VALUE : FLASH_SLEEP_CHARGER_WAKE_VALUE));
        assert(!zeroes && s_uv_zeroed==via_key && !comm_wake);
        if (via_key) assert(delays==KEY_WAKE_STEPS);
    }
    puts("PASS STOP boot: valid external wake only, ignores RS485/held key, SOC failure evidence survives reset");
}

int main(void)
{
    test_rtc();
    test_switch();
    test_stop_policy();
    test_boot_wait();
    return 0;
}
