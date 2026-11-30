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
#define STORAGE_RECORD_COMMIT 0xA55AU
#define STORAGE_CONFIG_MAGIC  0x43464732UL
#define STORAGE_SNAPSHOT_FORMAT 0x5303U
#define STORAGE_SOC_MAGIC     0x534F4332UL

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
    UINT32 delta = a - b;
    return (UINT8)(delta != 0U && delta < 0x80000000UL);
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
    return (UINT8)(h->magic==magic && h->format==STORAGE_SNAPSHOT_FORMAT &&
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
    h.format=STORAGE_SNAPSHOT_FORMAT; h.commit=0xFFFFU;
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

static UINT8 Storage_IsNewerSlot(UINT32 candidate, UINT32 current)
{
    return (UINT8)(!current || Storage_Newer(((const STORAGE_RECORD *)candidate)->sequence,
                                            ((const STORAGE_RECORD *)current)->sequence));
}

static UINT32 Storage_FindSnapshot(const STORAGE_AREA *area, UINT8 *damaged)
{
    UINT32 page, slot, latest = 0U, rejected = 0U;
    UINT32 span = STORAGE_SLOT_SIZE(area->length);

    if (!Storage_HasCapacity())
    {
        if (damaged) *damaged = 1U;
        return 0U;
    }
    for (page = area->page_a; page < area->page_a + 2U * FLASH_STORAGE_PAGE_SIZE;
         page += FLASH_STORAGE_PAGE_SIZE)
    {
        for (slot = page; slot < page + area->slots * span; slot += span)
        {
            const STORAGE_RECORD *header = (const STORAGE_RECORD *)slot;
            if (header->commit != STORAGE_RECORD_COMMIT ||
                (header->magic != area->magic &&
                 (header->format != STORAGE_SNAPSHOT_FORMAT || header->length != area->length)))
                continue;
            if (Storage_RecordValid(slot, area->magic, area->length) &&
                area->valid_payload((const void *)(slot + sizeof(STORAGE_RECORD))))
            {
                if (Storage_IsNewerSlot(slot, latest))
                    latest = slot;
            }
            else if (damaged && Storage_IsNewerSlot(slot, rejected))
                rejected = slot;
        }
    }
    if (damaged)
        *damaged = (UINT8)(rejected && Storage_IsNewerSlot(rejected, latest));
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

    previous = Storage_FindSnapshot(&s_config_area, 0);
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

static UINT8 Storage_SocValid(const void *payload)
{
    const STORAGE_FLASH_SOC_DATA *data = (const STORAGE_FLASH_SOC_DATA *)payload;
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

static const STORAGE_AREA s_soc_area = {
    FLASH_STATE_A, STORAGE_SOC_MAGIC, sizeof(STORAGE_FLASH_SOC_DATA),
    STORAGE_SLOTS_PER_PAGE(sizeof(STORAGE_FLASH_SOC_DATA)), Storage_SocValid
};

UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data)
{
    UINT8 damaged;
    UINT32 latest;

    if (!data)
        return 0U;
    latest = Storage_FindSnapshot(&s_soc_area, &damaged);
    if (damaged)
        StorageFlash_ReportSocFailure();
    if (!latest)
        return 0U;
    memcpy(data, (const void *)(latest + sizeof(STORAGE_RECORD)), sizeof(*data));
    return 1U;
}

UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data)
{
    UINT32 latest;
    UINT8 saved;

    if (!Storage_SocValid(data))
        return 0U;
    latest = Storage_FindSnapshot(&s_soc_area, 0);
    saved = (UINT8)(Storage_SaveSnapshot(&s_soc_area, latest, data) != 0U);
    Storage_RecordResult(STORAGE_ERROR_SOC, saved);
    return saved;
}

UINT8 StorageFlash_SaveAfeData(const UINT16 *values, UINT16 word_count)
{
    CONFIG_DATA config;
    if (!values || word_count!=FLASH_STORAGE_AFE_WORD_COUNT || !Storage_LoadConfig(&config)) return 0U;
    Config_PackAfe(&config,values);
    return Storage_SaveConfig(&config);
}

#define STORAGE_LOG_MAGIC 0x4C4F4733UL
#define STORAGE_STATS_MAGIC 0x53545332UL
#define STORAGE_STATS_FAULT_BITS 0x03FFU

static UINT8 Storage_LogValid(const void *payload)
{
    const STORAGE_FLASH_LOG_DATA *log = (const STORAGE_FLASH_LOG_DATA *)payload;
    UINT16 i;

    if (!log || log->next >= FLASH_STORAGE_LOG_RECORD_COUNT)
        return 0U;
    for (i = 0U; i < FLASH_STORAGE_LOG_RECORD_COUNT; ++i)
    {
        UINT8 event = log->records[i][0];
        UINT8 interval = log->records[i][1];
        if (event >= EVENT_NUM || interval > 171U || (!event && interval))
            return 0U;
    }
    return 1U;
}

static const STORAGE_AREA s_log_area = {
    FLASH_LOG_A, STORAGE_LOG_MAGIC, sizeof(STORAGE_FLASH_LOG_DATA),
    STORAGE_SLOTS_PER_PAGE(sizeof(STORAGE_FLASH_LOG_DATA)), Storage_LogValid
};

UINT8 StorageFlash_LoadLogData(STORAGE_FLASH_LOG_DATA *data)
{
    UINT8 damaged;
    UINT32 latest = Storage_FindSnapshot(&s_log_area, &damaged);

    Storage_RecordResult(STORAGE_ERROR_LOG, (UINT8)!damaged);
    if (!latest || !data)
        return 0U;
    memcpy(data, (const void *)(latest + sizeof(STORAGE_RECORD)), sizeof(*data));
    return 1U;
}

UINT8 StorageFlash_SaveLogData(const STORAGE_FLASH_LOG_DATA *data)
{
    UINT32 latest;
    UINT8 saved;

    if (!Storage_LogValid(data))
        return 0U;
    latest = Storage_FindSnapshot(&s_log_area, 0);
    saved = (UINT8)(Storage_SaveSnapshot(&s_log_area, latest, data) != 0U);
    Storage_RecordResult(STORAGE_ERROR_LOG, saved);
    return saved;
}

typedef struct {
    UINT32 count[FLASH_STATISTICS_COUNT];
    UINT16 active_faults;
    UINT16 reserved;
} STORAGE_STATS_DATA;

enum { STATS_UNAVAILABLE, STATS_SAVED, STATS_DIRTY };
static struct {
    STORAGE_STATS_DATA data;
    UINT8 state;
} s_statistics;

static UINT8 Storage_StatsValid(const void *payload)
{
    const STORAGE_STATS_DATA *stats = (const STORAGE_STATS_DATA *)payload;
    return (UINT8)(!(stats->active_faults & ~STORAGE_STATS_FAULT_BITS) && !stats->reserved);
}

static const STORAGE_AREA s_stats_area = {
    FLASH_STATS_A, STORAGE_STATS_MAGIC, sizeof(STORAGE_STATS_DATA),
    STORAGE_SLOTS_PER_PAGE(sizeof(STORAGE_STATS_DATA)), Storage_StatsValid
};

static UINT8 Storage_SaveStatistics(const STORAGE_STATS_DATA *data)
{
    UINT32 latest = Storage_FindSnapshot(&s_stats_area, 0);
    UINT8 saved = (UINT8)(Storage_SaveSnapshot(&s_stats_area, latest, data) != 0U);

    s_statistics.state = saved ? STATS_SAVED : STATS_DIRTY;
    Storage_RecordResult(STORAGE_ERROR_STATS, saved);
    return saved;
}

void StorageFlash_InitStatistics(UINT32 reset_cause, UINT16 sleep_flag)
{
    UINT8 damaged;
    UINT32 latest = Storage_FindSnapshot(&s_stats_area, &damaged);
    UINT8 sleep_reset = (UINT8)((reset_cause & RCC_CSR_SFTRSTF) != 0U &&
        (reset_cause & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF | RCC_CSR_PORRSTF | RCC_CSR_LPWRRSTF)) == 0U &&
        (sleep_flag == FLASH_NORMAL_SLEEP_VALUE || sleep_flag == FLASH_HICCUP_SLEEP_VALUE ||
         sleep_flag == FLASH_DEEP_SLEEP_VALUE || sleep_flag == FLASH_SLEEP_CHARGER_WAKE_VALUE ||
         sleep_flag == FLASH_UNDERVOLTAGE_SLEEP_VALUE));
    UINT32 *boots = &s_statistics.data.count[FLASH_STATISTICS_COUNT - 1U];

    memset(&s_statistics, 0, sizeof(s_statistics));
    Storage_RecordResult(STORAGE_ERROR_STATS, (UINT8)!damaged);
    if (damaged)
        return; /* A damaged committed count cannot be presented as a new lifetime. */
    if (latest)
        memcpy(&s_statistics.data, (const void *)(latest + sizeof(STORAGE_RECORD)), sizeof(s_statistics.data));

    s_statistics.state = STATS_SAVED;
    if ((!latest || !sleep_reset) && *boots != 0xFFFFFFFFUL)
    {
        ++*boots;
        (void)Storage_SaveStatistics(&s_statistics.data);
    }
}

void StorageFlash_UpdateFaultStatistics(UINT16 active_faults)
{
    UINT16 rising;
    UINT8 i;

    if (s_statistics.state == STATS_UNAVAILABLE ||
        (active_faults & ~STORAGE_STATS_FAULT_BITS) || active_faults == s_statistics.data.active_faults)
        return;

    rising = (UINT16)(active_faults & ~s_statistics.data.active_faults);
    for (i = 0U; i < FLASH_STATISTICS_COUNT - 1U; ++i)
        if ((rising & (1U << i)) && s_statistics.data.count[i] != 0xFFFFFFFFUL)
            ++s_statistics.data.count[i];

    /* Persist both edges so boot can distinguish a continuing fault. */
    s_statistics.data.active_faults = active_faults;
    if (s_statistics.state == STATS_SAVED)
        (void)Storage_SaveStatistics(&s_statistics.data);
}

UINT8 StorageFlash_ReadStatistics(UINT32 counts[FLASH_STATISTICS_COUNT])
{
    if (!counts || s_statistics.state != STATS_SAVED)
        return 0U;
    memcpy(counts, s_statistics.data.count, sizeof(s_statistics.data.count));
    return 1U;
}

UINT8 StorageFlash_ClearFaultStatistics(void)
{
    STORAGE_STATS_DATA cleared;

    if (s_statistics.state == STATS_UNAVAILABLE)
        return 0U;
    cleared = s_statistics.data;
    memset(cleared.count, 0, (FLASH_STATISTICS_COUNT - 1U) * sizeof(UINT32));
    if (!Storage_SaveStatistics(&cleared))
        return 0U;
    s_statistics.data = cleared;
    return 1U;
}

void StorageFlash_FlushStatistics(void)
{
    if (s_statistics.state == STATS_DIRTY)
        (void)Storage_SaveStatistics(&s_statistics.data);
}

UINT8 StorageFlash_SaveParameters(void)
{
    CONFIG_DATA config;
    if (!Storage_LoadConfig(&config)) return 0U;
    Config_CaptureParameters(&config);
    /* Commit the running SOC before changing its capacity basis. Boot can
     * rescale this snapshot with either CONFIG after an interrupted write. */
    if (config.capacity_deci_ah != s_config_current.capacity_deci_ah &&
        (!Config_IsValid(&config) || !SOC_SaveSnapshotWithLowContext(s_config_current.soc_low_mv)))
        return 0U;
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
    s_config_address = Storage_FindSnapshot(&s_config_area, 0);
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
    UINT8 restart = u8FlashUpdateFlag;

    if (!restart)
        return;

    /* Hardware CTL remains low through the IAP or configuration reset. */
    close_ctlc();
    if (restart == APP_RESTART_CONFIG)
        AppUpgrade_Mailbox()->magic = 0U;
    if (!SystemError_IsActive(ERROR_STATUS_EEPROM_STORE))
    {
        (void)Fault_ApplyMosPermits(0U, 0U);
        if (!SOC_SaveSnapshot())
            StorageFlash_ReportSocFailure();
    }
    LogRecord_Save();
    StorageFlash_FlushStatistics();
    Feed_IWatchDog;
    __delay_ms(10);
    u8FlashUpdateFlag = 0U;
    __disable_fault_irq();
    MCU_RESET();
}
