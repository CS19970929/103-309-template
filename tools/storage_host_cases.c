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
struct RS485MSG;
#include "LogRecord.h"
#define PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC 0
static int mutations, cut_after=-1, errors, error_after_commit, torn_mutation;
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
    if(!mutation_allowed()) {
        if(torn_mutation) memset((void *)(uintptr_t)address,0xFF,512);
        return FLASH_ERROR_PG;
    }
    ++mutations; memset((void *)(uintptr_t)address,0xFF,1024); return FLASH_COMPLETE;
}
static FLASH_Status FLASH_ProgramHalfWord(uint32_t address,uint16_t value) {
    UINT16 *p=(UINT16 *)(uintptr_t)address;
    assert(address>=FLASH_STORAGE_BEGIN && address<FLASH_STORAGE_END && !(address & 1));
    if(!mutation_allowed()) {
        if(torn_mutation) *p &= (UINT16)(value | 0x0080U);
        return FLASH_ERROR_PG;
    }
    assert((*p & value)==value); ++mutations; *p=value;
    return error_after_commit && value==0xA55A ? FLASH_ERROR_PG : FLASH_COMPLETE;
}
static UINT16 FlashReadOneHalfWord(UINT32 address) { return *(UINT16 *)(uintptr_t)address; }
static void host_storage_init(void) {
    assert(VirtualAlloc((void *)0x08000000,0x20000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==(void *)0x08000000);
    memset((void *)0x08000000,0xFF,0x20000);
    assert(VirtualAlloc((void *)0x1FFF0000,0x10000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)==(void *)0x1FFF0000);
    *(UINT16 *)0x1FFFF7E0=128;
}
/* STORAGE_HARDWARE_STUBS_END */
/* Actual parameter tables, validators and boot initializer. */
/* PARAMETER_HEADERS */
#undef PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC
#define PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC 0
static UINT32 host_reset_generation;
#undef PROJECT_CFG_STORAGE_RESET_GENERATION
#define PROJECT_CFG_STORAGE_RESET_GENERATION host_reset_generation
#include "SOC.h"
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
    s_config_address=0U;
}
static void test_log(void) {
    UINT8 expected[200]={0},before[200],actual[200],next[200];
    UINT32 seconds;
    int i,j,writes,cut,ok;
    memset((void *)FLASH_LOG_A,0xFF,2048); memset(&s_log_record,0,sizeof(s_log_record));
    for(i=0;i<402;++i) {
        seconds=61; mutations=0;
        assert(LogEvent_EEPROM(VCELL_OVP+(i % 10),&seconds));
        memmove(expected+2,expected,198); expected[0]=(UINT8)(VCELL_OVP+i%10); expected[1]=1;
        if(i!=0 && (i%134)!=0) assert(mutations==3); /* only 6 bytes per event */
        memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        Sci_ACK_0x03_ReadRegs_EventRecord(actual); assert(!memcmp(expected,actual,200));
    }
    save_flash(); memcpy(before,expected,200);
    seconds=61; mutations=0; assert(LogEvent_EEPROM(VCELL_UVP,&seconds)); writes=mutations;
    Sci_ACK_0x03_ReadRegs_EventRecord(next);
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        seconds=61; cut_after=cut; LogEvent_EEPROM(VCELL_UVP,&seconds); cut_after=-1;
        memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        assert(!memcmp(actual,before,200) || !memcmp(actual,next,200));
    }
    restore_flash(); memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
    /* Repeated incomplete slots plus rotation must retain the full last 100. */
    seconds=61; assert(LogEvent_EEPROM(CHG_OCP,&seconds));
    Sci_ACK_0x03_ReadRegs_EventRecord(before);
    for(j=0;j<200;++j) {
        seconds=61; mutations=0; cut_after=1;
        assert(!LogEvent_EEPROM(CHG_OTP,&seconds)); cut_after=-1;
        memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        Sci_ACK_0x03_ReadRegs_EventRecord(actual); assert(!memcmp(actual,before,200));
    }
    seconds=61; assert(LogEvent_EEPROM(DSG_OTP,&seconds));
    save_flash(); Sci_ACK_0x03_ReadRegs_EventRecord(before);
    mutations=0; assert(EEPROM_ResetData_EventRecord_ToDefault()); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        cut_after=cut; ok=EEPROM_ResetData_EventRecord_ToDefault(); cut_after=-1;
        Sci_ACK_0x03_ReadRegs_EventRecord(actual); if(!ok) assert(!memcmp(actual,before,200));
        memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
        Sci_ACK_0x03_ReadRegs_EventRecord(actual);
        memset(next,0,200); assert(!memcmp(actual,before,200) || !memcmp(actual,next,200));
    }
    /* A failed event is retried, rather than swallowed by its RAM latch. */
    restore_flash(); memset(&s_log_record,0,sizeof(s_log_record)); ReadEEPROM_EventRecord_Parameters();
    seconds=100; mutations=0; cut_after=0; LogEvent_Record(1,CHG_OTP,&seconds);
    assert(!s_log_record.eventLatch[CHG_OTP] && seconds==100);
    cut_after=-1; LogEvent_Record(1,CHG_OTP,&seconds);
    assert(s_log_record.eventLatch[CHG_OTP] && seconds==0);
    {
        const UINT32 page=Storage_LogLatestPage();
        UINT32 offset;
        UINT16 *crc=0;
        for (offset=STORAGE_LOG_START; offset+sizeof(STORAGE_LOG_ENTRY)<=FLASH_STORAGE_PAGE_SIZE;
             offset+=sizeof(STORAGE_LOG_ENTRY)) {
            STORAGE_LOG_ENTRY *entry=(STORAGE_LOG_ENTRY *)(uintptr_t)(page+offset);
            if (entry->commit==STORAGE_RECORD_COMMIT) crc=&entry->crc;
        }
        assert(crc); *crc^=1U;
        mutations=0; ReadEEPROM_EventRecord_Parameters();
        assert(!mutations && !StorageFlash_IsLogReadable());
        assert(!StorageFlash_AppendLog(CHG_OTP,1U) && !mutations);
        assert(EEPROM_ResetData_EventRecord_ToDefault() && StorageFlash_IsLogReadable());
        ReadEEPROM_EventRecord_Parameters(); assert(!s_log_record.point);
    }
    puts("PASS log: 6-byte appends, 402-event wrap/reboot, all rotation cut points, 200 torn writes, atomic clear, retry, corrupted append isolated, unchanged 200-byte host view");
}
static void test_statistics(void) {
    UINT32 counts[11],old_count,new_count;
    int i,writes,cut;
    UINT32 page,entry_address;
    memset((void *)FLASH_STATS_A,0xFF,2048);
    mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        memset((void *)FLASH_STATS_A,0xFF,2048); mutations=0; cut_after=cut;
        StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && (counts[10]==1 || counts[10]==2) && !s_statistics.dirty);
    }
    memset((void *)FLASH_STATS_A,0xFF,2048);
    StorageFlash_InitStatistics(RCC_CSR_PORRSTF,BOOT_FLAG_RESET_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==1);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts));
    for(i=0;i<10;++i) assert(counts[i]==1);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==1 && counts[10]==2);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==2);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_UNDERVOLTAGE_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==2);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF|RCC_CSR_IWDGRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==3);
    StorageFlash_InitStatistics(RCC_CSR_WWDGRSTF,FLASH_NORMAL_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[10]==4);
    assert(StorageFlash_ClearFaultStatistics());
    StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==0 && counts[10]==4);
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(0x3FF);
    assert(StorageFlash_ReadStatistics(counts) && counts[9]==1);
    /* More than two page capacities: replay only the newest checkpoint/page. */
    for(i=0;i<300;++i) { StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1); }
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_NORMAL_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==301 && counts[9]==1 && counts[10]==4);
    save_flash(); mutations=0;
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE); writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        cut_after=cut; StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && counts[0]==301 && (counts[10]==4 || counts[10]==5));
    }
    restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    /* Fill this page, then cut every erase/header/checkpoint half-word at rotation. */
    while(1) {
        page=Storage_StatsPage();
        entry_address=page+sizeof(STORAGE_RECORD)+sizeof(STORAGE_STATS_DATA);
        while(entry_address+sizeof(STORAGE_STATS_ENTRY)<=page+1024 &&
              !StorageFlash_IsAreaBlank(entry_address,sizeof(STORAGE_STATS_ENTRY))) entry_address+=sizeof(STORAGE_STATS_ENTRY);
        if(entry_address+sizeof(STORAGE_STATS_ENTRY)>page+1024) break;
        StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0 : 1);
    }
    assert(StorageFlash_ReadStatistics(counts)); old_count=counts[0];
    save_flash(); mutations=0;
    StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0 : 1);
    assert(StorageFlash_ReadStatistics(counts)); new_count=counts[0]; writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        cut_after=cut; StorageFlash_UpdateFaultStatistics(s_statistics.data.active_faults ? 0 : 1); cut_after=-1;
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && (counts[0]==old_count || counts[0]==new_count) && counts[10]==4);
    }
    /* Delayed retry persists the RAM checkpoint, never re-adds uncertain deltas. */
    restore_flash(); StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    tick=UINT32_MAX-10; mutations=0; cut_after=0;
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1);
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(1);
    assert(s_statistics.dirty && !StorageFlash_ReadStatistics(counts));
    new_count=s_statistics.data.count[0];
    cut_after=-1; mutations=0;
    StorageFlash_FlushStatistics(); assert(!s_statistics.dirty);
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
    s_statistics.dirty=1; StorageFlash_FlushStatistics();
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(3);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[0]==0xFFFFFFFFUL && counts[1]==70001);
    error_after_commit=1; assert(StorageFlash_ClearFaultStatistics()); error_after_commit=0;
    StorageFlash_UpdateFaultStatistics(0); StorageFlash_UpdateFaultStatistics(2);
    assert(StorageFlash_ClearLog());
    assert(StorageFlash_InitParameters());
    assert(OtherElement.u16Sleep_TimeNormal==10080);
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
    assert(StorageFlash_ReadStatistics(counts) && counts[1]==1 && counts[10]==4);
    /* Committed corruption is an error, not a fresh zero lifetime counter. */
    page=Storage_StatsPage();
    *(UINT16 *)(page+sizeof(STORAGE_RECORD)+sizeof(STORAGE_STATS_DATA)+4)^=1;
    StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,BOOT_FLAG_RESET_VALUE);
    assert(!StorageFlash_ReadStatistics(counts) && !StorageFlash_ClearFaultStatistics());
    puts("PASS statistics: 32-bit lifetime, 11 fields, deduplicated edges/reboots, STOP versus watchdog, rotation cuts, clear cuts, checkpoint-only recovery, saturation, reset/log isolation, corruption rejection");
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
    *(UINT16 *)(FLASH_CONFIG_A+12U)=STORAGE_RECORD_FORMAT;
    mutations=0; assert(!StorageFlash_InitParameters() && !mutations);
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
    next=s_config_address==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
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
    for(i=0;i<8192;i++) assert(((const UINT8 *)0x0801C000U)[i]==0xB7U);
    {
        CONFIG_DATA trusted;
        UINT32 active=s_config_address, previous_page=active==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
        assert(Storage_LoadConfig(&trusted));
        *(UINT8 *)(active+sizeof(STORAGE_RECORD))^=1U;
        assert(Storage_LoadConfig(&actual) && !memcmp(&actual,&trusted,sizeof(actual)));
        assert(Storage_ConfigPageValid(previous_page));
        assert(StorageFlash_SetBaudMode(3U) && s_config_address==active);
        assert(Storage_ConfigPageValid(previous_page));
    }
    printf("PASS config: %d cut points, torn first write, validated fallback, no-op, revision rejection, explicit config-only reset\n",writes+1);
}

static void test_state_rotation(void)
{
    STORAGE_FLASH_SOC_DATA soc={0}, actual;
    UINT32 previous;
    int i, cut, writes;
    memset((void *)FLASH_STATE_A,0xFF,2048U);
    soc.basis_as10=36000U;
    for(i=0;i<23;i++) {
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
        UINT32 latest=Storage_StateLatest();
        invalid.remaining_as10=invalid.basis_as10+1U;
        assert(Storage_WriteRecord(latest+STORAGE_STATE_SPAN,STORAGE_STATE_MAGIC,999U,&invalid,sizeof(invalid)));
        assert(StorageFlash_LoadSocData(&actual) && actual.remaining_as10==700U);
    }
    puts("PASS state: 44-byte slots, rotation cuts, semantic fallback");
}

/* SOC_PERSISTENCE_TESTS */
/* STORAGE_RUNTIME_TESTS */

static void assert_rebuilt(const UINT8 *original, const UINT8 *preserved_log, UINT32 generation)
{
    static const UINT8 empty_records[FLASH_STORAGE_LOG_RECORD_COUNT][2]={0};
    CONFIG_DATA defaults, config;
    STORAGE_FLASH_SOC_DATA defaults_soc, soc;
    Config_BuildDefaults(&defaults);
    SOC_BuildDefaultSnapshot(&defaults_soc,defaults.capacity_deci_ah);
    assert(Storage_LoadConfig(&config) && !memcmp(&defaults,&config,sizeof(config)));
    assert(StorageFlash_LoadSocData(&soc) && !memcmp(&defaults_soc,&soc,sizeof(soc)));
    assert(Storage_StateLatest()==FLASH_STATE_A &&
        StorageFlash_IsAreaBlank(FLASH_STATE_A+STORAGE_STATE_SPAN,
                                 2U*FLASH_STORAGE_PAGE_SIZE-STORAGE_STATE_SPAN));
    assert(s_config_current.generation==generation && !s_config_current.reset_pending);
    ReadEEPROM_EventRecord_Parameters();
    assert(StorageFlash_IsLogReadable() && Storage_LogLatestPage());
    if (preserved_log)
        assert(!memcmp((const void *)FLASH_LOG_A,preserved_log,FLASH_STATS_A-FLASH_LOG_A));
    else
        assert(!s_log_record.point && !memcmp(s_log_record.records,empty_records,sizeof(empty_records)));
    assert(!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE));
    assert(StorageFlash_GetDiagnostics()==0x0100U);
    assert(!memcmp((const void *)FLASH_ADDR_IAP_START,original,
                   FLASH_CONFIG_A-FLASH_ADDR_IAP_START));
    assert(!memcmp((const void *)FLASH_STATS_A,original+(FLASH_STATS_A-FLASH_ADDR_IAP_START),
                   FLASH_STORAGE_END-FLASH_STATS_A));
}

static void test_default_rebuild(const UINT8 *original)
{
    int writes, cut;
    const UINT8 *preserved_log;
    UINT8 journal_after_rebuild[FLASH_STATS_A-FLASH_LOG_A];
    UINT8 stats_readable;
    UINT32 previous_counts[FLASH_STATISTICS_COUNT], counts[FLASH_STATISTICS_COUNT];
    CONFIG_DATA changed;
    STORAGE_FLASH_SOC_DATA soc;
    void *flash=(void *)FLASH_ADDR_IAP_START;
    const size_t flash_size=FLASH_STORAGE_END-FLASH_ADDR_IAP_START;

    memcpy(flash,original,flash_size);
    s_storage_error_domains=0U;
    preserved_log=Storage_LogLatestPage() ? original+(FLASH_LOG_A-FLASH_ADDR_IAP_START) : NULL;
    ReadEEPROM_EventRecord_Parameters();
    if (!preserved_log)
        assert(!StorageFlash_IsLogReadable() && (StorageFlash_GetDiagnostics() & 4U));
    stats_readable=(UINT8)(Storage_StatsPage()!=0U);
    if (stats_readable) {
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(previous_counts));
    }
    host_reset_generation=1U;
    mutations=0;
    assert(StorageFlash_InitParameters());
    writes=mutations;
    assert_rebuilt(original,preserved_log,1U);

    for (cut=0;cut<=writes;cut++) {
        memcpy(flash,original,flash_size);
        s_storage_error_domains=0U;
        s_log_damaged=0U;
        host_reset_generation=1U;
        mutations=0;
        cut_after=cut;
        torn_mutation=1;
        if (!StorageFlash_InitParameters()) {
            assert(SystemError_IsActive(ERROR_STATUS_EEPROM_STORE) &&
                   !(StorageFlash_GetDiagnostics() & 0x0100U));
            assert(!StorageFlash_ResetConfig());
            /* A committed request must also resume in a build with reset disabled. */
            if (s_config_current.reset_pending) host_reset_generation=0U;
        }
        torn_mutation=0;
        cut_after=-1;
        assert(StorageFlash_InitParameters());
        assert_rebuilt(original,preserved_log,1U);
    }
    if (stats_readable) {
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && !memcmp(counts,previous_counts,sizeof(counts)));
        assert(StorageFlash_GetDiagnostics()==0x0100U);
    }

    assert(StorageFlash_AppendLog(VCELL_OVP,1U));
    memcpy(journal_after_rebuild,(const void *)FLASH_LOG_A,sizeof(journal_after_rebuild));
    assert(Storage_LoadConfig(&changed));
    changed.idle_deep_min=30U;
    assert(Storage_SaveConfig(&changed));
    changed.baud_mode=3U;
    assert(Storage_SaveConfig(&changed)); /* Rotate both pages after the reset. */
    assert(StorageFlash_LoadSocData(&soc));
    soc.remaining_as10=17U;
    assert(StorageFlash_SaveSocData(&soc));
    for (host_reset_generation=0U;host_reset_generation<=1U;host_reset_generation++) {
        CONFIG_DATA current;
        STORAGE_FLASH_SOC_DATA current_soc;
        mutations=0;
        assert(StorageFlash_InitParameters() && Storage_LoadConfig(&current));
        assert(StorageFlash_LoadSocData(&current_soc));
        assert(!memcmp(&current,&changed,sizeof(current)) && current_soc.remaining_as10==17U);
        assert(!memcmp((const void *)FLASH_LOG_A,journal_after_rebuild,sizeof(journal_after_rebuild)));
        assert(!mutations);
    }
    assert(StorageFlash_InitParameters());
    assert_rebuilt(original,journal_after_rebuild,2U);
    host_reset_generation=1U;
    mutations=0;
    assert(StorageFlash_InitParameters() && !mutations);
    assert_rebuilt(original,journal_after_rebuild,2U);
    host_reset_generation=0U;
    printf("PASS upgrade: %d cut points, log %s, diagnostic 0x0100, same/lower generation no writes, lifetime statistics unchanged\n",
           writes+1,preserved_log ? "preserved" : "reinitialized");
}

static void test_upgrade_with_damaged_current_log(void)
{
    const UINT32 log_offset=FLASH_LOG_A-FLASH_STORAGE_BEGIN;
    memset((void *)FLASH_CONFIG_A,0xFF,FLASH_STATS_A-FLASH_CONFIG_A);
    s_storage_error_domains=0U;
    assert(StorageFlash_ClearLog());
    *(UINT8 *)(FLASH_LOG_A+sizeof(STORAGE_RECORD))^=1U;
    save_flash();
    host_reset_generation=1U;
    assert(StorageFlash_InitParameters());
    ReadEEPROM_EventRecord_Parameters();
    assert(!StorageFlash_IsLogReadable() && StorageFlash_GetDiagnostics()==0x0104U);
    assert(!memcmp((const void *)FLASH_LOG_A,saved+log_offset,FLASH_STATS_A-FLASH_LOG_A));
    host_reset_generation=0U;
    puts("PASS upgrade: current-format log CRC failure remains diagnosable and the pages are preserved");
}

/* Fixed on-Flash ABI fixture: independent of Storage_WriteRecord/Storage_CrcUpdate.
 * The Windows host is little-endian, just like the STM32F103 target. */
static void fixture_put16(UINT8 *p, UINT16 value)
{
    p[0]=(UINT8)value;
    p[1]=(UINT8)(value>>8);
}

static void fixture_put32(UINT8 *p, UINT32 value)
{
    fixture_put16(p,(UINT16)value);
    fixture_put16(p+2,(UINT16)(value>>16));
}

static UINT16 fixture_crc(UINT16 crc, const UINT8 *p, UINT16 length)
{
    UINT16 i;
    UINT8 bit;
    for (i=0U;i<length;i++) {
        for (bit=0U;bit<8U;bit++) {
            UINT16 feedback=(UINT16)((crc ^ (p[i]>>bit)) & 1U);
            crc=(UINT16)(crc>>1);
            if (feedback) crc^=0xA001U;
        }
    }
    return crc;
}

static void fixture_record(UINT8 *p, UINT32 magic, UINT32 sequence,
                           UINT16 format, const void *payload, UINT16 length)
{
    UINT16 crc;
    fixture_put32(p,magic);
    fixture_put32(p+4,sequence);
    fixture_put16(p+8,length);
    fixture_put16(p+12,format);
    fixture_put16(p+14,0xA55AU);
    memcpy(p+16,payload,length);
    crc=fixture_crc(0xFFFFU,p,10U);
    crc=fixture_crc(crc,p+12,2U);
    fixture_put16(p+10,fixture_crc(crc,p+16,length));
}

static void test_normal_upgrade_preserves_data(void)
{
    STORAGE_CONFIG_IMAGE image;
    CONFIG_DATA config;
    STORAGE_FLASH_SOC_DATA soc, actual_soc;
    STORAGE_LOG_CHECKPOINT log={0};
    STORAGE_STATS_DATA stats={0};
    UINT8 records[100][2], point, expected[156];
    UINT32 counts[FLASH_STATISTICS_COUNT], generation;
    UINT16 length;
    UINT8 *entry;

    for (generation=0U;generation<=1U;generation++) {
        memset((void *)FLASH_STORAGE_BEGIN,0xFF,8192U);
        memset(&image,0,sizeof(image));
        Config_BuildDefaults(&image.data);
        image.data.idle_deep_min=30U;
        image.data.baud_mode=2U;
        image.data.chg_b_q10_a=-123;
        image.data.identity_flags=1U;
        memcpy(image.data.serial,"SHIP-123",8U);
        memcpy(image.data.battery_number,"BAT12345678",11U);
        image.generation=generation;
        length=generation ? 140U : 132U;
        fixture_record((UINT8 *)FLASH_CONFIG_A,0x43464731UL,7U,0x5302U,&image,length);
        memset(&soc,0,sizeof(soc));
        soc.basis_as10=36000U;
        soc.remaining_as10=12345U;
        soc.cycles_x100=765U;
        soc.discharged_remainder_as10=17U;
        soc.flags=1U;
        fixture_record((UINT8 *)FLASH_STATE_B,0x53544131UL,9U,0x5302U,&soc,28U);
        log.point=1U;
        log.records[0][0]=VCELL_OVP;
        log.records[0][1]=2U;
        fixture_record((UINT8 *)FLASH_LOG_A,0x4C4F4732UL,3U,0x5301U,&log,202U);
        entry=(UINT8 *)FLASH_LOG_A+218U;
        fixture_put16(entry,(UINT16)(VCELL_OVP | (3U<<8)));
        fixture_put16(entry+2,fixture_crc(0xFFFFU,entry,2U));
        fixture_put16(entry+4,0xA55AU);
        stats.count[0]=4U;
        stats.count[10]=7U;
        stats.active_faults=1U;
        fixture_record((UINT8 *)FLASH_STATS_B,0x53545331UL,5U,0x5301U,&stats,48U);
        entry=(UINT8 *)FLASH_STATS_B+64U;
        entry[0]=1U; entry[1]=0U;
        fixture_put16(entry+2,2U);
        fixture_put16(entry+4,fixture_crc(0xFFFFU,entry,4U));
        fixture_put16(entry+6,0xA55AU);
        save_flash();
        mutations=0;
        host_reset_generation=0U;
        s_storage_error_domains=0U;
        assert(StorageFlash_InitParameters() && Storage_LoadConfig(&config));
        assert(!memcmp(&config,&image.data,132U));
        assert(s_config_current.generation==generation && !s_config_current.reset_pending);
        assert(StorageFlash_LoadSocData(&actual_soc) && !memcmp(&soc,&actual_soc,28U));
        assert(StorageFlash_LoadLogData(&point,records) && point==2U);
        assert(!memcmp(records[0],log.records[0],2U) && records[1][0]==VCELL_OVP && records[1][1]==3U);
        StorageFlash_InitStatistics(RCC_CSR_SFTRSTF,FLASH_DEEP_SLEEP_VALUE);
        assert(StorageFlash_ReadStatistics(counts) && counts[0]==4U && counts[1]==1U && counts[10]==7U);
        assert(!mutations && !memcmp(saved,(const void *)FLASH_STORAGE_BEGIN,sizeof(saved)));
        assert(StorageFlash_GetDiagnostics()==0x0100U);

        /* A normal parameter write retains the old page and exact old format,
         * including the optional initialization metadata. Other domains are untouched. */
        assert(StorageFlash_SetBaudMode(3U));
        image.data.baud_mode=3U;
        memset(expected,0xFF,sizeof(expected));
        fixture_record(expected,0x43464731UL,8U,0x5302U,&image,length);
        assert(!memcmp(expected,(const void *)FLASH_CONFIG_B,(size_t)(16U+length)));
        assert(!memcmp(saved,(const void *)FLASH_CONFIG_A,1024U));
        assert(!memcmp(saved+2048,(const void *)FLASH_STATE_A,6144U));
        assert(StorageFlash_InitParameters() && Storage_LoadConfig(&config));
        assert(!memcmp(&config,&image.data,132U));
        assert(s_config_current.generation==generation && !s_config_current.reset_pending);

        /* New records must also match the frozen old writer's byte layout.
         * Keep the existing checkpoint/entries intact when appending. */
        soc.remaining_as10=12346U;
        assert(StorageFlash_SaveSocData(&soc));
        fixture_record(expected,0x53544131UL,10U,0x5302U,&soc,28U);
        assert(!memcmp(expected,(const void *)(FLASH_STATE_B+44U),44U));
        assert(!memcmp(saved+(FLASH_STATE_B-FLASH_STORAGE_BEGIN),
                       (const void *)FLASH_STATE_B,44U));

        assert(StorageFlash_AppendLog(VCELL_OVP,4U));
        fixture_put16(expected,(UINT16)(VCELL_OVP | (4U<<8)));
        fixture_put16(expected+2,fixture_crc(0xFFFFU,expected,2U));
        fixture_put16(expected+4,0xA55AU);
        assert(!memcmp(expected,(const void *)(FLASH_LOG_A+224U),6U));
        assert(!memcmp(saved+(FLASH_LOG_A-FLASH_STORAGE_BEGIN),
                       (const void *)FLASH_LOG_A,224U));

        StorageFlash_UpdateFaultStatistics(4U);
        expected[0]=1U; expected[1]=0U;
        fixture_put16(expected+2,4U);
        fixture_put16(expected+4,fixture_crc(0xFFFFU,expected,4U));
        fixture_put16(expected+6,0xA55AU);
        assert(!memcmp(expected,(const void *)(FLASH_STATS_B+72U),8U));
        assert(!memcmp(saved+(FLASH_STATS_B-FLASH_STORAGE_BEGIN),
                       (const void *)FLASH_STATS_B,72U));
        assert(StorageFlash_ReadStatistics(counts) && counts[0]==4U &&
               counts[1]==1U && counts[2]==1U && counts[10]==7U);
    }
    puts("PASS normal upgrade: independent 132/140-byte CONFIG, SOC, LOG, STATS; no reset or format change");
}

int wmain(int argc, wchar_t **argv)
{
    static UINT8 original[0x20000];
    int i;
    host_storage_init();
    test_config();
    test_state_rotation();
    test_log();
    test_statistics();
    test_soc_persistence();
    test_storage_runtime();

    /* Opaque legacy bytes in both copies of CONFIG, SOC and LOG. */
    memset(original,0xA3,sizeof(original));
    test_default_rebuild(original);
    for (i=1;i<argc;i++) {
        FILE *backup;
        assert(_wfopen_s(&backup,argv[i],L"rb")==0);
        assert(fread(original,1,sizeof(original),backup)==sizeof(original) && fgetc(backup)==EOF);
        fclose(backup);
        printf("Board Flash backup %d\n",i);
        test_default_rebuild(original);
    }
    test_upgrade_with_damaged_current_log();
    test_normal_upgrade_preserves_data();
    return 0;
}
