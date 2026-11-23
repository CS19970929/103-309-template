#include "main.h"
#include <stddef.h>

static UINT16 FlashReadOneHalfWord(UINT32 faddr);

/* Watchable last hardware error: 1 erase, 2 erase verify,
 * 3 program, 4 program verify, 5 record verify. Zero means no error. */
static volatile struct {
    UINT32 address;
    UINT16 status;
    UINT8 stage;
} s_flash_error;

#define FLASH_SIZE_REG_ADDR ((UINT32)0x1FFFF7E0)

#define APP_UPGRADE_MAILBOX_ADDR ((UINT32)0x20004FE0)
#define APP_UPGRADE_MAILBOX_MAGIC ((UINT32)0x49415031)
#define APP_UPGRADE_MAILBOX_REQUEST ((UINT32)0x5AA55AA5)
typedef struct { UINT32 magic, magic_inv, request, request_inv, crc; } APP_UPGRADE_MAILBOX;
/* One active error per storage domain: success elsewhere cannot hide failure. */
#define STORAGE_ERROR_CONFIG 1U
#define STORAGE_ERROR_SOC   2U
#define STORAGE_ERROR_LOG   4U
#define STORAGE_ERROR_STATS 8U
static UINT8 s_storage_error_domains;
static UINT32 s_config_address;
static UINT8 s_config_restart_pending;
static void Storage_RecordResult(UINT8 domain, UINT8 success)
{
    if (success) s_storage_error_domains &= (UINT8)~domain;
    else s_storage_error_domains |= domain;
}

UINT16 StorageFlash_GetDiagnostics(void)
{
    return (UINT16)(s_storage_error_domains | (s_config_address ? 0x0100U : 0U));
}

void StorageFlash_ReportSocFailure(void)
{
    Storage_RecordResult(STORAGE_ERROR_SOC, 0U);
}

static FLASH_Status FlashErasePageVerified(uint32_t page_addr)
{
	UINT32 offset;
	FLASH_Status result;

	result = FLASH_ErasePage(page_addr);
	if (result != FLASH_COMPLETE)
	{
		s_flash_error.address=page_addr;
		s_flash_error.status=(UINT16)result;
		s_flash_error.stage=1U;
		return result;
	}

	for (offset = 0; offset < FLASH_STORAGE_PAGE_SIZE; offset += 2)
	{
		if (FlashReadOneHalfWord(page_addr + offset) != 0xFFFF)
		{
			s_flash_error.address=page_addr+offset;
			s_flash_error.status=(UINT16)FLASH_ERROR_PG;
			s_flash_error.stage=2U;
			return FLASH_ERROR_PG;
		}
	}

	return FLASH_COMPLETE;
}

static FLASH_Status FlashProgramHalfWordVerified(uint32_t addr, uint16_t data)
{
	FLASH_Status result;

	result = FLASH_ProgramHalfWord(addr, data);
	if (result != FLASH_COMPLETE)
	{
		s_flash_error.address=addr;
		s_flash_error.status=(UINT16)result;
		s_flash_error.stage=3U;
		return result;
	}

	if (FlashReadOneHalfWord(addr) != data)
	{
		s_flash_error.address=addr;
		s_flash_error.status=(UINT16)FLASH_ERROR_PG;
		s_flash_error.stage=4U;
		return FLASH_ERROR_PG;
	}

	return FLASH_COMPLETE;
}

static FLASH_Status FlashProgramBytesVerified(uint32_t addr, const UINT8 *data, UINT16 length)
{
	UINT16 offset = 0;
	UINT16 half_word;
	FLASH_Status result = FLASH_COMPLETE;

	while (offset < length)
	{
		half_word = data[offset];
		if ((offset + 1) < length)
		{
			half_word |= ((UINT16)data[offset + 1] << 8);
		}
		else
		{
			half_word |= 0xFF00;
		}

		result = FlashProgramHalfWordVerified(addr + offset, half_word);
		if (result != FLASH_COMPLETE)
		{
			return result;
		}
		offset += 2;
	}

	return result;
}

static UINT8 StorageFlash_IsAreaBlank(uint32_t addr, UINT16 length);

/* A record becomes visible only after its final half-word is committed. */
#define STORAGE_RECORD_FORMAT 0x5301U
#define STORAGE_RECORD_COMMIT 0xA55AU
#define STORAGE_CONFIG_MAGIC  0x43464731UL
#define STORAGE_STATE_MAGIC   0x53544131UL
#define STORAGE_CORE_FORMAT   0x5302U

typedef struct {
    UINT32 magic;
    UINT32 sequence;
    UINT16 length;
    UINT16 crc;
    UINT16 format;
    UINT16 commit;
} STORAGE_RECORD;

typedef char StorageRecordSizeCheck[(sizeof(STORAGE_RECORD)==16U &&
                                    offsetof(STORAGE_RECORD,commit)==14U) ? 1 : -1];
typedef char StorageSocLayoutCheck[(sizeof(STORAGE_FLASH_SOC_DATA)==28U &&
    offsetof(STORAGE_FLASH_SOC_DATA,flags)==26U) ? 1 : -1];

static UINT16 Storage_Format(UINT32 magic)
{
    return (magic==STORAGE_CONFIG_MAGIC || magic==STORAGE_STATE_MAGIC) ?
        STORAGE_CORE_FORMAT : STORAGE_RECORD_FORMAT;
}

static UINT16 Storage_CrcUpdate(UINT16 crc, const UINT8 *data, UINT16 length)
{
    UINT8 bit;
    while (length-- != 0U) {
        crc ^= *data++;
        for (bit=0U; bit<8U; ++bit)
            crc=(crc & 1U) ? (UINT16)((crc>>1)^0xA001U) : (UINT16)(crc>>1);
    }
    return crc;
}

static UINT16 Storage_RecordCrc(const STORAGE_RECORD *header, const void *payload)
{
    UINT16 crc=Storage_CrcUpdate(0xFFFFU,(const UINT8 *)header,10U);
    crc=Storage_CrcUpdate(crc,(const UINT8 *)&header->format,2U);
    return Storage_CrcUpdate(crc,(const UINT8 *)payload,header->length);
}

static UINT8 Storage_Newer(UINT32 a, UINT32 b)
{
    return (UINT8)((INT32)(a-b)>0);
}

static UINT8 Storage_AddressValid(UINT32 address, UINT32 length)
{
    return (UINT8)(*((volatile UINT16 *)FLASH_SIZE_REG_ADDR)>=128U &&
                   address>=FLASH_STORAGE_BEGIN && address<FLASH_STORAGE_END &&
                   length<=FLASH_STORAGE_PAGE_SIZE-(address & (FLASH_STORAGE_PAGE_SIZE-1U)) &&
                   (address & 1U)==0U);
}

static UINT8 Storage_Erase(UINT32 address)
{
    FLASH_Status result;
    if (*((volatile UINT16 *)FLASH_SIZE_REG_ADDR)<128U ||
        address<FLASH_STORAGE_BEGIN || address>FLASH_STORAGE_END-FLASH_STORAGE_PAGE_SIZE ||
        (address & (FLASH_STORAGE_PAGE_SIZE-1U))!=0U)
        return 0U;
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    result=FlashErasePageVerified(address);
    FLASH_Lock();
    return (UINT8)(result==FLASH_COMPLETE);
}

static UINT8 Storage_RecordValid(UINT32 address, UINT32 magic, UINT16 length)
{
    const STORAGE_RECORD *h=(const STORAGE_RECORD *)address;
    if (!Storage_AddressValid(address,(UINT32)sizeof(*h)+length)) return 0U;
    return (UINT8)(h->magic==magic && h->format==Storage_Format(magic) &&
        h->length==length && h->commit==STORAGE_RECORD_COMMIT &&
        h->crc==Storage_RecordCrc(h,(const void *)(address+sizeof(*h))));
}

static UINT8 Storage_WriteRecord(UINT32 address, UINT32 magic, UINT32 sequence,
                                const void *payload, UINT16 length)
{
    STORAGE_RECORD h;
    FLASH_Status result;
    if (payload==0 || (address & 3U)!=0U || (length & 1U)!=0U ||
        !Storage_AddressValid(address,sizeof(h)+(UINT32)length) ||
        !StorageFlash_IsAreaBlank(address,(UINT16)(sizeof(h)+length))) return 0U;
    h.magic=magic; h.sequence=sequence; h.length=length;
    h.format=Storage_Format(magic); h.commit=0xFFFFU;
    h.crc=Storage_RecordCrc(&h,payload);
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    result=FlashProgramBytesVerified(address,(const UINT8 *)&h,14U);
    if (result==FLASH_COMPLETE)
        result=FlashProgramBytesVerified(address+sizeof(h),(const UINT8 *)payload,length);
    if (result==FLASH_COMPLETE)
        result=FlashProgramHalfWordVerified(address+14U,STORAGE_RECORD_COMMIT);
    FLASH_Lock();
    /* A readable committed record is authoritative even if the peripheral
     * reported an error after programming its final half-word. */
    if (Storage_RecordValid(address,magic,length) &&
        memcmp((const void *)(address+sizeof(h)),payload,length)==0) return 1U;
    if (result==FLASH_COMPLETE) {
        s_flash_error.address=address;
        s_flash_error.status=(UINT16)FLASH_ERROR_PG;
        s_flash_error.stage=5U;
    }
    return 0U;
}

static UINT32 Storage_SelectPair(UINT32 a, UINT32 b, UINT32 magic, UINT16 length)
{
    UINT8 va=Storage_RecordValid(a,magic,length);
    UINT8 vb=Storage_RecordValid(b,magic,length);
    if (!va) return vb ? b : 0U;
    if (!vb) return a;
    return Storage_Newer(((const STORAGE_RECORD *)b)->sequence,
                         ((const STORAGE_RECORD *)a)->sequence) ? b : a;
}

static UINT8 Storage_ConfigPageValid(UINT32 address)
{
    return (UINT8)(Storage_RecordValid(address,STORAGE_CONFIG_MAGIC,sizeof(CONFIG_DATA)) &&
        Config_IsValid((const CONFIG_DATA *)(address+sizeof(STORAGE_RECORD))));
}

static UINT8 Storage_LoadConfig(CONFIG_DATA *data)
{
    if (!s_config_address || !data) return 0U;
    memcpy(data,(const void *)(s_config_address+sizeof(STORAGE_RECORD)),sizeof(*data));
    return 1U;
}

static UINT8 Storage_SaveConfig(const CONFIG_DATA *data)
{
    UINT32 address=s_config_address, target, sequence=1U;
    UINT8 success;
    if (!Config_IsValid(data)) return 0U;
    if (address) {
        if (memcmp((const void *)(address+sizeof(STORAGE_RECORD)),data,sizeof(*data))==0)
            return 1U;
        sequence=((const STORAGE_RECORD *)address)->sequence+1U;
    }
    target=address==FLASH_CONFIG_A ? FLASH_CONFIG_B : FLASH_CONFIG_A;
    success=(UINT8)(Storage_Erase(target) &&
                    Storage_WriteRecord(target,STORAGE_CONFIG_MAGIC,sequence,data,sizeof(*data)));
    Storage_RecordResult(STORAGE_ERROR_CONFIG,success);
    if (success) s_config_address=target;
    else if (!address || !Storage_ConfigPageValid(address)) {
        s_config_address=0U;
        SystemError_SetActive(ERROR_EEPROM_STORE, 1U);
    }
    return success;
}

UINT16 StorageFlash_GetBaudMode(void)
{
    CONFIG_DATA config;
    return Storage_LoadConfig(&config) ? config.baud_mode : 1U;
}

UINT8 StorageFlash_SetBaudMode(UINT16 mode)
{
    CONFIG_DATA config;
    if (mode<1U || mode>3U || !Storage_LoadConfig(&config)) return 0U;
    config.baud_mode=mode;
    return Storage_SaveConfig(&config);
}

UINT8 StorageFlash_ReadSerialNumber(UINT8 *serial, UINT16 length)
{
    CONFIG_DATA config;
    if (!serial || length!=sizeof(config.serial) || !Storage_LoadConfig(&config) ||
        !config.identity_flags) return 0U;
    memcpy(serial,config.serial,length);
    return 1U;
}

UINT8 StorageFlash_WriteSerialNumber(const UINT8 *serial, UINT16 length)
{
    CONFIG_DATA config;
    if (!serial || length!=sizeof(config.serial) || !Storage_LoadConfig(&config)) return 0U;
    memcpy(config.serial,serial,length);
    config.identity_flags=CONFIG_SERIAL_PRESENT;
    return Storage_SaveConfig(&config);
}

UINT8 StorageFlash_ReadBatteryNumber(UINT8 number[BATTERY_NUMBER_LENGTH])
{
    CONFIG_DATA config;
    if (!number || !Storage_LoadConfig(&config)) return 0U;
    memcpy(number,config.battery_number,BATTERY_NUMBER_LENGTH);
    return 1U;
}

UINT8 StorageFlash_WriteBatteryNumber(const UINT8 number[BATTERY_NUMBER_LENGTH])
{
    CONFIG_DATA config;
    if (!number || !Storage_LoadConfig(&config)) return 0U;
    memcpy(config.battery_number,number,BATTERY_NUMBER_LENGTH);
    return Storage_SaveConfig(&config);
}

static UINT8 StorageFlash_IsAreaBlank(uint32_t addr, UINT16 length)
{
	UINT16 offset;

	for (offset = 0; offset < length; offset += 2)
	{
		if (FlashReadOneHalfWord(addr + offset) != 0xFFFF)
		{
			return 0;
		}
	}

	return 1;
}

/* The first write may be torn inside a half-word. Match the fixed header
 * sequence, allow the CRC/body to vary, and never rewrite a partial slot. */
static UINT8 Storage_FirstWriteInterrupted(UINT32 page, UINT32 other, UINT32 magic,
                                          UINT16 length)
{
    const STORAGE_RECORD *header=(const STORAGE_RECORD *)page;
    const UINT16 expected[]={ (UINT16)magic, (UINT16)(magic>>16), 1U, 0U, length };
    UINT16 offset, word;
    UINT8 incomplete=0U;

    if (!StorageFlash_IsAreaBlank(other,FLASH_STORAGE_PAGE_SIZE) ||
        !StorageFlash_IsAreaBlank(page+sizeof(*header)+length,
                                  FLASH_STORAGE_PAGE_SIZE-sizeof(*header)-length) ||
        header->commit==STORAGE_RECORD_COMMIT ||
        (header->commit & STORAGE_RECORD_COMMIT)!=STORAGE_RECORD_COMMIT)
        return 0U;

    for (offset=0U; offset<sizeof(expected); offset+=2U) {
        word=FlashReadOneHalfWord(page+offset);
        if (incomplete && word!=0xFFFFU) return 0U;
        if (word==expected[offset/2U]) continue;
        if ((word & expected[offset/2U])!=expected[offset/2U]) return 0U;
        incomplete=1U;
    }
    if (incomplete)
        return StorageFlash_IsAreaBlank(page+sizeof(expected),
                                         (UINT16)(sizeof(*header)+length-sizeof(expected)));
    if (header->format!=Storage_Format(magic))
        return (UINT8)(header->commit==0xFFFFU &&
            (header->format & Storage_Format(magic))==Storage_Format(magic) &&
            StorageFlash_IsAreaBlank(page+sizeof(*header),length));
    if (header->commit!=0xFFFFU)
        return (UINT8)(header->crc==Storage_RecordCrc(header,(const void *)(page+sizeof(*header))));
    return 1U;
}

#define STORAGE_STATE_SPAN (sizeof(STORAGE_RECORD)+sizeof(STORAGE_FLASH_SOC_DATA))
typedef char StorageStateSlotCheck[(STORAGE_STATE_SPAN==44U &&
                                     FLASH_STORAGE_PAGE_SIZE/STORAGE_STATE_SPAN==23U) ? 1 : -1];

static UINT8 Storage_SocValid(const STORAGE_FLASH_SOC_DATA *data)
{
    if (!data || !data->basis_as10 || data->basis_as10>65000UL*3600UL ||
        data->basis_as10%3600U || data->remaining_as10>data->basis_as10 ||
        data->discharged_remainder_as10>=data->basis_as10/100U ||
        data->low_entry_as10>data->basis_as10 ||
        (data->flags & ~SOC_SNAPSHOT_MANUAL_OVERRIDE)) return 0U;
    if (!data->low_entry_as10)
        return (UINT8)(!data->low_context_start_mv && !data->low_context_afe_uv_mv &&
                       !data->low_context_series_count);
    return (UINT8)(data->low_context_series_count>=5U && data->low_context_series_count<=16U &&
        data->low_context_start_mv<=5000U &&
        data->low_context_afe_uv_mv<data->low_context_start_mv);
}

static UINT32 Storage_StateLatest(void)
{
    UINT32 page, address, latest=0U;
    for (page=FLASH_STATE_A; page<FLASH_STATE_A+2U*FLASH_STORAGE_PAGE_SIZE; page+=FLASH_STORAGE_PAGE_SIZE) {
        for (address=page; address+STORAGE_STATE_SPAN<=page+FLASH_STORAGE_PAGE_SIZE;
             address+=STORAGE_STATE_SPAN) {
            if (Storage_RecordValid(address,STORAGE_STATE_MAGIC,sizeof(STORAGE_FLASH_SOC_DATA)) &&
                Storage_SocValid((const STORAGE_FLASH_SOC_DATA *)(address+sizeof(STORAGE_RECORD))) &&
                (!latest || Storage_Newer(((const STORAGE_RECORD *)address)->sequence,
                                         ((const STORAGE_RECORD *)latest)->sequence))) latest=address;
        }
    }
    return latest;
}

UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data)
{
    UINT32 latest=Storage_StateLatest();
    if (!data) return 0U;
    if (!latest) {
        if (!StorageFlash_IsAreaBlank(FLASH_STATE_A,2U*FLASH_STORAGE_PAGE_SIZE))
            StorageFlash_ReportSocFailure();
        return 0U;
    }
    memcpy(data,(const void *)(latest+sizeof(STORAGE_RECORD)),sizeof(*data));
    return 1U;
}

UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data)
{
    UINT32 latest, page, address, next, sequence=1U;
    UINT8 success;
    if (!Storage_SocValid(data)) return 0U;
    latest=Storage_StateLatest();
    page=latest ? latest & ~(FLASH_STORAGE_PAGE_SIZE-1U) : FLASH_STATE_A;
    if (latest) {
        if (!memcmp((const void *)(latest+sizeof(STORAGE_RECORD)),data,sizeof(*data))) {
            Storage_RecordResult(STORAGE_ERROR_SOC,1U);
            return 1U;
        }
        sequence=((const STORAGE_RECORD *)latest)->sequence+1U;
    }
    next=page;
    for (address=page; address+STORAGE_STATE_SPAN<=page+FLASH_STORAGE_PAGE_SIZE;
         address+=STORAGE_STATE_SPAN)
        if (!StorageFlash_IsAreaBlank(address,STORAGE_STATE_SPAN)) next=address+STORAGE_STATE_SPAN;
    if (next+STORAGE_STATE_SPAN>page+FLASH_STORAGE_PAGE_SIZE) {
        next=page==FLASH_STATE_A ? FLASH_STATE_B : FLASH_STATE_A;
        if (!Storage_Erase(next)) {
            StorageFlash_ReportSocFailure();
            return 0U;
        }
    }
    success=Storage_WriteRecord(next,STORAGE_STATE_MAGIC,sequence,data,sizeof(*data));
    Storage_RecordResult(STORAGE_ERROR_SOC,success);
    return success;
}

UINT8 StorageFlash_SaveAfeData(const UINT16 *values, UINT16 word_count)
{
    CONFIG_DATA config;
    if (!values || word_count!=FLASH_STORAGE_AFE_WORD_COUNT || !Storage_LoadConfig(&config)) return 0U;
    Config_PackAfe(&config,values);
    return Storage_SaveConfig(&config);
}

/* Each page starts with a committed checkpoint. This also preserves all 100
 * entries when repeated power cuts leave many incomplete append slots. */
#define STORAGE_LOG_MAGIC 0x4C4F4732UL
#define STORAGE_LOG_CLEAR 0xFFFFU
typedef struct { UINT8 point, reserved, records[100][2]; } STORAGE_LOG_CHECKPOINT;
#define STORAGE_LOG_START (sizeof(STORAGE_RECORD)+sizeof(STORAGE_LOG_CHECKPOINT))
typedef struct { UINT16 data, crc, commit; } STORAGE_LOG_ENTRY;
typedef char StorageLogCapacityCheck[((FLASH_STORAGE_PAGE_SIZE-STORAGE_LOG_START)/
                      sizeof(STORAGE_LOG_ENTRY)>FLASH_STORAGE_LOG_RECORD_COUNT) ? 1 : -1];

static UINT32 Storage_LogLatestPage(void)
{
    return Storage_SelectPair(FLASH_LOG_A,FLASH_LOG_B,STORAGE_LOG_MAGIC,sizeof(STORAGE_LOG_CHECKPOINT));
}

static UINT8 Storage_LogEntryValid(const STORAGE_LOG_ENTRY *entry)
{
    return (UINT8)(entry->commit==STORAGE_RECORD_COMMIT &&
        entry->crc==Storage_CrcUpdate(0xFFFFU,(const UINT8 *)&entry->data,2U));
}

static void Storage_LogReplay(UINT32 page, UINT8 *point, UINT8 records[100][2])
{
    UINT32 address;
    for (address=page+STORAGE_LOG_START;
         address+sizeof(STORAGE_LOG_ENTRY)<=page+FLASH_STORAGE_PAGE_SIZE;
         address+=sizeof(STORAGE_LOG_ENTRY)) {
        const STORAGE_LOG_ENTRY *entry=(const STORAGE_LOG_ENTRY *)address;
        if (!Storage_LogEntryValid(entry)) continue;
        if (entry->data==STORAGE_LOG_CLEAR) { memset(records,0,200U); *point=0U; }
        else {
            if (*point>=100U) *point=0U;
            records[*point][0]=(UINT8)entry->data;
            records[*point][1]=(UINT8)(entry->data>>8);
            ++*point;
        }
    }
}

UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[100][2])
{
    UINT32 latest=Storage_LogLatestPage();
    const STORAGE_LOG_CHECKPOINT *checkpoint;
    if (!point || !records) return 0U;
    *point=0U; memset(records,0,200U);
    if (!latest) return 1U;
    checkpoint=(const STORAGE_LOG_CHECKPOINT *)(latest+sizeof(STORAGE_RECORD));
    if (checkpoint->point>100U) return 0U;
    *point=checkpoint->point;
    memcpy(records,checkpoint->records,200U);
    Storage_LogReplay(latest,point,records);
    return 1U;
}

static UINT8 Storage_LogAppend(UINT16 data)
{
    UINT32 page=Storage_LogLatestPage(), address, next, sequence=1U;
    STORAGE_LOG_CHECKPOINT checkpoint;
    STORAGE_LOG_ENTRY entry;
    UINT8 result=0U;

    if (!page) {
        page=FLASH_LOG_A;
        memset(&checkpoint,0,sizeof(checkpoint));
        if (!Storage_Erase(page) || !Storage_WriteRecord(page,STORAGE_LOG_MAGIC,sequence,&checkpoint,sizeof(checkpoint))) goto done;
    }
    next=page+STORAGE_LOG_START;
    for (address=next; address+sizeof(entry)<=page+FLASH_STORAGE_PAGE_SIZE; address+=sizeof(entry))
        if (!StorageFlash_IsAreaBlank(address,sizeof(entry))) next=address+sizeof(entry);
    if (next+sizeof(entry)>page+FLASH_STORAGE_PAGE_SIZE) {
        sequence=((const STORAGE_RECORD *)page)->sequence+1U;
        memset(&checkpoint,0,sizeof(checkpoint));
        if (!StorageFlash_LoadLogData(&checkpoint.point,checkpoint.records)) goto done;
        page=page==FLASH_LOG_A ? FLASH_LOG_B : FLASH_LOG_A;
        if (!Storage_Erase(page) || !Storage_WriteRecord(page,STORAGE_LOG_MAGIC,sequence,&checkpoint,sizeof(checkpoint))) goto done;
        next=page+STORAGE_LOG_START;
    }
    entry.data=data; entry.crc=Storage_CrcUpdate(0xFFFFU,(const UINT8 *)&data,2U);
    entry.commit=STORAGE_RECORD_COMMIT;
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    (void)FlashProgramBytesVerified(next,(const UINT8 *)&entry,sizeof(entry));
    FLASH_Lock();
    result=(UINT8)(Storage_LogEntryValid((const STORAGE_LOG_ENTRY *)next) &&
                  memcmp((const void *)next,&entry,sizeof(entry))==0);
done:

    Storage_RecordResult(STORAGE_ERROR_LOG, result);
    return result;
}

UINT8 StorageFlash_AppendLog(UINT8 event, UINT8 delta)
{
    if (event==0xFFU || delta>171U) return 0U;
    return Storage_LogAppend((UINT16)(event | ((UINT16)delta<<8)));
}

UINT8 StorageFlash_ClearLog(void) { return Storage_LogAppend(STORAGE_LOG_CLEAR); }

/* Lifetime statistics have their own pages and never depend on the log ring.
 * Falling edges must also be stored, so a continuous fault is not counted again
 * after reset or the customer's clear command. */
#define STORAGE_STATS_MAGIC 0x53545331UL
#define STORAGE_STATS_FAULT_BITS 0x03FFU
#define STORAGE_STATS_RETRY_TICKS 100U
enum { STATS_FAULT_MASK=1, STATS_BOOT, STATS_CLEAR };
typedef struct {
    UINT32 count[FLASH_STATISTICS_COUNT];
    UINT16 active_faults;
    UINT16 reserved;
} STORAGE_STATS_DATA;
typedef struct {
    UINT8 type, reserved;
    UINT16 value, crc, commit;
} STORAGE_STATS_ENTRY;
typedef struct {
    STORAGE_STATS_DATA data;
    UINT32 last_attempt_tick;
    UINT8 available, dirty;
} STORAGE_STATISTICS;
static STORAGE_STATISTICS s_statistics;
typedef char StorageStatsEntrySizeCheck[(sizeof(STORAGE_STATS_ENTRY)==8U) ? 1 : -1];

static UINT32 Storage_StatsPage(void)
{
    return Storage_SelectPair(FLASH_STATS_A,FLASH_STATS_B,STORAGE_STATS_MAGIC,sizeof(STORAGE_STATS_DATA));
}

static void Storage_StatsIncrement(UINT32 *count)
{
    if (*count!=0xFFFFFFFFUL) ++*count;
}

static void Storage_StatsApply(STORAGE_STATS_DATA *data, UINT8 type, UINT16 value)
{
    UINT8 i;
    if (type==STATS_FAULT_MASK) {
        UINT16 rising=(UINT16)(value & (UINT16)~data->active_faults);
        for (i=0U; i<FLASH_STATISTICS_COUNT-1U; ++i)
            if (rising & (1U<<i)) Storage_StatsIncrement(&data->count[i]);
        data->active_faults=value;
    } else if (type==STATS_BOOT) Storage_StatsIncrement(&data->count[10]);
    else if (type==STATS_CLEAR) memset(data->count,0,10U*sizeof(UINT32));
}

static UINT8 Storage_StatsEntryValid(const STORAGE_STATS_ENTRY *entry)
{
    return (UINT8)(entry->commit==STORAGE_RECORD_COMMIT && entry->reserved==0U &&
        entry->crc==Storage_CrcUpdate(0xFFFFU,(const UINT8 *)entry,4U) &&
        ((entry->type==STATS_FAULT_MASK && (entry->value & ~STORAGE_STATS_FAULT_BITS)==0U) ||
         ((entry->type==STATS_BOOT || entry->type==STATS_CLEAR) && entry->value==0U)));
}

static UINT8 Storage_StatsReplay(UINT32 page, STORAGE_STATISTICS *runtime)
{
    UINT32 address;
    memcpy(&runtime->data,(const void *)(page+sizeof(STORAGE_RECORD)),sizeof(runtime->data));
    if (runtime->data.active_faults & ~STORAGE_STATS_FAULT_BITS) return 0U;
    for (address=page+sizeof(STORAGE_RECORD)+sizeof(STORAGE_STATS_DATA);
         address+sizeof(STORAGE_STATS_ENTRY)<=page+FLASH_STORAGE_PAGE_SIZE;
         address+=sizeof(STORAGE_STATS_ENTRY)) {
        const STORAGE_STATS_ENTRY *entry=(const STORAGE_STATS_ENTRY *)address;
        if (entry->commit!=STORAGE_RECORD_COMMIT) continue; /* incomplete append */
        if (!Storage_StatsEntryValid(entry)) return 0U; /* damaged committed data */
        Storage_StatsApply(&runtime->data,entry->type,entry->value);
    }
    return 1U;
}

static UINT8 Storage_SaveStatistics(UINT8 type, UINT16 value)
{
    UINT32 page=Storage_StatsPage(), address, next=0U, sequence=1U;
    STORAGE_STATS_ENTRY entry;
    UINT8 result=0U;
    if (page) {
        sequence=((const STORAGE_RECORD *)page)->sequence+1U;
        next=page+sizeof(STORAGE_RECORD)+sizeof(STORAGE_STATS_DATA);
        for (address=next; address+sizeof(entry)<=page+FLASH_STORAGE_PAGE_SIZE; address+=sizeof(entry))
            if (!StorageFlash_IsAreaBlank(address,sizeof(entry))) next=address+sizeof(entry);
    }
    s_statistics.last_attempt_tick=SysTime_Get10msTickCount();

    /* RAM already includes the requested change. A checkpoint after an
     * uncertain write avoids replaying a delta twice or losing earlier faults. */
    if (!page || s_statistics.dirty || next+sizeof(entry)>page+FLASH_STORAGE_PAGE_SIZE) {
        address=page==FLASH_STATS_A ? FLASH_STATS_B : FLASH_STATS_A;
        result=(UINT8)(Storage_Erase(address) && Storage_WriteRecord(address,STORAGE_STATS_MAGIC,
                            sequence,&s_statistics.data,sizeof(s_statistics.data)));
    } else {
        entry.type=type; entry.reserved=0U; entry.value=value;
        entry.crc=Storage_CrcUpdate(0xFFFFU,(const UINT8 *)&entry,4U);
        entry.commit=STORAGE_RECORD_COMMIT;
        FLASH_Unlock();
        FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
        (void)FlashProgramBytesVerified(next,(const UINT8 *)&entry,sizeof(entry));
        FLASH_Lock();
        result=(UINT8)(Storage_StatsEntryValid((const STORAGE_STATS_ENTRY *)next) &&
                       memcmp((const void *)next,&entry,sizeof(entry))==0);
    }

    s_statistics.dirty=(UINT8)!result;
    Storage_RecordResult(STORAGE_ERROR_STATS, result);
    return result;
}

/* Recognize only a prefix of our known first initialization write. This allows
 * a first-install power cut to resume, without treating arbitrary damaged
 * lifetime data or an incompatible format as an empty statistics area. */
static UINT8 Storage_StatsInitialWriteInterrupted(void)
{
    STORAGE_RECORD header;
    STORAGE_STATS_DATA initial;
    const UINT16 *expected, *actual;
    UINT16 i, value;
    UINT8 blank_seen=0U;
    if (!StorageFlash_IsAreaBlank(FLASH_STATS_B,FLASH_STORAGE_PAGE_SIZE) ||
        FlashReadOneHalfWord(FLASH_STATS_A+14U)!=0xFFFFU ||
        !StorageFlash_IsAreaBlank(FLASH_STATS_A+sizeof(header)+sizeof(initial),
            FLASH_STORAGE_PAGE_SIZE-sizeof(header)-sizeof(initial))) return 0U;
    memset(&initial,0,sizeof(initial)); initial.count[10]=1U;
    header.magic=STORAGE_STATS_MAGIC; header.sequence=1U; header.length=sizeof(initial);
    header.format=STORAGE_RECORD_FORMAT; header.commit=0xFFFFU;
    header.crc=Storage_RecordCrc(&header,&initial);
    for (i=0U; i<7U+sizeof(initial)/2U; ++i) {
        if (i<7U) { expected=(const UINT16 *)&header+i; actual=(const UINT16 *)FLASH_STATS_A+i; }
        else { expected=(const UINT16 *)&initial+(i-7U); actual=(const UINT16 *)(FLASH_STATS_A+sizeof(header))+(i-7U); }
        value=*actual;
        if (value==0xFFFFU) blank_seen=1U;
        else if (blank_seen || value!=*expected) return 0U;
    }
    return 1U;
}

void StorageFlash_InitStatistics(UINT32 reset_cause, UINT16 sleep_flag)
{
    UINT32 page;
    UINT8 sleep_reset=(UINT8)((reset_cause & RCC_CSR_SFTRSTF)!=0U &&
        (reset_cause & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF | RCC_CSR_PORRSTF | RCC_CSR_LPWRRSTF))==0U &&
        (sleep_flag==FLASH_NORMAL_SLEEP_VALUE || sleep_flag==FLASH_HICCUP_SLEEP_VALUE ||
         sleep_flag==FLASH_DEEP_SLEEP_VALUE || sleep_flag==FLASH_SLEEP_CHARGER_WAKE_VALUE ||
         sleep_flag==FLASH_UNDERVOLTAGE_SLEEP_VALUE));
    memset(&s_statistics,0,sizeof(s_statistics));
    if (*((volatile UINT16 *)FLASH_SIZE_REG_ADDR)<128U) goto damaged;
    page=Storage_StatsPage();
    if (page) {
        if (!Storage_StatsReplay(page,&s_statistics)) goto damaged;
        s_statistics.available=1U;
        Storage_RecordResult(STORAGE_ERROR_STATS, 1U);
        if (!sleep_reset) {
            Storage_StatsApply(&s_statistics.data,STATS_BOOT,0U);
            (void)Storage_SaveStatistics(STATS_BOOT,0U);
        }
    } else if ((StorageFlash_IsAreaBlank(FLASH_STATS_A,FLASH_STORAGE_PAGE_SIZE) &&
                StorageFlash_IsAreaBlank(FLASH_STATS_B,FLASH_STORAGE_PAGE_SIZE)) ||
               Storage_StatsInitialWriteInterrupted()) {
        s_statistics.available=1U;
        Storage_RecordResult(STORAGE_ERROR_STATS, 1U);
        s_statistics.data.count[10]=1U;
        (void)Storage_SaveStatistics(STATS_BOOT,0U);
    } else goto damaged;
    return;
damaged:
    Storage_RecordResult(STORAGE_ERROR_STATS, 0U);
}

void StorageFlash_UpdateFaultStatistics(UINT16 active_faults)
{
    if (!s_statistics.available || (active_faults & ~STORAGE_STATS_FAULT_BITS)!=0U ||
        active_faults==s_statistics.data.active_faults) return;
    Storage_StatsApply(&s_statistics.data,STATS_FAULT_MASK,active_faults);
    if (!s_statistics.dirty) (void)Storage_SaveStatistics(STATS_FAULT_MASK,active_faults);
}

UINT8 StorageFlash_ReadStatistics(UINT32 counts[FLASH_STATISTICS_COUNT])
{
    if (!counts || !s_statistics.available) return 0U;
    memcpy(counts,s_statistics.data.count,sizeof(s_statistics.data.count));
    return 1U;
}

UINT8 StorageFlash_ClearFaultStatistics(void)
{
    STORAGE_STATS_DATA previous;
    if (!s_statistics.available) return 0U;
    previous=s_statistics.data;
    Storage_StatsApply(&s_statistics.data,STATS_CLEAR,0U);
    if (Storage_SaveStatistics(STATS_CLEAR,0U)) return 1U;
    s_statistics.data=previous;
    return 0U;
}

void StorageFlash_StatisticsTask(void)
{
    if (s_statistics.available && s_statistics.dirty &&
        (UINT32)(SysTime_Get10msTickCount()-s_statistics.last_attempt_tick)>=STORAGE_STATS_RETRY_TICKS)
        (void)Storage_SaveStatistics(0U,0U);
}

void StorageFlash_FlushStatistics(void)
{
    if (s_statistics.available && s_statistics.dirty) (void)Storage_SaveStatistics(0U,0U);
}

UINT8 StorageFlash_SaveParameters(void)
{
    CONFIG_DATA config;
    if (!Storage_LoadConfig(&config)) return 0U;
    Config_CaptureParameters(&config);
    return Storage_SaveConfig(&config);
}

UINT8 StorageFlash_ConfigRestartPending(void)
{
    return s_config_restart_pending;
}

UINT8 StorageFlash_ResetConfig(void)
{
    CONFIG_DATA config, previous;
    Config_BuildDefaults(&config);
    if (Storage_LoadConfig(&previous)) {
        config.chg_k_q10=previous.chg_k_q10;
        config.chg_b_q10_a=previous.chg_b_q10_a;
        config.dsg_k_q10=previous.dsg_k_q10;
        config.dsg_b_q10_a=previous.dsg_b_q10_a;
        config.identity_flags=previous.identity_flags;
        config.baud_mode=previous.baud_mode;
        memcpy(config.serial,previous.serial,sizeof(config.serial));
        memcpy(config.battery_number,previous.battery_number,sizeof(config.battery_number));
    }
    if (!Storage_SaveConfig(&config)) return 0U;
    s_config_restart_pending=1U;
    close_ctlc();
    (void)Fault_ApplyMosPermits(0U,0U);
    return 1U;
}

UINT8 StorageFlash_InitParameters(void)
{
    CONFIG_DATA config;
    UINT8 a, b;
    s_config_address=0U;
    s_config_restart_pending=0U;
    if (*((volatile UINT16 *)FLASH_SIZE_REG_ADDR)<128U) goto failed;
    a=Storage_ConfigPageValid(FLASH_CONFIG_A);
    b=Storage_ConfigPageValid(FLASH_CONFIG_B);
    if (a && b)
        s_config_address=Storage_SelectPair(FLASH_CONFIG_A,FLASH_CONFIG_B,STORAGE_CONFIG_MAGIC,sizeof(config));
    else if (a || b) s_config_address=a ? FLASH_CONFIG_A : FLASH_CONFIG_B;
    if (!Storage_LoadConfig(&config)) {
        Config_BuildDefaults(&config);
        if (!(StorageFlash_IsAreaBlank(FLASH_CONFIG_A,2U*FLASH_STORAGE_PAGE_SIZE) ||
              Storage_FirstWriteInterrupted(FLASH_CONFIG_A,FLASH_CONFIG_B,
                                            STORAGE_CONFIG_MAGIC,sizeof(config))) ||
            !Storage_SaveConfig(&config)) goto failed;
    }
    Config_Apply(&config);
    SystemError_SetActive(ERROR_EEPROM_STORE,0U);
    Storage_RecordResult(STORAGE_ERROR_CONFIG,1U);
    ReadEEPROM_EventRecord_Parameters();
    return 1U;
failed:
    SystemError_SetActive(ERROR_EEPROM_STORE,1U);
    Storage_RecordResult(STORAGE_ERROR_CONFIG,0U);
    return 0U;
}

/* App-to-IAP mailbox. */
static UINT16 FlashReadOneHalfWord(UINT32 faddr)
{
	return *(vu16 *)faddr;
}

static volatile APP_UPGRADE_MAILBOX *AppUpgrade_Mailbox(void)
{
	return (volatile APP_UPGRADE_MAILBOX *)APP_UPGRADE_MAILBOX_ADDR;
}

static UINT32 AppUpgrade_MailboxCrc(UINT32 magic, UINT32 request)
{
	return magic ^ request ^ 0xA5A55A5A;
}

static UINT8 AppUpgrade_IsIapRequested(void)
{
	volatile APP_UPGRADE_MAILBOX *mailbox;

	mailbox = AppUpgrade_Mailbox();
	if ((mailbox->magic != APP_UPGRADE_MAILBOX_MAGIC) ||
		(mailbox->magic_inv != (UINT32)~APP_UPGRADE_MAILBOX_MAGIC) ||
		(mailbox->request != APP_UPGRADE_MAILBOX_REQUEST) ||
		(mailbox->request_inv != (UINT32)~APP_UPGRADE_MAILBOX_REQUEST) ||
		(mailbox->crc != AppUpgrade_MailboxCrc(APP_UPGRADE_MAILBOX_MAGIC, APP_UPGRADE_MAILBOX_REQUEST)))
	{
		return 0U;
	}

	return 1U;
}

UINT8 AppUpgrade_RequestIap(void)
{
	volatile APP_UPGRADE_MAILBOX *mailbox;

	mailbox = AppUpgrade_Mailbox();
	mailbox->magic = APP_UPGRADE_MAILBOX_MAGIC;
	mailbox->magic_inv = (UINT32)~APP_UPGRADE_MAILBOX_MAGIC;
	mailbox->request = APP_UPGRADE_MAILBOX_REQUEST;
	mailbox->request_inv = (UINT32)~APP_UPGRADE_MAILBOX_REQUEST;
	mailbox->crc = AppUpgrade_MailboxCrc(APP_UPGRADE_MAILBOX_MAGIC, APP_UPGRADE_MAILBOX_REQUEST);

	return AppUpgrade_IsIapRequested();
}

void App_FlashUpdate(void)
{
	if (u8FlashUpdateFlag)
	{
		/* Hardware CTL remains low through the IAP transition. */
		close_ctlc();
		if (!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE)) {
			(void)SH367309_DriverMos_Ctrl(GPIO_CHG, 0);
			(void)SH367309_DriverMos_Ctrl(GPIO_DSG, 0);
		}
        if (u8FlashUpdateFlag==APP_RESTART_CONFIG) AppUpgrade_Mailbox()->magic=0U;
        Feed_IWatchDog;
        if (!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE)) (void)SOC_SaveSnapshot();
        StorageFlash_FlushStatistics();
        __delay_ms(10);
		u8FlashUpdateFlag = 0;
		__disable_fault_irq();
		MCU_RESET();
	}
}
