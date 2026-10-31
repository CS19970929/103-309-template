/* Hardware is mocked; calibration, conversion and MOS gate functions are real. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef int16_t INT16;
typedef uint32_t UINT32;
typedef int32_t INT32;
#include "DataDeal.h"
#include "current_constants.h"
#include "mtp_conf.h"

typedef int BitAction;
typedef enum { GPIO_PreCHG, GPIO_CHG, GPIO_DSG } GPIO_Type;
enum { Bit_RESET, Bit_SET, GPIO_MCC_C, PIN_MCC_C, GPIO_CHG_IN, PIN_CHG_IN };
enum { MTP_CONF = 0x40, MTP_BSTATUS3 = 0x45, MTP_ADC2 = 0x6e };
enum { GPIOB, PIN_AFE1_PRO_EN = 4, PIN_AFE1_CTL = 8, GPIO_Mode_Out_PP, ENABLE,
       CONF_APB2_IO_CLOCKS };
#define U16_SwapEndian(value) ((UINT16)(((value) >> 8) | ((value) << 8)))
#define MCUO_AFE_CTLC ctlc
static UINT8 ctlc;
static UINT8 mcc;
static struct { MTP_REG_CONF REG_MTP_CONF; } SH367309_Reg_Store;
static struct { UINT16 Cadc; } Registers_AFE1;
static struct { UINT16 u16Ichg, u16IDischg; } g_stCellInfoReport;
static struct { UINT8 isdebugenable; UINT16 CHG, DSG; } sys_time;
struct OTHER_ELEMENT OtherElement;
UINT16 g_u16CalibCoefK[KB_NUM];
INT16 g_i16CalibCoefB[KB_NUM];
static UINT8 registers[256];
static INT16 raw_samples[2];
static unsigned sample_reads, conf_reads, status_reads, elapsed_ms;
static unsigned failure, fail_occurrence, guard_requests, config_writes;
static UINT8 bad_conf, bad_status, charger, aging, fail_normal_write;
UINT32 g_u32CS_Res_AFE;
static unsigned boot_integration, core_init_complete, startup_logs;

static void MosStartup_WriteTestRequests(void);
static UINT8 MTPWrite(UINT8 addr, UINT8 len, UINT8 *data)
{
    assert(addr == MTP_CONF && len == 1);
    ++config_writes;
    if (BmsCurrent_GetBootZeroStatus() == BOOT_CURRENT_ZERO_NOT_RUN)
    {
        assert(ctlc == 0 && (*data & 0x70) == 0);
        if (failure == 1) return 0;
    }
    else
    {
        if (boot_integration && (*data & 0x70)) assert(core_init_complete);
        if (fail_normal_write) return 0;
    }
    registers[addr] = *data;
    return 1;
}
static UINT8 MTPRead(UINT8 addr, UINT8 len, UINT8 *data)
{
    assert(ctlc == 0);
    if (addr == MTP_CONF)
    {
        ++conf_reads;
        if (failure == 2 && conf_reads == fail_occurrence) return 0;
        *data = (UINT8)(registers[addr] | bad_conf);
        if (failure == 5) *data &= (UINT8)~0x08;
    }
    else if (addr == MTP_BSTATUS3)
    {
        ++status_reads;
        if (failure == 3 && status_reads == fail_occurrence) return 0;
        *data = (status_reads == fail_occurrence) ? bad_status : 0;
    }
    else
    {
        UINT16 raw;
        assert(addr == MTP_ADC2 && len == 2 && sample_reads < 2);
        assert(elapsed_ms >= (sample_reads + 1) * 300);
        if (failure == 4 && sample_reads + 1 == fail_occurrence) return 0;
        raw = (UINT16)raw_samples[sample_reads++];
        data[0] = (UINT8)(raw >> 8);
        data[1] = (UINT8)raw;
    }
    return 1;
}
static void __delay_ms(UINT16 ms)
{
    assert(ms <= 100 && ctlc == 0);
    elapsed_ms += ms;
    if (guard_requests) MosStartup_WriteTestRequests();
}
static void GPIO_WriteBit(int port, int pin, BitAction level)
{
    (void)port; (void)pin; mcc = (UINT8)level;
}
static int GPIO_ReadInputDataBit(int port, int pin)
{
    (void)port; (void)pin; return charger ? Bit_RESET : Bit_SET;
}
static UINT8 FactoryAging_ShouldStartOnBoot(void) { return aging; }
static void initAFE1_IIC(void) {}
static void AFE_Reset(void) { assert(ctlc == 0); registers[MTP_CONF] = 0x70; }
static UINT8 AFE_IsReady(void) { assert(ctlc == 0); return 0; }
static void SH367309_UpdataAfeConfig(void) { assert(ctlc == 0); }
static void RCC_APB2PeriphClockCmd(int clock, int on) { (void)clock; (void)on; }
static void Conf_InitGpioMode(int port, int pins, int mode)
{
    (void)port; (void)pins; (void)mode; assert(ctlc == 0);
}
static void Conf_InitRunSharedIo(void) {}

enum { IRQDBG_PHASE_BOOT, IRQDBG_PHASE_RUN };
#define EMPTY_INIT(name) static void name(void) {}
EMPTY_INIT(DebugWatch_BindAll) EMPTY_INIT(SystemInit) EMPTY_INIT(InitDelay)
EMPTY_INIT(SleepDeal_HandleBootSleepStartup) EMPTY_INIT(jtag_disableAndConfIO)
EMPTY_INIT(InitNVIC) EMPTY_INIT(InitUSART_CommonUpper) EMPTY_INIT(InitE2PROM)
EMPTY_INIT(InitCan) EMPTY_INIT(InitADC) EMPTY_INIT(InitData_SOC) EMPTY_INIT(InitTimer)
EMPTY_INIT(LedBar_Init) EMPTY_INIT(InitProID) EMPTY_INIT(Init_RTC) EMPTY_INIT(DBG_Init)
EMPTY_INIT(EnableLowPowerDebug) EMPTY_INIT(Init_IWDG)
EMPTY_INIT(SystemRuntime_MarkBootReady)
static void IrqDebug_SetPhase(UINT8 phase) { (void)phase; }
static void SystemRuntime_SetProjectVersion(UINT8 version) { (void)version; }
static void InitSystemMonitorData_EEPROM(void) { core_init_complete = 1; }
static void LogRecord_RequestStartup(void)
{
    assert(core_init_complete && sample_reads == 2 && ctlc == 1);
    ++startup_logs;
}
#define __enable_irq() ((void)0)

void SH367309_DriverMos_Ctrl(GPIO_Type type, UINT8 on);
void MosStartup_ApplyInitialState(void);
#include "production.inc"

static void MosStartup_WriteTestRequests(void)
{
    SH367309_DriverMos_Ctrl(GPIO_CHG, 1);
    SH367309_DriverMos_Ctrl(GPIO_DSG, 1);
    SH367309_DriverMos_Ctrl(GPIO_PreCHG, 1);
    SH367309_Enable_AFE_Wdt_Cadc_Drivers();
    MosStartup_OpenChargeCloseDischarge();
    MosStartup_OpenDischargeCloseCharge();
    MosStartup_EnterFactoryMode(true);
    MosStartup_ApplyInitialState();
    open_ctlc();
    assert(ctlc == 0 && (registers[MTP_CONF] & 0x70) == 0);
}

static void reset_case(void)
{
    memset(registers, 0, sizeof(registers));
    memset(&SH367309_Reg_Store, 0, sizeof(SH367309_Reg_Store));
    memset(&g_stCellInfoReport, 0, sizeof(g_stCellInfoReport));
    memset(&sys_time, 0, sizeof(sys_time));
    g_u8BootCurrentZeroStatus = BOOT_CURRENT_ZERO_NOT_RUN;
    g_i32BootCurrentZeroRawX4 = g_i32Current_mA = 0;
    sample_reads = conf_reads = status_reads = elapsed_ms = 0;
    failure = guard_requests = config_writes = 0;
    fail_occurrence = 1;
    bad_conf = bad_status = charger = aging = fail_normal_write = 0;
    raw_samples[0] = 2; raw_samples[1] = 3;
    ctlc = mcc = 0;
    boot_integration = core_init_complete = startup_logs = 0;
    OtherElement.u16Sys_CS_Res = 2;
    OtherElement.u16Sys_CS_Res_Num = 3;
}

static void expect_failure(UINT8 status)
{
    unsigned previous_reads;
    assert(!BmsCurrent_BootZeroCalibrate());
    assert(BmsCurrent_GetBootZeroStatus() == status);
    assert(!BmsCurrent_IsBootZeroValid() && BmsCurrent_GetBootZeroRawX4() == 0);
    assert(BmsCurrent_Deadband_mA() == 500 && ctlc == 0);
    previous_reads = sample_reads;
    assert(!BmsCurrent_BootZeroCalibrate() && sample_reads == previous_reads);
    MosStartup_ApplyInitialState();
    assert(ctlc == 1 && (registers[MTP_CONF] & 0x70) == 0x20);
}

int main(void)
{
    unsigned n, bit;
    INT32 zero;
    reset_case(); boot_integration = 1;
    Runtime_Boot();
    assert(startup_logs == 1 && BmsCurrent_IsBootZeroValid() && elapsed_ms == 600);
    puts("PASS: real Runtime_Boot holds MOS off through calibration and core init, then records startup");

    reset_case();
    ctlc = 1;
    InitIO();
    guard_requests = 1;
    InitAFE1();
    assert(ctlc == 0 && sample_reads == 0);
    assert(BmsCurrent_BootZeroCalibrate());
    assert(elapsed_ms == 600 && sample_reads == 2 && conf_reads == 4 && status_reads == 4);
    assert(ctlc == 0 && BmsCurrent_GetBootZeroRawX4() == 10);
    assert(BmsCurrent_Deadband_mA() == 0);
    MosStartup_ApplyInitialState();
    assert(ctlc == 1 && (registers[MTP_CONF] & 0x70) == 0x20);
    zero = BmsCurrent_GetBootZeroRawX4();
    InitAFE1();
    assert(ctlc == 1 && sample_reads == 2 && BmsCurrent_GetBootZeroRawX4() == zero);
    assert(BmsCurrent_BootZeroCalibrate() && sample_reads == 2);
    puts("PASS: GPIO latch, 600ms/two samples, half-count offset, MOS guards, one calibration per boot/recovery");

    for (failure = 0, n = 1; n <= 4; ++n)
    {
        unsigned occurrence;
        for (occurrence = 1; occurrence <= (n == 1 ? 1U : n == 4 ? 2U : 4U); ++occurrence)
        {
            UINT8 expected = n == 1 ? BOOT_CURRENT_ZERO_CONFIG_WRITE_ERROR :
                n == 2 ? BOOT_CURRENT_ZERO_CONFIG_READBACK_ERROR : BOOT_CURRENT_ZERO_SAMPLE_READ_ERROR;
            reset_case(); failure = n; fail_occurrence = occurrence;
            expect_failure(expected);
        }
    }
    reset_case(); failure = 5; expect_failure(BOOT_CURRENT_ZERO_FET_ACTIVE);
    for (bit = 0x10; bit <= 0x40; bit <<= 1)
    {
        reset_case(); bad_conf = (UINT8)bit; expect_failure(BOOT_CURRENT_ZERO_FET_ACTIVE);
    }
    for (bit = 1; bit <= 4; bit <<= 1)
        for (n = 1; n <= 4; ++n)
        {
            reset_case(); bad_status = (UINT8)bit; fail_occurrence = n;
            expect_failure(BOOT_CURRENT_ZERO_FET_ACTIVE);
        }
    reset_case(); raw_samples[0] = 66; expect_failure(BOOT_CURRENT_ZERO_OUT_OF_RANGE);
    reset_case(); raw_samples[1] = -66; expect_failure(BOOT_CURRENT_ZERO_OUT_OF_RANGE);
    reset_case(); raw_samples[0] = 0; raw_samples[1] = 16; expect_failure(BOOT_CURRENT_ZERO_UNSTABLE);
    reset_case(); raw_samples[0] = -65; raw_samples[1] = -65;
    assert(BmsCurrent_BootZeroCalibrate() && BmsCurrent_GetBootZeroRawX4() == -260);
    reset_case(); raw_samples[0] = 65; raw_samples[1] = 65;
    assert(BmsCurrent_BootZeroCalibrate() && BmsCurrent_GetBootZeroRawX4() == 260);
    reset_case(); raw_samples[0] = 0; raw_samples[1] = 15;
    assert(BmsCurrent_BootZeroCalibrate() && BmsCurrent_GetBootZeroRawX4() == 30);
    puts("PASS: write/read failures at every sample boundary, CADCON/FET guards, range and stability limits, fallback release");

    for (n = 0; n < 3; ++n)
    {
        reset_case(); assert(BmsCurrent_BootZeroCalibrate());
        charger = (UINT8)(n == 1); aging = (UINT8)(n == 2);
        MosStartup_ApplyInitialState();
        assert(ctlc == 1);
        assert((registers[MTP_CONF] & 0x70) == (n == 0 ? 0x20 : n == 1 ? 0x10 : 0x30));
    }
    reset_case(); assert(BmsCurrent_BootZeroCalibrate()); fail_normal_write = 1;
    MosStartup_ApplyInitialState(); assert(ctlc == 0);
    puts("PASS: D009 discharge/charge/aging policy resumes after calibration; failed MOS write retains CTLC off");

    reset_case(); raw_samples[0] = raw_samples[1] = 0;
    assert(BmsCurrent_BootZeroCalibrate());
    Registers_AFE1.Cadc = U16_SwapEndian(50);
    for (n = 0; n < 1000; ++n) DataLoad_Current();
    assert(BmsCurrent_GetCurrent_mA() == 699 && g_stCellInfoReport.u16Ichg == 7);
    assert(BmsCurrent_GetBootZeroRawX4() == 0);
    Registers_AFE1.Cadc = U16_SwapEndian((UINT16)(INT16)-50);
    DataLoad_Current(); assert(BmsCurrent_GetCurrent_mA() == -699 && g_stCellInfoReport.u16IDischg == 7);
    g_u8BootCurrentZeroStatus = BOOT_CURRENT_ZERO_SAMPLE_READ_ERROR;
    Registers_AFE1.Cadc = U16_SwapEndian(35); DataLoad_Current();
    assert(BmsCurrent_GetCurrent_mA() == 0);
    Registers_AFE1.Cadc = U16_SwapEndian(36); DataLoad_Current();
    assert(BmsCurrent_GetCurrent_mA() > 500 && !BmsCurrent_IsBootZeroValid());
    sys_time.isdebugenable = 1; sys_time.CHG = 123; sys_time.DSG = 456; DataLoad_Current();
    assert(g_stCellInfoReport.u16Ichg == 123 && g_stCellInfoReport.u16IDischg == 456);
    assert(!BmsCurrent_IsBootZeroValid());
    sys_time.isdebugenable = 0;
    puts("PASS: real stable +/-699mA is never learned away; 500mA fallback and virtual-current isolation");

#ifdef TEST_REFERENCE
    /* Compare runtime arithmetic to the actual reference with default K/B. */
    for (n = 0; n < KB_NUM; ++n) { g_u16CalibCoefK[n] = 1024; g_i16CalibCoefB[n] = 0; }
    for (bit = 0; bit < 3; ++bit)
    {
        g_u8BootCurrentZeroStatus = ref_g_u8BootCurrentZeroStatus =
            bit == 2 ? BOOT_CURRENT_ZERO_OUT_OF_RANGE : BOOT_CURRENT_ZERO_VALID;
        g_i32BootCurrentZeroRawX4 = ref_g_i32BootCurrentZeroRawX4 = bit == 1 ? 10 : 0;
        for (n = 0; n <= 65535; ++n)
        {
            INT32 current; UINT16 chg, dsg;
            Registers_AFE1.Cadc = U16_SwapEndian((UINT16)n);
            BmsCurrent_Update(); current = g_i32Current_mA;
            chg = g_stCellInfoReport.u16Ichg; dsg = g_stCellInfoReport.u16IDischg;
            ref_BmsCurrent_Update();
            assert(current == ref_g_i32Current_mA);
            assert(chg == g_stCellInfoReport.u16Ichg && dsg == g_stCellInfoReport.u16IDischg);
        }
    }
    puts("PASS: all 65536 CADC inputs match reference for valid, half-count and fallback states (196608 cases)");
#endif
    return 0;
}
