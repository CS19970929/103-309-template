/* Compiles the production sources with mocked Flash, GPIO and reset only. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include "LogRecord.c"
#ifdef TEST_SLEEP_OWNER
#include "SleepDeal.c"
#endif

static UINT8 flash_records[100][2];
static UINT8 flash_point;
static int save_calls;
static int fail_writes;
static int fail_after_commit;
static int switch_closed;
static int charger_active;
static UINT16 backup[16];
static jmp_buf reset_exit;
static char actions[32];
static unsigned action_count;

static void action(char value) { actions[action_count++] = value; }
UINT8 StorageFlash_SaveLogData(UINT8 point, const UINT8 records[100][2])
{
    ++save_calls;
    action('G');
    if (fail_writes) return 0;
    flash_point = point;
    memcpy(flash_records, records, sizeof(flash_records));
    return (UINT8)!fail_after_commit;
}
UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[100][2])
{
    *point = flash_point;
    memcpy(records, flash_records, sizeof(flash_records));
    return 1;
}
UINT8 System_ERROR_UserCallback(int code) { (void)code; return 0; }
int MosStartup_Is5vChargeActive(void) { return charger_active; }
int GPIO_ReadInputDataBit(int port, int pin)
{
    (void)pin;
    return (port == GPIO_MAIN_SW && switch_closed) ? Bit_RESET : Bit_SET;
}
void LedBar_SetSleep(UINT8 value) { assert(value == 1); action('L'); }
void LowPowerSleep_SaveResetState(void) { action('S'); }
void InitAFE1_Sleep(UINT8 mode) { assert(mode == 0); action('I'); }
void AFE_Sleep(void) { action('A'); }
void test_reset(void) { action('R'); longjmp(reset_exit, 1); }
void RCC_APB1PeriphClockCmd(int clock, int enable) { (void)clock; (void)enable; }
void PWR_BackupAccessCmd(int enable) { (void)enable; }
void BKP_WriteBackupRegister(int reg, UINT16 value) { backup[reg] = value; }
UINT16 BKP_ReadBackupRegister(int reg) { return backup[reg]; }
void IrqDebug_SetPhase(UINT8 phase) { (void)phase; }
void LedBar_PrepareForStop(void) {}
void LedBar_ShowSleepSocPreview(void) {}
void GPIO_WriteBit(int port, int pin, int level) { (void)port; (void)pin; (void)level; }
void test_delay(int ms) { (void)ms; }
void Sys_StopMode(void) {}
void Init_RTC(void) {}
void IOstatus_RTCMode(void) {}
void InitWakeUp_RTCMode(void) {}
void IORecover_RTCMode(void) {}
void IOstatus_NormalMode(void) {}
void InitWakeUp_NormalMode(void) {}
void IORecover_NormalMode(void) {}
void IOstatus_DeepMode(void) {}
void InitWakeUp_DeepMode(void) {}
void IORecover_DeepMode(void) {}

static void fresh(void)
{
    memset(&s_log_record, 0, sizeof(s_log_record));
    memset(flash_records, 0, sizeof(flash_records));
    memset(actions, 0, sizeof(actions));
    memset(backup, 0, sizeof(backup));
    flash_point = 0;
    su32_Interval_S_Tcnt = 0;
    save_calls = fail_writes = fail_after_commit = 0;
    action_count = 0;
    switch_closed = charger_active = 0;
#ifdef TEST_SLEEP_OWNER
    memset(&s_sleep, 0, sizeof(s_sleep));
#endif
}

int main(void)
{
    unsigned point;
    UINT8 before[100][2];
    UINT8 exported[200];

    fresh();
    LogRecord_RequestStartup();
    assert(save_calls == 1 && flash_point == 1);
    assert(flash_records[0][0] == BMS_START_UP && flash_records[0][1] == 0);
    assert(!s_log_record.flags.bits.Log_StartUp);
    LogRecord_RequestSleep();
    assert(flash_point == 2 && flash_records[1][0] == BMS_SLEEP);
    puts("PASS: startup persists before the first one-second task / rapid sleep");

    fresh();
    fail_writes = 1;
    LogRecord_RequestStartup();
    g_st_SysTimeFlag.bits.b1Sys1000msFlag = 1;
    for (point = 0; point < 59; ++point) App_LogRecord();
    assert(save_calls == 1 && s_log_record.flags.bits.Log_StartUp);
    fail_writes = 0;
    App_LogRecord();
    assert(save_calls == 2 && flash_point == 1 && !s_log_record.flags.bits.Log_StartUp);
    g_st_SysTimeFlag.bits.b1Sys1000msFlag = 0;
    puts("PASS: failed startup is retried after 60s instead of every second");

    for (point = 0; point <= 100; ++point)
    {
        unsigned first = point == 100 ? 0 : point;
        unsigned second = (first + 1) % 100;
        fresh();
        memset(s_log_record.records, 6, sizeof(s_log_record.records));
        s_log_record.point = (UINT8)point;
        memcpy(flash_records, s_log_record.records, sizeof(flash_records));
        flash_point = (UINT8)point;
        memcpy(before, s_log_record.records, sizeof(before));
        fail_writes = 1;
        LogRecord_RequestStartup();
        assert(s_log_record.flags.bits.Log_StartUp && s_log_record.point == point);
        assert(!memcmp(before, s_log_record.records, sizeof(before)));
        su32_Interval_S_Tcnt = 61;
        LogRecord_RequestSleep();
        assert(s_log_record.point == point && su32_Interval_S_Tcnt == 61);
        assert(s_log_record.flags.bits.Log_StartUp);
        assert(!memcmp(before, s_log_record.records, sizeof(before)));
        fail_writes = 0;
        LogRecord_RequestSleep();
        assert(save_calls == 3 && flash_point == second + 1);
        assert(flash_records[first][0] == BMS_START_UP);
        assert(flash_records[first][1] == 0);
        assert(flash_records[second][0] == BMS_SLEEP && flash_records[second][1] == 1);
        assert(!s_log_record.flags.bits.Log_StartUp && su32_Interval_S_Tcnt == 0);
        Sci_ACK_0x03_ReadRegs_EventRecord(exported);
        assert(exported[0] == BMS_SLEEP && exported[2] == BMS_START_UP);
    }
    puts("PASS: failed startup + sleep rollback and atomic retry, all 101 ring positions");

    fresh();
    fail_after_commit = 1;
    LogRecord_RequestStartup();
    assert(!s_log_record.flags.bits.Log_StartUp && s_log_record.point == 1);
    fail_after_commit = 0;
    LogRecord_RequestSleep();
    assert(flash_point == 2);
    puts("PASS: completed write with failure result is confirmed without duplicate startup");

#ifdef TEST_SLEEP_OWNER
    fresh();
    switch_closed = 1;
    SleepDeal_ServiceMainSwitch();
    switch_closed = 0;
    charger_active = 1;
    SleepDeal_ServiceMainSwitch();
    assert(save_calls == 0 && action_count == 0);
    charger_active = 0;
    fail_writes = 1;
    LogRecord_RequestStartup();
    fail_writes = 0;
    action_count = 0;
    if (!setjmp(reset_exit)) SleepDeal_ServiceMainSwitch();
    assert(!memcmp(actions, "LGSIAR", 6) && action_count == 6);
    assert(BootFlag_Read() == FLASH_DEEP_SLEEP_VALUE);
    assert(flash_point == 2 && flash_records[0][0] == BMS_START_UP);
    assert(flash_records[1][0] == BMS_SLEEP);
    puts("PASS: switch / charger gate and one unified sleep submission, without tick gating");

    fresh();
    fail_writes = 1;
    if (!setjmp(reset_exit)) SleepDeal_EnterResetSleep(NORMAL_MODE);
    assert(BootFlag_Read() == FLASH_NORMAL_SLEEP_VALUE && actions[action_count - 1] == 'R');
    assert(s_log_record.point == 0);
    action_count = 0;
    SleepDeal_EnterResetSleep(NO_SLEEP);
    SleepDeal_EnterResetSleep(HICCUP_MODE);
    assert(action_count == 0);
    puts("PASS: Flash failure cannot veto protective sleep; invalid/reset-incompatible modes rejected");
#endif
    return 0;
}
