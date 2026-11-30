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
static int mutations, cut_after=-1, errors, error_after_commit;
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
    ++mutations; memset((void *)(uintptr_t)address,0xFF,1024); return FLASH_COMPLETE;
}
static FLASH_Status FLASH_ProgramHalfWord(uint32_t address,uint16_t value) {
    UINT16 *p=(UINT16 *)(uintptr_t)address;
    assert(address>=FLASH_STORAGE_BEGIN && address<FLASH_STORAGE_END && !(address & 1));
    if(!mutation_allowed()) return FLASH_ERROR_PG;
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
    *(UINT16 *)0x1FFFF7E0U=64U;
    assert(!StorageFlash_InitParameters() && !Storage_Erase(FLASH_CONFIG_A));
    *(UINT16 *)0x1FFFF7E0U=256U;
    assert(!StorageFlash_InitParameters() && !Storage_Erase(FLASH_CONFIG_A));
    *(UINT16 *)0x1FFFF7E0U=128U;
    assert(StorageFlash_InitParameters());
    for(i=0;i<8192;i++) assert(((const UINT8 *)0x0801C000U)[i]==0xB7U);
    {
        CONFIG_DATA trusted;
        UINT32 active=s_config_address, previous_page=active==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
        assert(Storage_LoadConfig(&trusted));
        *(UINT8 *)(active+sizeof(STORAGE_RECORD))^=1U;
        assert(Storage_LoadConfig(&actual) && !memcmp(&actual,&trusted,sizeof(actual)));
        assert(Storage_FindSnapshot(&s_config_area,0)==previous_page);
        assert(StorageFlash_SetBaudMode(3U) && s_config_address==active);
        assert(Storage_RecordValid(previous_page,STORAGE_CONFIG_MAGIC,sizeof(CONFIG_DATA)));
    }
    printf("PASS config: %d cut points, old/nonblank defaults, capacity guard, fallback, no-op and config-only reset\n",writes+1);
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
    return 0;
}
