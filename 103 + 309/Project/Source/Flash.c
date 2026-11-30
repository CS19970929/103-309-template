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
static CONFIG_DATA s_config_current;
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
#define STORAGE_CONFIG_MAGIC  0x43464732UL
#define STORAGE_SNAPSHOT_FORMAT 0x5303U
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
    if (magic==STORAGE_CONFIG_MAGIC) return STORAGE_SNAPSHOT_FORMAT;
    return magic==STORAGE_STATE_MAGIC ? STORAGE_CORE_FORMAT : STORAGE_RECORD_FORMAT;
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

static UINT8 Storage_HasCapacity(void)
{
    return (UINT8)(*((volatile const UINT16 *)FLASH_SIZE_REG_ADDR) == 128U);
}

static UINT8 Storage_AddressValid(UINT32 address, UINT32 length)
{
    return (UINT8)(Storage_HasCapacity() &&
                   address>=FLASH_STORAGE_BEGIN && address<FLASH_STORAGE_END &&
                   length<=FLASH_STORAGE_PAGE_SIZE-(address & (FLASH_STORAGE_PAGE_SIZE-1U)) &&
                   (address & 1U)==0U);
}

static UINT8 Storage_Erase(UINT32 address)
{
    FLASH_Status result;
    if (!Storage_HasCapacity() ||
        address<FLASH_STORAGE_BEGIN || address>FLASH_STORAGE_END-FLASH_STORAGE_PAGE_SIZE ||
        (address & (FLASH_STORAGE_PAGE_SIZE-1U))!=0U)
        return 0U;
    Feed_IWatchDog;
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
    Feed_IWatchDog;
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

/* Four product-owned areas store complete, fixed-size snapshots. Each
 * slot starts on a 32-bit boundary for safe mapped reads of the payload. */
typedef struct {
    UINT32 page_a;
    UINT32 magic;
    UINT16 length;
    UINT8 slots;
    UINT8 (*valid_payload)(const void *payload);
} STORAGE_AREA;

#define STORAGE_SLOT_SIZE(length) ((sizeof(STORAGE_RECORD) + (length) + 3U) & ~3U)
#define STORAGE_SLOTS_PER_PAGE(length) (FLASH_STORAGE_PAGE_SIZE / STORAGE_SLOT_SIZE(length))

static UINT32 Storage_FindSnapshot(const STORAGE_AREA *area)
{
    UINT32 page, slot, latest = 0U;
    UINT32 span = STORAGE_SLOT_SIZE(area->length);

    for (page = area->page_a; page < area->page_a + 2U * FLASH_STORAGE_PAGE_SIZE;
         page += FLASH_STORAGE_PAGE_SIZE)
    {
        for (slot = page; slot < page + area->slots * span; slot += span)
        {
            if (Storage_RecordValid(slot, area->magic, area->length) &&
                area->valid_payload((const void *)(slot + sizeof(STORAGE_RECORD))) &&
                (!latest || Storage_Newer(((const STORAGE_RECORD *)slot)->sequence,
                                          ((const STORAGE_RECORD *)latest)->sequence)))
                latest = slot;
        }
    }
    return latest;
}

static UINT32 Storage_SaveSnapshot(const STORAGE_AREA *area, UINT32 latest, const void *payload)
{
    UINT32 span = STORAGE_SLOT_SIZE(area->length);
    UINT32 page, slot, sequence = 1U;

    if (!Storage_AddressValid(area->page_a, span))
        return 0U;
    if (latest)
    {
        if (!memcmp((const void *)(latest + sizeof(STORAGE_RECORD)), payload, area->length))
            return latest;
        sequence = ((const STORAGE_RECORD *)latest)->sequence + 1U;
        page = latest & ~(FLASH_STORAGE_PAGE_SIZE - 1U);
        for (slot = latest + span; slot < page + area->slots * span; slot += span)
        {
            if (StorageFlash_IsAreaBlank(slot, (UINT16)span))
                return Storage_WriteRecord(slot, area->magic, sequence, payload, area->length) ? slot : 0U;
        }
        /* Keep the last committed snapshot while preparing the other page. */
        page = page == area->page_a ? page + FLASH_STORAGE_PAGE_SIZE : area->page_a;
    }
    else
        page = area->page_a;

    if (!StorageFlash_IsAreaBlank(page, FLASH_STORAGE_PAGE_SIZE) && !Storage_Erase(page))
        return 0U;
    return Storage_WriteRecord(page, area->magic, sequence, payload, area->length) ? page : 0U;
}

static UINT8 Storage_ConfigValid(const void *payload)
{
    return Config_IsValid((const CONFIG_DATA *)payload);
}

static const STORAGE_AREA s_config_area = {
    FLASH_CONFIG_A, STORAGE_CONFIG_MAGIC, sizeof(CONFIG_DATA), 1U, Storage_ConfigValid
};

static UINT8 Storage_LoadConfig(CONFIG_DATA *data)
{
    if (!s_config_address || !data) return 0U;
    *data=s_config_current;
    return 1U;
}

static UINT8 Storage_SaveConfig(const CONFIG_DATA *data)
{
    UINT32 previous, saved;

    if (!Config_IsValid(data))
        return 0U;

    previous = Storage_FindSnapshot(&s_config_area);
    saved = Storage_SaveSnapshot(&s_config_area, previous, data);
    Storage_RecordResult(STORAGE_ERROR_CONFIG, (UINT8)(saved != 0U));
    if (saved)
    {
        s_config_address = saved;
        s_config_current = *data;
        return 1U;
    }

    /* Keep operating only if Flash still backs the parameters running in RAM. */
    if (!previous || !s_config_address ||
        memcmp((const void *)(previous + sizeof(STORAGE_RECORD)), &s_config_current, sizeof(*data)))
    {
        s_config_address = 0U;
        SystemError_SetActive(ERROR_EEPROM_STORE, 1U);
    }
    return 0U;
}

UINT16 StorageFlash_GetBaudMode(void)
{
    return s_config_address ? s_config_current.baud_mode : 1U;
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
    if (!serial || length != sizeof(s_config_current.serial) || !s_config_address ||
        !s_config_current.identity_flags) return 0U;
    memcpy(serial, s_config_current.serial, length);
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
    if (!number || !s_config_address) return 0U;
    memcpy(number, s_config_current.battery_number, BATTERY_NUMBER_LENGTH);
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

	if (!Storage_HasCapacity() || addr < FLASH_STORAGE_BEGIN ||
	    addr >= FLASH_STORAGE_END || length > FLASH_STORAGE_END - addr)
		return 0U;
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

/* Journal entries keep their existing byte layout. The final half-word is
 * the commit marker, so a torn or failed write never consumes a record. */
static UINT8 Storage_NewerCheckpointDamaged(UINT32 current, UINT32 other,
                                             UINT32 magic, UINT16 length)
{
    const STORAGE_RECORD *candidate=(const STORAGE_RECORD *)other;
    return (UINT8)(candidate->commit==STORAGE_RECORD_COMMIT &&
        candidate->magic==magic && candidate->format==Storage_Format(magic) &&
        candidate->length==length && !Storage_RecordValid(other,magic,length) &&
        Storage_Newer(candidate->sequence,((const STORAGE_RECORD *)current)->sequence));
}

static UINT8 Storage_WriteAppend(UINT32 address, const void *entry, UINT16 size)
{
    if (!Storage_AddressValid(address,size) || !StorageFlash_IsAreaBlank(address,size))
        return 0U;
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    (void)FlashProgramBytesVerified(address,(const UINT8 *)entry,size);
    FLASH_Lock();
    return (UINT8)(memcmp((const void *)address,entry,size)==0);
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

static UINT8 Storage_LogReplay(UINT32 page, UINT8 *point, UINT8 records[100][2])
{
    UINT32 address;
    for (address=page+STORAGE_LOG_START;
         address+sizeof(STORAGE_LOG_ENTRY)<=page+FLASH_STORAGE_PAGE_SIZE;
         address+=sizeof(STORAGE_LOG_ENTRY)) {
        const STORAGE_LOG_ENTRY *entry=(const STORAGE_LOG_ENTRY *)address;
        if (entry->commit!=STORAGE_RECORD_COMMIT) continue;
        if (!Storage_LogEntryValid(entry)) return 0U;
        if (entry->data!=STORAGE_LOG_CLEAR &&
            (!(entry->data & 0xFFU) || (entry->data & 0xFFU)>=EVENT_NUM ||
             (entry->data>>8)>171U)) return 0U;
        if (entry->data==STORAGE_LOG_CLEAR) { memset(records,0,200U); *point=0U; }
        else {
            if (*point>=100U) *point=0U;
            records[*point][0]=(UINT8)entry->data;
            records[*point][1]=(UINT8)(entry->data>>8);
            ++*point;
        }
    }
    return 1U;
}

static UINT8 s_log_damaged;

UINT8 StorageFlash_IsLogReadable(void)
{
    return (UINT8)!s_log_damaged;
}

static UINT8 Storage_LogCanInitialize(void)
{
    return (UINT8)(StorageFlash_IsAreaBlank(FLASH_LOG_A,2U*FLASH_STORAGE_PAGE_SIZE) ||
        Storage_FirstWriteInterrupted(FLASH_LOG_A,FLASH_LOG_B,STORAGE_LOG_MAGIC,
                                      sizeof(STORAGE_LOG_CHECKPOINT)));
}

UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[100][2])
{
    UINT32 latest=Storage_LogLatestPage();
    const STORAGE_LOG_CHECKPOINT *checkpoint;
    UINT16 i;
    if (!point || !records) return 0U;
    *point=0U; memset(records,0,200U);
    if (!latest) {
        if (!Storage_LogCanInitialize()) goto damaged;
    } else {
        UINT32 other=latest==FLASH_LOG_A ? FLASH_LOG_B : FLASH_LOG_A;
        if (Storage_NewerCheckpointDamaged(latest,other,STORAGE_LOG_MAGIC,
                                           sizeof(STORAGE_LOG_CHECKPOINT))) goto damaged;
        checkpoint=(const STORAGE_LOG_CHECKPOINT *)(latest+sizeof(STORAGE_RECORD));
        if (checkpoint->point>100U || checkpoint->reserved) goto damaged;
        for (i=0U; i<100U; ++i)
            if (checkpoint->records[i][0]>=EVENT_NUM || checkpoint->records[i][1]>171U ||
                (!checkpoint->records[i][0] && checkpoint->records[i][1])) goto damaged;
        *point=checkpoint->point;
        memcpy(records,checkpoint->records,200U);
        if (!Storage_LogReplay(latest,point,records)) goto damaged;
    }
    s_log_damaged=0U;
    return 1U;
damaged:
    s_log_damaged=1U;
    Storage_RecordResult(STORAGE_ERROR_LOG,0U);
    return 0U;
}

static UINT8 Storage_LogAppend(UINT16 data)
{
    UINT32 page=Storage_LogLatestPage(), address, next, sequence=1U;
    STORAGE_LOG_CHECKPOINT checkpoint;
    STORAGE_LOG_ENTRY entry;
    UINT8 result=0U;

    if (s_log_damaged || !page) {
        if (data!=STORAGE_LOG_CLEAR && (s_log_damaged || !Storage_LogCanInitialize())) {
            s_log_damaged=1U;
            goto done;
        }
        if (page) sequence=((const STORAGE_RECORD *)page)->sequence+1U;
        page=page==FLASH_LOG_A ? FLASH_LOG_B : FLASH_LOG_A;
        memset(&checkpoint,0,sizeof(checkpoint));
        if (!Storage_Erase(page) ||
            !Storage_WriteRecord(page,STORAGE_LOG_MAGIC,sequence,&checkpoint,sizeof(checkpoint))) goto done;
        s_log_damaged=0U;
        if (data==STORAGE_LOG_CLEAR) { result=1U; goto done; }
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
    result=Storage_WriteAppend(next,&entry,sizeof(entry));
done:

    Storage_RecordResult(STORAGE_ERROR_LOG, result);
    return result;
}

UINT8 StorageFlash_AppendLog(UINT8 event, UINT8 delta)
{
    if (event==0U || event>=EVENT_NUM || delta>171U) return 0U;
    return Storage_LogAppend((UINT16)(event | ((UINT16)delta<<8)));
}

UINT8 StorageFlash_ClearLog(void) { return Storage_LogAppend(STORAGE_LOG_CLEAR); }

/* Lifetime statistics have their own pages and never depend on the log ring.
 * Falling edges must also be stored, so a continuous fault is not counted again
 * after reset or the customer's clear command. */
#define STORAGE_STATS_MAGIC 0x53545331UL
#define STORAGE_STATS_FAULT_BITS 0x03FFU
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
        result=Storage_WriteAppend(next,&entry,sizeof(entry));
    }

    s_statistics.dirty=(UINT8)!result;
    Storage_RecordResult(STORAGE_ERROR_STATS, result);
    return result;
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
    if (!Storage_HasCapacity()) goto damaged;
    page=Storage_StatsPage();
    if (page) {
        UINT32 other=page==FLASH_STATS_A ? FLASH_STATS_B : FLASH_STATS_A;
        if (Storage_NewerCheckpointDamaged(page,other,STORAGE_STATS_MAGIC,sizeof(STORAGE_STATS_DATA)) ||
            !Storage_StatsReplay(page,&s_statistics)) goto damaged;
        s_statistics.available=1U;
        Storage_RecordResult(STORAGE_ERROR_STATS, 1U);
        if (!sleep_reset) {
            Storage_StatsApply(&s_statistics.data,STATS_BOOT,0U);
            (void)Storage_SaveStatistics(STATS_BOOT,0U);
        }
    } else if ((StorageFlash_IsAreaBlank(FLASH_STATS_A,FLASH_STORAGE_PAGE_SIZE) &&
                StorageFlash_IsAreaBlank(FLASH_STATS_B,FLASH_STORAGE_PAGE_SIZE)) ||
               Storage_FirstWriteInterrupted(FLASH_STATS_A,FLASH_STATS_B,STORAGE_STATS_MAGIC,
                                             sizeof(STORAGE_STATS_DATA))) {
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
    if (!counts || !s_statistics.available || s_statistics.dirty) return 0U;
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
    CONFIG_DATA config;
    Config_BuildDefaults(&config);
    if (s_config_address) {
        config.chg_k_q10 = s_config_current.chg_k_q10;
        config.chg_b_q10_a = s_config_current.chg_b_q10_a;
        config.dsg_k_q10 = s_config_current.dsg_k_q10;
        config.dsg_b_q10_a = s_config_current.dsg_b_q10_a;
        config.identity_flags = s_config_current.identity_flags;
        config.baud_mode = s_config_current.baud_mode;
        memcpy(config.serial, s_config_current.serial, sizeof(config.serial));
        memcpy(config.battery_number, s_config_current.battery_number, sizeof(config.battery_number));
    }
    if (!Storage_SaveConfig(&config)) return 0U;
    s_config_restart_pending=1U;
    close_ctlc();
    (void)Fault_ApplyMosPermits(0U,0U);
    return 1U;
}

UINT8 StorageFlash_InitParameters(void)
{
    CONFIG_DATA defaults;

    s_config_restart_pending = 0U;
    s_config_address = Storage_FindSnapshot(&s_config_area);
    if (s_config_address)
    {
        memcpy(&s_config_current, (const void *)(s_config_address + sizeof(STORAGE_RECORD)),
               sizeof(s_config_current));
    }
    else
    {
        Config_BuildDefaults(&defaults);
        if (!Storage_SaveConfig(&defaults))
            return 0U;
    }

    Config_Apply(&s_config_current);
    SystemError_SetActive(ERROR_EEPROM_STORE, 0U);
    Storage_RecordResult(STORAGE_ERROR_CONFIG, 1U);
    return 1U;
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
