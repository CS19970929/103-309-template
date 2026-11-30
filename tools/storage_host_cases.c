#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
typedef uint8_t UINT8; typedef uint16_t UINT16; typedef uint32_t UINT32;
typedef int8_t INT8; typedef int16_t INT16; typedef int32_t INT32;
typedef enum { FLASH_COMPLETE, FLASH_ERROR_PG } FLASH_Status;
#define STM32F10X_MD
#define Feed_IWatchDog ((void)0)
#define FLASH_FLAG_EOP 1
#define FLASH_FLAG_PGERR 2
#define FLASH_FLAG_WRPRTERR 4
#include "System_Monitor.h"
/* RESET_FLAGS */
static UINT32 tick;
static UINT32 SysTime_Get10msTickCount(void) { return tick; }
#include "Flash.h"
#include "SOC.h"
struct RS485MSG;
#include "LogRecord.h"
static int mutations, cut_after=-1, errors, error_after_commit;
static int erase_verify_failed, program_verify_failed;
static UINT8 host_active_errors[ERROR_NUM+1];
UINT8 System_ERROR_UserCallback(enum SYSTEM_ERROR_COMMAND error) {
    if(error==ERROR_EEPROM_STORE) ++errors;
    return 0U;
}
void SystemError_SetActive(enum SYSTEM_ERROR_COMMAND error, UINT8 active) {
    if(error>=ERROR_AFE1 && error<=ERROR_NUM)
        host_active_errors[error]=(UINT8)(active!=0U);
    if(error==ERROR_EEPROM_STORE && active) ++errors;
}
UINT8 SystemError_IsActive(enum SYSTEM_ERROR_COMMAND error) {
    if(error==ERROR_STATUS_EEPROM_STORE) error=ERROR_EEPROM_STORE;
    return (error>=ERROR_AFE1 && error<=ERROR_NUM) ? host_active_errors[error] : 0U;
}
static void FLASH_Unlock(void) {}
static void FLASH_Lock(void) {}
static void FLASH_ClearFlag(int flags) {}
static int mutation_allowed(void) { return cut_after<0 || mutations<cut_after; }
static FLASH_Status FLASH_ErasePage(uint32_t address) {
    assert(address>=FLASH_STORAGE_BEGIN && address<=FLASH_STORAGE_END-1024);
    assert((address & 1023)==0);
    if(!mutation_allowed()) return FLASH_ERROR_PG;
    ++mutations; memset((void *)(uintptr_t)address,0xFF,1024);
    if (erase_verify_failed)
        *(UINT16 *)(address+1022U)=0U;
    return FLASH_COMPLETE;
}
static FLASH_Status FLASH_ProgramHalfWord(uint32_t address,uint16_t value) {
    UINT16 *p=(UINT16 *)(uintptr_t)address;
    assert(address>=FLASH_STORAGE_BEGIN && address<FLASH_STORAGE_END && !(address & 1));
    if(!mutation_allowed()) return FLASH_ERROR_PG;
    assert((*p & value)==value); ++mutations;
    *p=program_verify_failed ? 0U : value;
    return error_after_commit && value==0xA55A ? FLASH_ERROR_PG : FLASH_COMPLETE;
}
static void host_storage_init(void) {
    assert(VirtualAlloc((void *)0x08000000,0x20000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==(void *)0x08000000);
    memset((void *)0x08000000,0xFF,0x20000);
    assert(VirtualAlloc((void *)0x1FFF0000,0x10000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==(void *)0x1FFF0000);
    *(UINT16 *)0x1FFFF7E0=128;
}
/* STORAGE_HARDWARE_STUBS_END */
/* Actual parameter tables, validators and boot initializer. */
/* PARAMETER_HEADERS */
struct PRT_E2ROM_PARAS PRT_E2ROMParas;
struct OTHER_ELEMENT OtherElement;
UINT16 g_u16CalibCoefK[KB_NUM];
INT16 g_i16CalibCoefB[KB_NUM];
UINT8 SeriesNum;
UINT32 g_u32CS_Res_AFE;
AFE_Parameters_RS485_Typedef AFE_Parameters_RS485_Struction=AFE_PARAMETERS_RS485_STRUCTION_DEFAULT;
static void close_ctlc(void);
static UINT8 Fault_ApplyMosPermits(UINT8 charge, UINT8 discharge);

/* PRODUCTION_SOURCE */

/* LOG_SOURCE */
static unsigned char saved[8192];
static void save_flash(void) { memcpy(saved,(void *)FLASH_STORAGE_BEGIN,sizeof(saved)); }
static void restore_flash(void) {
    memcpy((void *)FLASH_STORAGE_BEGIN,saved,sizeof(saved)); mutations=0; cut_after=-1;
    s_config_ready=0U;
}
static void reload_log(void)
{
    memset(&s_log_record,0,sizeof(s_log_record));
    LogRecord_Init();
}

static void test_log(void)
{
    UINT8 expected[200]={0}, before[200], actual[200], next[200];
    UINT32 slot;
    int i, cut, writes;

    memset((void *)FLASH_LOG_A,0xA5,2048U); /* Older or otherwise unrecognized format. */
    mutations=0; reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
    assert(!mutations && !memcmp(expected,actual,200));

    /* RAM sees the newest 100 even before a save. */
    for (i=0; i<402; ++i) {
        LogRecord_AddElapsedSeconds(61U);
        LogRecord_Append((LogEventArray)(VCELL_OVP+i%10));
        memmove(expected+2,expected,198); expected[0]=(UINT8)(VCELL_OVP+i%10); expected[1]=1U;
        Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(expected,actual,200) && !mutations);
    }
    LogRecord_Save();
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
    assert(!memcmp(expected,actual,200));
    for (i=1; i<s_log_area.slots; ++i) {
        LogRecord_AddElapsedSeconds(60U);
        LogRecord_Append(DSG_OCP);
        LogRecord_Save();
    }
    slot=Storage_FindSnapshot(&s_log_area,0);
    assert(slot==FLASH_LOG_A+(s_log_area.slots-1U)*STORAGE_SLOT_SIZE(sizeof(STORAGE_FLASH_LOG_DATA)));

    /* Every cut during rotation leaves the previous or the next complete view. */
    save_flash(); Sci_ACK_0x03_ReadRegs_EventRecord(before);
    LogRecord_Append(VCELL_UVP); Sci_ACK_0x03_ReadRegs_EventRecord(next);
    mutations=0; LogRecord_Save(); writes=mutations;
    for (cut=0; cut<=writes; ++cut) {
        restore_flash(); reload_log();
        LogRecord_Append(VCELL_UVP);
        cut_after=cut; LogRecord_Save(); cut_after=-1;
        Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(actual,next,200)); /* Failed save retains the newer RAM. */
        reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(actual,before,200) || !memcmp(actual,next,200));
    }

    save_flash();
    mutations=0; assert(LogRecord_Clear()); writes=mutations;
    memset(expected,0,sizeof(expected));
    for (cut=0; cut<=writes; ++cut) {
        int ok;
        restore_flash(); reload_log();
        cut_after=cut; ok=LogRecord_Clear(); cut_after=-1;
        Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(actual,ok ? expected : next,200));
        reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(actual,ok ? expected : next,200));
    }
    restore_flash(); reload_log();
    slot=Storage_FindSnapshot(&s_log_area,0);
    ((STORAGE_RECORD *)slot)->crc^=1U;
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
    assert(!memcmp(actual,before,200) && (StorageFlash_GetDiagnostics() & STORAGE_ERROR_LOG));
    memset((void *)FLASH_LOG_A,0xFF,2U*FLASH_STORAGE_PAGE_SIZE);
    *(UINT32 *)FLASH_LOG_A=STORAGE_LOG_MAGIC;
    *(UINT16 *)(FLASH_LOG_A+14U)=STORAGE_RECORD_COMMIT;
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
    assert(!memcmp(actual,expected,200) && (StorageFlash_GetDiagnostics() & STORAGE_ERROR_LOG));

    mutations=0;
    LogRecord_RecordState(1U, CHG_OTP);
    for (i=0; i<300; ++i) LogRecord_RecordState(1U, CHG_OTP);
    assert(s_log_record.ring.next==1U && !mutations);
#if PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 0
    LogRecord_RecordState(0U, CHG_OTP);
    LogRecord_RecordState(1U, CHG_OTP); assert(s_log_record.ring.next==1U);
    LogRecord_RecordState(0U, CHG_OTP);
    s_log_record.uptime_s+=PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC;
    LogRecord_RecordState(1U, CHG_OTP); assert(s_log_record.ring.next==2U);
#endif
    LogRecord_AppendSleep();
    LogRecord_Save();
    reload_log(); Sci_ACK_0x03_ReadRegs_EventRecord(actual);
    assert(actual[0]==BMS_SLEEP && actual[2]==CHG_OTP && actual[1]==171U);
    puts("PASS log: 402 RAM events, 100 newest-first, throttle, sleep save, rotation/clear cuts, CRC fallback");
}
static void test_statistics(void) {
    UINT32 counts[11],old_count,new_count;
    int i,writes,cut;
    UINT32 slot, span=STORAGE_SLOT_SIZE(sizeof(STORAGE_STATS_DATA));
    memset((void *)FLASH_STATS_A,0xFF,2048);
    mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    assert(!mutations && s_statistics.state==STATS_DIRTY);
    StorageFlash_FlushStatistics();
    writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        memset((void *)FLASH_STATS_A,0xFF,2048); mutations=0; cut_after=cut;
        StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
        StorageFlash_FlushStatistics(); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
        assert(StorageFlash_ReadStatistics(counts) &&
               (counts[10]==1 || counts[10]==2) && s_statistics.state==STATS_DIRTY);
    }
    memset((void *)FLASH_STATS_A,0xFF,2048);
    mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==1);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts));
    for(i=0;i<10;++i) assert(counts[i]==1);
    assert(!mutations);
    StorageFlash_FlushStatistics();
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==1 && counts[10]==2);
    StorageFlash_FlushStatistics();
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==2);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_UNDERVOLTAGE_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==2);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF|RCC_CSR_IWDGRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==3);
    StorageFlash_FlushStatistics();
    StorageFlash_InitStatistics(RCC_CSR_WWDGRSTF,FLASH_NORMAL_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==4);
    assert(StorageFlash_ClearFaultStatistics());
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==0 && counts[10]==4);
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[9]==1);
    /* Many fault transitions accumulate in RAM with no peripheral writes. */
    mutations=0;
    for(i=0;i<300;++i) { StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1); }
    assert(!mutations);
    StorageFlash_FlushStatistics();
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_NORMAL_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==301 && counts[9]==1 && counts[10]==4);
    save_flash(); mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
    StorageFlash_FlushStatistics(); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        cut_after=cut; StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
        StorageFlash_FlushStatistics(); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && counts[0]==301 && (counts[10]==4 || counts[10]==5));
    }
    restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    /* Fill the current page, then cut every erase/program operation at rotation. */
    for(i=0;i<s_stats_area.slots;++i) {
        slot=Storage_FindSnapshot(&s_stats_area,0);
        if ((slot & (FLASH_STORAGE_PAGE_SIZE-1U)) + span >= FLASH_STORAGE_PAGE_SIZE)
            break;
        StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0U : 1U);
        StorageFlash_FlushStatistics();
    }
    assert(i<s_stats_area.slots);
    assert(StorageFlash_ReadStatistics(counts)); old_count=counts[0];
    save_flash(); mutations=0;
    StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0 : 1);
    StorageFlash_FlushStatistics();
    assert(StorageFlash_ReadStatistics(counts)); new_count=counts[0]; writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        cut_after=cut; StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0 : 1);
        StorageFlash_FlushStatistics(); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && (counts[0]==old_count || counts[0]==new_count) && counts[10]==4);
    }
    /* A failed save retains the complete RAM counts for a later flush. */
    restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    tick=UINT32_MAX-10; mutations=0; cut_after=0;
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1);
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1);
    assert(!mutations && StorageFlash_ReadStatistics(counts));
    StorageFlash_FlushStatistics();
    assert(s_statistics.state==STATS_DIRTY && !StorageFlash_ReadStatistics(counts));
    new_count=s_statistics.data.count[0];
    cut_after=-1; mutations=0;
    StorageFlash_FlushStatistics(); assert(s_statistics.state==STATS_SAVED);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==new_count);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==new_count);
    save_flash(); mutations=0; assert(StorageFlash_ClearFaultStatistics()); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        cut_after=cut; StorageFlash_ClearFaultStatistics(); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && (counts[0]==new_count || counts[0]==0) && counts[10]==4);
    }
    restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    s_statistics.data.count[0]=0xFFFFFFFFUL; s_statistics.data.count[1]=70000;
    s_statistics.state=STATS_DIRTY; StorageFlash_FlushStatistics();
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(3);
    StorageFlash_FlushStatistics();
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==0xFFFFFFFFUL && counts[1]==70001);
    error_after_commit=1; assert(StorageFlash_ClearFaultStatistics()); error_after_commit=0;
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(2);
    StorageFlash_FlushStatistics();
    assert(LogRecord_Clear());
    assert(StorageFlash_InitParameters());
    assert(OtherElement.u16Sleep_TimeNormal==10080);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[1]==1 && counts[10]==4);
    /* A committed newer snapshot with corrupt data cannot silently roll back counters. */
    slot=Storage_FindSnapshot(&s_stats_area,0);
    ((STORAGE_RECORD *)slot)->crc^=1U;
    mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
    assert(!StorageFlash_ReadStatistics(counts) && !StorageFlash_ClearFaultStatistics() && !mutations);
    assert(StorageFlash_GetDiagnostics() & STORAGE_ERROR_STATS);
    assert(StorageFlash_InitParameters() && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));

    memset((void *)FLASH_STATS_A,0xFF,2U*FLASH_STORAGE_PAGE_SIZE);
    *(UINT32 *)FLASH_STATS_A=0x53545331UL;
    *(UINT16 *)(FLASH_STATS_A+12U)=0x5301U;
    *(UINT16 *)(FLASH_STATS_A+14U)=STORAGE_RECORD_COMMIT;
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==0U && counts[10]==1U);
    puts("PASS statistics: no RUN writes, live 32-bit counts, boot/STOP/watchdog, power cuts, retry, isolation and CRC error");
}
static void test_config(void)
{
    CONFIG_DATA defaults, previous, candidate, actual;
    const UINT8 serial[32]="2611170002";
    UINT8 number[11];
    int cut,writes,i;
    UINT32 next;

    Config_BuildDefaults(&defaults);
    assert(Config_IsValid(&defaults));
    memset((void *)0x0801C000U,0xB7,8192U);
    memset((void *)FLASH_STORAGE_BEGIN,0xFF,8192U);
    mutations=0; assert(StorageFlash_InitParameters()); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        memset((void *)FLASH_CONFIG_A,0xFF,2048U);
        mutations=0;cut_after=cut;(void)StorageFlash_InitParameters();cut_after=-1;
        assert(StorageFlash_InitParameters());
        assert(Storage_LoadConfig(&actual) && !memcmp(&actual,&defaults,sizeof(actual)));
    }
    memset((void *)FLASH_CONFIG_A,0xFF,2048U);
    *(UINT16 *)FLASH_CONFIG_A=(UINT16)(STORAGE_CONFIG_MAGIC | 0x0080U);
    assert(StorageFlash_InitParameters()); /* Torn first magic half-word. */
    *(UINT16 *)(FLASH_CONFIG_A+14U)=(UINT16)(STORAGE_RECORD_COMMIT|0x0080U);
    assert(StorageFlash_InitParameters()); /* Torn commit, CRC proves the body. */
    memset((void *)FLASH_CONFIG_A,0x5A,2048U);
    *(UINT32 *)FLASH_CONFIG_A=0x43464731UL; /* Previous CONFIG format. */
    *(UINT16 *)(FLASH_CONFIG_A+12U)=0x5302U;
    mutations=0; cut_after=0;
    assert(!StorageFlash_InitParameters() && !mutations &&
           SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    cut_after=-1;
    assert(StorageFlash_InitParameters() && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    assert(Storage_LoadConfig(&actual) && !memcmp(&actual,&defaults,sizeof(actual)));
    assert(*(const UINT8 *)FLASH_CONFIG_B==0x5AU); /* Only the destination page was erased. */
    assert(StorageFlash_ResetConfig() && StorageFlash_ConfigRestartPending());
    assert(StorageFlash_InitParameters());
    assert(Storage_LoadConfig(&previous));

    candidate=previous;
    candidate.idle_deep_min=30U;
    candidate.baud_mode=3U;
    candidate.chg_b_q10_a=-123;
    save_flash();
    mutations=0; assert(Storage_SaveConfig(&candidate)); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        int ok;
        restore_flash(); assert(StorageFlash_InitParameters());
        cut_after=cut;ok=Storage_SaveConfig(&candidate);cut_after=-1;
        assert(StorageFlash_InitParameters() && Storage_LoadConfig(&actual));
        assert(!memcmp(&actual,ok ? &candidate : &previous,sizeof(actual)));
    }
    restore_flash();assert(StorageFlash_InitParameters());
    assert(Storage_SaveConfig(&candidate));
    next=Storage_FindSnapshot(&s_config_area,0)==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
    actual=candidate; actual.mos_hot_release_offset_dc=actual.mos_hot_offset_dc;
    mutations=0;assert(!Storage_SaveConfig(&actual) && !mutations);
    assert(Storage_Erase(next));
    assert(Storage_WriteRecord(next,STORAGE_CONFIG_MAGIC,100U,&actual,sizeof(actual)));
    assert(StorageFlash_InitParameters() && Storage_LoadConfig(&actual) &&
           !memcmp(&actual,&candidate,sizeof(actual)));
    mutations=0;assert(Storage_SaveConfig(&candidate) && !mutations);
    assert(StorageFlash_WriteSerialNumber(serial,sizeof(serial)));
    assert(StorageFlash_WriteBatteryNumber((const UINT8 *)"BAT12345678"));
    assert(StorageFlash_SetBaudMode(2U));
    assert(StorageFlash_ResetConfig() && StorageFlash_InitParameters());
    assert(Storage_LoadConfig(&actual) && actual.identity_flags && actual.chg_b_q10_a==-123 &&
           actual.idle_deep_min==defaults.idle_deep_min && actual.baud_mode==2U);
    assert(!memcmp(actual.serial,serial,sizeof(serial)));
    assert(StorageFlash_ReadBatteryNumber(number) && !memcmp(number,"BAT12345678",sizeof(number)));
    for(i=0;i<11;i++) {
        UINT8 old=number[i];number[i]=0x1FU;mutations=0;
        assert(!StorageFlash_WriteBatteryNumber(number) && !mutations);
        number[i]=old;
    }
    assert(!Storage_Erase(0x08004800U) && !Storage_Erase(0x0801C000U));
    assert(!Storage_AddressValid(FLASH_CONFIG_B-2U,4U));
    *(UINT16 *)0x1FFFF7E0U=64U;
    assert(!StorageFlash_InitParameters() && !Storage_Erase(FLASH_CONFIG_A));
    *(UINT16 *)0x1FFFF7E0U=256U;
    assert(!StorageFlash_InitParameters() && !Storage_Erase(FLASH_CONFIG_A));
    *(UINT16 *)0x1FFFF7E0U=128U;
    assert(StorageFlash_InitParameters());
    for(i=0;i<8192;i++) assert(((const UINT8 *)0x0801C000U)[i]==0xB7U);
    {
        CONFIG_DATA trusted;
        UINT32 active=Storage_FindSnapshot(&s_config_area,0);
        UINT32 previous_page=active==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
        assert(Storage_LoadConfig(&trusted));
        *(UINT8 *)(active+sizeof(STORAGE_RECORD))^=1U;
        assert(Storage_LoadConfig(&actual) && !memcmp(&actual,&trusted,sizeof(actual)));
        assert(Storage_FindSnapshot(&s_config_area,0)==previous_page);
        assert(StorageFlash_SetBaudMode(3U) && Storage_FindSnapshot(&s_config_area,0)==active);
        assert(Storage_RecordValid(previous_page,STORAGE_CONFIG_MAGIC,sizeof(CONFIG_DATA)));
    }
    /* A peripheral COMPLETE status still needs page and body readback. */
    assert(Storage_LoadConfig(&actual) && actual.baud_mode==3U);
    erase_verify_failed=1;
    assert(!StorageFlash_SetBaudMode(2U) && StorageFlash_GetBaudMode()==3U);
    assert(!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    erase_verify_failed=0; program_verify_failed=1;
    assert(!StorageFlash_SetBaudMode(2U) && StorageFlash_GetBaudMode()==3U);
    program_verify_failed=0;
    assert(StorageFlash_InitParameters() && StorageFlash_GetBaudMode()==3U);
    assert(StorageFlash_SetBaudMode(2U));

    /* Sequence zero succeeds UINT32_MAX. The older page is still valid. */
    assert(Storage_Erase(FLASH_CONFIG_A) && Storage_Erase(FLASH_CONFIG_B));
    assert(Storage_WriteRecord(FLASH_CONFIG_A,STORAGE_CONFIG_MAGIC,UINT32_MAX,&actual,sizeof(actual)));
    assert(StorageFlash_InitParameters() && StorageFlash_GetBaudMode()==3U);
    assert(StorageFlash_SetBaudMode(2U));
    assert(Storage_RecordValid(FLASH_CONFIG_A,STORAGE_CONFIG_MAGIC,sizeof(CONFIG_DATA)));
    assert(((const STORAGE_RECORD *)FLASH_CONFIG_B)->sequence==0U);
    assert(StorageFlash_InitParameters() && StorageFlash_GetBaudMode()==2U);

    printf("PASS config: %d cut points, old/nonblank defaults, bounds, readback errors, sequence wrap, fallback and reset\n",writes+1);

#if PROJECT_CFG_DEFAULTS_REVISION > 1
    assert(Storage_LoadConfig(&actual));
    previous=actual;
    previous.defaults_revision=PROJECT_CFG_DEFAULTS_REVISION-1U;
    previous.low_sleep_min=77U;
    assert(Storage_SaveConfig(&previous));
    save_flash(); mutations=0;
    assert(StorageFlash_InitParameters()); writes=mutations;
    for (cut=0;cut<=writes;++cut) {
        restore_flash(); cut_after=cut;
        (void)StorageFlash_InitParameters(); cut_after=-1;
        assert(StorageFlash_InitParameters() && Storage_LoadConfig(&actual));
        assert(actual.defaults_revision==PROJECT_CFG_DEFAULTS_REVISION &&
               actual.low_sleep_min==defaults.low_sleep_min &&
               actual.baud_mode==previous.baud_mode &&
               actual.chg_b_q10_a==previous.chg_b_q10_a &&
               !memcmp(actual.serial,previous.serial,sizeof(actual.serial)));
        mutations=0;
        assert(StorageFlash_InitParameters() && !mutations);
    }
    puts("PASS config defaults revision: each cut recovers, preserves calibration and identity, no repeated erase");
#endif
}

static void test_state_rotation(void)
{
    STORAGE_FLASH_SOC_DATA soc={0}, actual;
    UINT32 previous, slot, page;
    int i, cut, writes;
    memset((void *)FLASH_STATE_A,0xFF,2048U);
    soc.basis_as10=36000U;
    *(UINT32 *)FLASH_STATE_A=0x53544131UL; /* Previous SOC format. */
    *(UINT16 *)(FLASH_STATE_A+12U)=0x5302U;
    *(UINT16 *)(FLASH_STATE_A+14U)=STORAGE_RECORD_COMMIT;
    mutations=0;
    assert(!StorageFlash_LoadSocData(&actual) && !mutations);
    for(i=0;i<s_soc_area.slots;i++) {
        soc.remaining_as10=(UINT32)i;
        assert(StorageFlash_SaveSocData(&soc));
    }
    previous=soc.remaining_as10; save_flash();
    soc.remaining_as10=700U;
    mutations=0;assert(StorageFlash_SaveSocData(&soc));writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); cut_after=cut;(void)StorageFlash_SaveSocData(&soc);cut_after=-1;
        assert(StorageFlash_LoadSocData(&actual));
        assert(actual.remaining_as10==previous || actual.remaining_as10==soc.remaining_as10);
    }
    {
        STORAGE_FLASH_SOC_DATA invalid=soc;
        UINT32 latest=Storage_FindSnapshot(&s_soc_area,0);
        invalid.remaining_as10=invalid.basis_as10+1U;
        assert(Storage_WriteRecord(latest+STORAGE_SLOT_SIZE(sizeof(soc)),STORAGE_SOC_MAGIC,999U,&invalid,sizeof(invalid)));
        assert(StorageFlash_LoadSocData(&actual) && actual.remaining_as10==700U);
    }
    for (page=FLASH_STATE_A; page<=FLASH_STATE_B; page+=FLASH_STORAGE_PAGE_SIZE)
        for (slot=page; slot<page+s_soc_area.slots*STORAGE_SLOT_SIZE(sizeof(soc));
             slot+=STORAGE_SLOT_SIZE(sizeof(soc))) {
            STORAGE_RECORD *header=(STORAGE_RECORD *)slot;
            if (header->magic==STORAGE_SOC_MAGIC) header->crc^=1U;
        }
    assert(!StorageFlash_LoadSocData(&actual) && (StorageFlash_GetDiagnostics() & STORAGE_ERROR_SOC));
    assert(StorageFlash_InitParameters() && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    puts("PASS SOC storage: old format, rotation cuts, semantic fallback and isolated CRC damage");
}

/* SOC_PERSISTENCE_TESTS */
/* STORAGE_RUNTIME_TESTS */

int main(void)
{
    host_storage_init();
    test_config();
    test_state_rotation();
    test_log();
    test_statistics();
    test_soc_persistence();
    test_storage_runtime();
    test_iap_snapshots();
    return 0;
}
