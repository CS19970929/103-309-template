#include "main.h"
#include "BuildId.h"

#define FLASH_STORAGE_MAGIC_SN ((UINT32)0x534E3031)
#define FLASH_STORAGE_MAGIC_SOC ((UINT32)0x534F4333)
#define FLASH_STORAGE_MAGIC_AFE ((UINT32)0x41464532)
#define FLASH_STORAGE_MAGIC_RW_PARAM ((UINT32)0x52575032)
#define FLASH_STORAGE_VERSION 2U
#define FLASH_SIZE_REG_ADDR ((UINT32)0x1FFFF7E0)
#define APP_UPGRADE_MAILBOX_ADDR ((UINT32)0x20004FE0)
#define APP_UPGRADE_MAILBOX_MAGIC ((UINT32)0x49415031)
#define APP_UPGRADE_MAILBOX_REQUEST ((UINT32)0x5AA55AA5)
#if PROJECT_CFG_REFRESH_DEFAULTS && C073_BUILD_ID == 0
#error A Git build ID is required when refreshing defaults
#endif

typedef struct {
    UINT32 magic;
    UINT32 sequence;
    UINT16 length;
    UINT16 version;
    UINT16 crc;
    UINT16 reserved;
} STORAGE_FLASH_HEADER;
typedef struct {
    UINT32 refresh_id;
    UINT16 values[FLASH_STORAGE_AFE_WORD_COUNT];
} AfeRecord;
typedef struct {
    UINT32 magic, magic_inv, request, request_inv, crc;
} APP_UPGRADE_MAILBOX;

/* One commit halfword, sequence, CRC, and legacy two-byte event. */
#define LOG_COMMIT ((UINT16)0x4C32U)
#define LOG_CLEAR ((UINT16)0xFFFFU)
typedef struct { UINT16 seq, value, crc, commit; } FLASH_LOG_ENTRY;
typedef char LogEntrySizeCheck[(sizeof(FLASH_LOG_ENTRY)==8U)?1:-1];
typedef char StorageHeaderSizeCheck[(sizeof(STORAGE_FLASH_HEADER)==16U)?1:-1];
typedef char StoragePageSizeCheck[(FLASH_STORAGE_PAGE_SIZE==1024U)?1:-1];

static volatile UINT8 s_busy;
static UINT8 s_iap_requested;
static UINT32 s_iap_start_tick;
#define IAP_ACK_TIMEOUT_TICKS 50U /* 500 ms */
static UINT32 s_afe_refresh_id, s_rw_refresh_id;

static UINT8 flash_available(void)
{
    UINT16 kb = *(volatile const UINT16 *)FLASH_SIZE_REG_ADDR;
    return kb >= 128U && kb != 0xFFFFU;
}

static UINT8 storage_error(void)
{
    System_ERROR_UserCallback(ERROR_EEPROM_STORE);
    return 0U;
}

static void StorageFlash_BeginWrite(void) { s_busy=1U; }
static void StorageFlash_EndWrite(void) { s_busy=0U; }
UINT8 StorageFlash_IsBusy(void) { return s_busy; }

static UINT16 crc_update(UINT16 crc, const UINT8 *data, UINT16 length)
{
    UINT16 i;
    UINT8 bit;
    for (i=0U; i<length; ++i) {
        crc ^= data[i];
        for (bit=0U; bit<8U; ++bit)
            crc = (crc&1U) ? (UINT16)((crc>>1)^0xA001U) : (UINT16)(crc>>1);
    }
    return crc;
}

static UINT16 StorageFlash_CalcCrc(const UINT8 *data, UINT16 length)
{
    return crc_update(0xFFFFU,data,length);
}

static UINT8 storage_page_allowed(uint32_t page)
{
    return page==FLASH_ADDR_STORAGE_AFE_SLOT_A || page==FLASH_ADDR_STORAGE_AFE_SLOT_B ||
           page==FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A || page==FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B ||
           page==FLASH_ADDR_STORAGE_SOC_SLOT_A || page==FLASH_ADDR_STORAGE_SOC_SLOT_B ||
           page==FLASH_ADDR_STORAGE_LOG_SLOT_A || page==FLASH_ADDR_STORAGE_LOG_SLOT_B ||
           page==FLASH_ADDR_STORAGE_SN_SLOT_A || page==FLASH_ADDR_STORAGE_SN_SLOT_B;
}

static UINT8 StorageFlash_IsAreaBlank(uint32_t addr, UINT16 length)
{
    UINT16 i;
    for (i=0U; i<length; i+=2U)
        if (*(volatile const UINT16 *)(addr+i)!=0xFFFFU) return 0U;
    return 1U;
}

static FLASH_Status FlashErasePageVerified(uint32_t page)
{
    UINT8 retry;
    if (!flash_available() || !storage_page_allowed(page)) return FLASH_ERROR_PG;
    for (retry=0U; retry<3U; ++retry) {
        FLASH_ClearFlag(FLASH_FLAG_EOP|FLASH_FLAG_PGERR|FLASH_FLAG_WRPRTERR);
        if (FLASH_ErasePage(page)==FLASH_COMPLETE &&
            StorageFlash_IsAreaBlank(page,(UINT16)FLASH_STORAGE_PAGE_SIZE)) return FLASH_COMPLETE;
    }
    return FLASH_ERROR_PG;
}

static FLASH_Status FlashProgramHalfWordVerified(uint32_t addr, UINT16 word)
{
    uint32_t page = addr & ~(FLASH_STORAGE_PAGE_SIZE-1U);
    if (!flash_available() || (addr&1U) || !storage_page_allowed(page)) return FLASH_ERROR_PG;
    if (word==0xFFFFU) return *(volatile const UINT16 *)addr==word?FLASH_COMPLETE:FLASH_ERROR_PG;
    if (FLASH_ProgramHalfWord(addr,word)!=FLASH_COMPLETE) return FLASH_ERROR_PG;
    return *(volatile const UINT16 *)addr==word?FLASH_COMPLETE:FLASH_ERROR_PG;
}

static FLASH_Status FlashProgramBytesVerified(uint32_t addr, const UINT8 *data, UINT16 length)
{
    UINT16 i;
    for (i=0U; i<length; i+=2U) {
        UINT16 word = (UINT16)(data[i] | ((UINT16)(i+1U<length?data[i+1U]:0xFFU)<<8));
        if (FlashProgramHalfWordVerified(addr+i,word)!=FLASH_COMPLETE) return FLASH_ERROR_PG;
    }
    return FLASH_COMPLETE;
}

typedef struct {
    uint32_t latest, sequence, next[2];
    UINT8 page;
} JournalScan;

static UINT8 seq_newer(UINT32 a, UINT32 b)
{
    UINT32 diff=a-b;
    return diff!=0U && diff<0x80000000UL;
}

static UINT16 record_span(UINT16 length)
{
    return (UINT16)((sizeof(STORAGE_FLASH_HEADER)+length+3U)&~3U);
}

static UINT16 record_crc(const STORAGE_FLASH_HEADER *header, const UINT8 *payload)
{
    UINT16 crc=StorageFlash_CalcCrc((const UINT8 *)&header->sequence,8U);
    return crc_update(crc,payload,header->length);
}

static UINT8 record_valid(uint32_t addr, UINT32 magic, UINT16 length)
{
    const STORAGE_FLASH_HEADER *header=(const STORAGE_FLASH_HEADER *)addr;
    return header->magic==magic && header->version==FLASH_STORAGE_VERSION &&
           header->length==length &&
           header->crc==record_crc(header,(const UINT8 *)(addr+sizeof(*header)));
}

static JournalScan journal_scan(const uint32_t pages[2], UINT32 magic, UINT16 length)
{
    JournalScan s={0};
    UINT16 span=record_span(length);
    UINT8 page;
    uint32_t addr;
    for (page=0U; page<2U; ++page) {
        s.next[page]=pages[page];
        for (addr=pages[page]; addr+span<=pages[page]+FLASH_STORAGE_PAGE_SIZE; addr+=span) {
            const STORAGE_FLASH_HEADER *header=(const STORAGE_FLASH_HEADER *)addr;
            if (!StorageFlash_IsAreaBlank(addr,span)) s.next[page]=addr+span;
            if (record_valid(addr,magic,length) &&
                (!s.latest || seq_newer(header->sequence,s.sequence))) {
                s.latest=addr;
                s.sequence=header->sequence;
                s.page=page;
            }
        }
    }
    return s;
}

static UINT8 journal_load(const uint32_t pages[2], UINT32 magic, void *data, UINT16 length)
{
    JournalScan s;
    if (!data || !flash_available() || !length || record_span(length)>FLASH_STORAGE_PAGE_SIZE) return 0U;
    s=journal_scan(pages,magic,length);
    if (!s.latest) return 0U;
    memcpy(data,(const void *)(s.latest+sizeof(STORAGE_FLASH_HEADER)),length);
    return 1U;
}

static UINT8 journal_save(const uint32_t pages[2], UINT32 magic, const void *data, UINT16 length)
{
    JournalScan s;
    STORAGE_FLASH_HEADER header;
    uint32_t addr;
    UINT8 page, erase=0U;
    FLASH_Status result=FLASH_COMPLETE;
    if (!data || !flash_available() || !length || record_span(length)>FLASH_STORAGE_PAGE_SIZE)
        return storage_error();
    s=journal_scan(pages,magic,length);
    if (s.latest && !memcmp(data,(const void *)(s.latest+sizeof(header)),length)) return 1U;
    page=s.latest?s.page:0U;
    addr=s.next[page];
    if (!s.latest) {
        addr=pages[page];
        erase=!StorageFlash_IsAreaBlank(addr,(UINT16)FLASH_STORAGE_PAGE_SIZE);
    } else if (addr+record_span(length)>pages[page]+FLASH_STORAGE_PAGE_SIZE) {
        page^=1U;
        addr=pages[page];
        erase=1U; /* Retain the old committed page until the new record is valid. */
    }
    header.magic=magic;
    header.sequence=s.latest?s.sequence+1U:0U;
    header.length=length;
    header.version=FLASH_STORAGE_VERSION;
    header.crc=record_crc(&header,(const UINT8 *)data);
    header.reserved=0xFFFFU;
    StorageFlash_BeginWrite();
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP|FLASH_FLAG_PGERR|FLASH_FLAG_WRPRTERR);
    if (erase) result=FlashErasePageVerified(pages[page]);
    if (result==FLASH_COMPLETE)
        result=FlashProgramBytesVerified(addr+4U,(const UINT8 *)&header+4U,(UINT16)(sizeof(header)-4U));
    if (result==FLASH_COMPLETE)
        result=FlashProgramBytesVerified(addr+sizeof(header),(const UINT8 *)data,length);
    /* A record is visible only after its magic is fully committed. */
    if (result==FLASH_COMPLETE)
        result=FlashProgramBytesVerified(addr,(const UINT8 *)&header.magic,4U);
    FLASH_Lock();
    StorageFlash_EndWrite();
    if (result!=FLASH_COMPLETE || !record_valid(addr,magic,length) ||
        ((const STORAGE_FLASH_HEADER *)addr)->sequence!=header.sequence ||
        memcmp(data,(const void *)(addr+sizeof(header)),length))
        return storage_error();
    return 1U;
}

static const uint32_t afe_pages[2]={FLASH_ADDR_STORAGE_AFE_SLOT_A,FLASH_ADDR_STORAGE_AFE_SLOT_B};
static const uint32_t rw_pages[2]={FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A,FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B};
static const uint32_t soc_pages[2]={FLASH_ADDR_STORAGE_SOC_SLOT_A,FLASH_ADDR_STORAGE_SOC_SLOT_B};

static const uint32_t sn_pages[2]={FLASH_ADDR_STORAGE_SN_SLOT_A,FLASH_ADDR_STORAGE_SN_SLOT_B};

UINT8 StorageFlash_LoadSerial(UINT8 *data, UINT16 length)
{
    if (length != PRODUCT_ID_LENGTH_MAX) return 0U;
    return journal_load(sn_pages,FLASH_STORAGE_MAGIC_SN,data,length);
}

UINT8 StorageFlash_SaveSerial(const UINT8 *data, UINT16 length)
{
    if (length != PRODUCT_ID_LENGTH_MAX) return 0U;
    return journal_save(sn_pages,FLASH_STORAGE_MAGIC_SN,data,length);
}

static UINT32 refresh_receipt(UINT32 previous)
{
    return PROJECT_CFG_REFRESH_DEFAULTS?C073_BUILD_ID:previous;
}

static UINT8 refresh_required(UINT32 stored)
{
    return PROJECT_CFG_REFRESH_DEFAULTS && stored!=C073_BUILD_ID;
}

UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data)
{
    return journal_load(soc_pages,FLASH_STORAGE_MAGIC_SOC,data,(UINT16)sizeof(*data));
}

UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data)
{
    return journal_save(soc_pages,FLASH_STORAGE_MAGIC_SOC,data,(UINT16)sizeof(*data));
}

UINT8 StorageFlash_LoadAfeData(UINT16 *values, UINT16 word_count)
{
    AfeRecord data;
    if (!values || word_count!=FLASH_STORAGE_AFE_WORD_COUNT ||
        !journal_load(afe_pages,FLASH_STORAGE_MAGIC_AFE,&data,(UINT16)sizeof(data))) return 0U;
    s_afe_refresh_id=data.refresh_id;
    if (refresh_required(data.refresh_id)) return 0U;
    memcpy(values,data.values,sizeof(data.values));
    return 1U;
}

UINT8 StorageFlash_SaveAfeData(const UINT16 *values, UINT16 word_count)
{
    AfeRecord data={0};
    if (!values || word_count!=FLASH_STORAGE_AFE_WORD_COUNT) return storage_error();
    data.refresh_id=refresh_receipt(s_afe_refresh_id);
    memcpy(data.values,values,sizeof(data.values));
    if (!journal_save(afe_pages,FLASH_STORAGE_MAGIC_AFE,&data,(UINT16)sizeof(data))) return 0U;
    s_afe_refresh_id=data.refresh_id;
    return 1U;
}

UINT8 StorageFlash_LoadRwParamData(STORAGE_FLASH_RW_PARAM_DATA *data)
{
    if (!journal_load(rw_pages,FLASH_STORAGE_MAGIC_RW_PARAM,data,(UINT16)sizeof(*data))) return 0U;
    s_rw_refresh_id=data->refresh_id;
    return !refresh_required(data->refresh_id);
}

UINT8 StorageFlash_SaveRwParamData(const STORAGE_FLASH_RW_PARAM_DATA *data)
{
    STORAGE_FLASH_RW_PARAM_DATA record;
    if (!data) return storage_error();
    record=*data;
    record.refresh_id=refresh_receipt(s_rw_refresh_id);
    if (!journal_save(rw_pages,FLASH_STORAGE_MAGIC_RW_PARAM,&record,(UINT16)sizeof(record))) return 0U;
    s_rw_refresh_id=record.refresh_id;
    return 1U;
}

static const uint32_t log_pages[2] = {
    FLASH_ADDR_STORAGE_LOG_SLOT_A, FLASH_ADDR_STORAGE_LOG_SLOT_B
};

typedef struct {
    UINT8 found;
    UINT8 page;
    UINT16 seq;
    uint32_t next[2];
} LogScan;

static UINT8 log_entry_valid(const FLASH_LOG_ENTRY *entry)
{
    return entry->commit == LOG_COMMIT &&
           StorageFlash_CalcCrc((const UINT8 *)entry, 4U) == entry->crc &&
           (entry->value == LOG_CLEAR ||
            ((entry->value & 0xFFU) > 0U && (entry->value & 0xFFU) < EVENT_NUM &&
             (entry->value >> 8) <= 171U));
}

static UINT8 log_seq_newer(UINT16 a, UINT16 b)
{
    UINT16 diff = (UINT16)(a-b);
    return diff != 0U && diff < 0x8000U;
}

static LogScan log_scan(void)
{
    LogScan s = {0};
    UINT8 page;
    uint32_t addr;
    for (page=0U; page<2U; ++page) {
        s.next[page] = log_pages[page];
        for (addr=log_pages[page]; addr+sizeof(FLASH_LOG_ENTRY)<=log_pages[page]+FLASH_STORAGE_PAGE_SIZE;
             addr+=sizeof(FLASH_LOG_ENTRY)) {
            const FLASH_LOG_ENTRY *entry = (const FLASH_LOG_ENTRY *)addr;
            /* Do not overwrite a torn slot, even if it precedes another blank slot. */
            if (!StorageFlash_IsAreaBlank(addr, (UINT16)sizeof(*entry)))
                s.next[page] = addr+sizeof(*entry);
            if (log_entry_valid(entry) && (!s.found || log_seq_newer(entry->seq,s.seq))) {
                s.found=1U;
                s.page=page;
                s.seq=entry->seq;
            }
        }
    }
    return s;
}

UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[FLASH_STORAGE_LOG_RECORD_COUNT][2])
{
    LogScan scan;
    UINT16 words[FLASH_STORAGE_LOG_RECORD_COUNT];
    UINT8 present[FLASH_STORAGE_LOG_RECORD_COUNT] = {0};
    UINT16 clear_age = FLASH_STORAGE_LOG_RECORD_COUNT;
    UINT8 page;
    uint32_t addr;
    int age;
    if (point == 0 || records == 0) return 0U;
    *point=0U;
    memset(records,0,FLASH_STORAGE_LOG_RECORD_COUNT*2U);
    if (!flash_available()) return 0U;
    scan=log_scan();
    if (!scan.found) return 1U;
    for (page=0U; page<2U; ++page) {
        for (addr=log_pages[page]; addr+sizeof(FLASH_LOG_ENTRY)<=log_pages[page]+FLASH_STORAGE_PAGE_SIZE;
             addr+=sizeof(FLASH_LOG_ENTRY)) {
            const FLASH_LOG_ENTRY *entry=(const FLASH_LOG_ENTRY *)addr;
            UINT16 distance;
            if (!log_entry_valid(entry)) continue;
            distance=(UINT16)(scan.seq-entry->seq);
            if (distance>=FLASH_STORAGE_LOG_RECORD_COUNT) continue;
            if (entry->value==LOG_CLEAR) {
                if (distance<clear_age) clear_age=distance;
            } else {
                words[distance]=entry->value;
                present[distance]=1U;
            }
        }
    }
    for (age=(int)clear_age-1; age>=0; --age) {
        if (!present[age]) continue;
        records[*point][0]=(UINT8)words[age];
        records[*point][1]=(UINT8)(words[age]>>8);
        ++*point;
    }
    if (*point==FLASH_STORAGE_LOG_RECORD_COUNT) *point=0U;
    return 1U;
}

static UINT8 log_append_word(UINT16 value)
{
    LogScan scan;
    if (!flash_available()) return storage_error();
    scan=log_scan();
    FLASH_LOG_ENTRY entry;
    UINT8 page=scan.found?scan.page:0U;
    UINT8 erase=0U;
    uint32_t addr=scan.next[page];
    FLASH_Status result=FLASH_COMPLETE;
    if (!scan.found) {
        addr=log_pages[page];
        erase=1U;
    } else if (addr+sizeof(entry)>log_pages[page]+FLASH_STORAGE_PAGE_SIZE) {
        page^=1U;
        addr=log_pages[page];
        erase=1U;
    }
    entry.seq=scan.found?(UINT16)(scan.seq+1U):0U;
    entry.value=value;
    entry.crc=StorageFlash_CalcCrc((const UINT8 *)&entry,4U);
    entry.commit=LOG_COMMIT;
    StorageFlash_BeginWrite();
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP|FLASH_FLAG_PGERR|FLASH_FLAG_WRPRTERR);
    if (erase) result=FlashErasePageVerified(log_pages[page]);
    if (result==FLASH_COMPLETE) result=FlashProgramBytesVerified(addr,(const UINT8 *)&entry,6U);
    if (result==FLASH_COMPLETE) result=FlashProgramHalfWordVerified(addr+6U,LOG_COMMIT);
    FLASH_Lock();
    StorageFlash_EndWrite();
    if (result!=FLASH_COMPLETE || !log_entry_valid((const FLASH_LOG_ENTRY *)addr) ||
        memcmp((const void *)addr,&entry,sizeof(entry))!=0) {
        System_ERROR_UserCallback(ERROR_EEPROM_STORE);
        return 0U;
    }
    return 1U;
}

UINT8 StorageFlash_AppendLog(UINT8 event, UINT8 delta)
{
    if (event==0U || event>=EVENT_NUM || delta>171U) return 0U;
    return log_append_word((UINT16)(event | ((UINT16)delta<<8)));
}

UINT8 StorageFlash_ClearLog(void)
{
    /* A committed clear marker is atomic; older events are ignored on boot. */
    return log_append_word(LOG_CLEAR);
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

	if (!AppUpgrade_IsIapRequested()) return 0U;
	if (!s_iap_requested) s_iap_start_tick=SysTime_Get10msTickCount();
	s_iap_requested=1U;
	return 1U;
}

UINT8 AppUpgrade_IsPending(void)
{
    return s_iap_requested || u8FlashUpdateFlag || u8FlashUpdateE2PROM;
}

void StorageFlash_PrintBootCheck(void)
{
    printf("[FLASH_BOOT] storage=%u build=%08lX refresh=%u\r\n",
           flash_available(), (unsigned long)C073_BUILD_ID, PROJECT_CFG_REFRESH_DEFAULTS);
}

void App_FlashUpdate(void)
{
    if (!AppUpgrade_IsPending()) return;
    if (!s_iap_requested && !AppUpgrade_RequestIap()) return;
    /* Normal ACK completion is preferred; a lost TX interrupt must not
     * block a valid upgrade request forever. */
    if (!u8FlashUpdateFlag &&
        (UINT32)(SysTime_Get10msTickCount()-s_iap_start_tick)<IAP_ACK_TIMEOUT_TICKS)
        return;

    (void)AFE_SetBalance(0U);
    SH367309_DriverMos_Ctrl(GPIO_CHG,0U);
    SH367309_DriverMos_Ctrl(GPIO_DSG,0U);
    Feed_IWatchDog;
    /* Independent best-effort checkpoints, never a gate to IAP. */
    (void)SOC_SaveSnapshotBeforeSleep();
    Feed_IWatchDog;
    (void)LogRecord_Flush();
    Feed_IWatchDog;
    u8FlashUpdateFlag=0U;
    u8FlashUpdateE2PROM=0U;
    __disable_fault_irq();
    MCU_RESET();
}

void APP_To_IAP_Jump(void)
{
    if (AppUpgrade_RequestIap()) {
        u8FlashUpdateFlag=1U;
        App_FlashUpdate();
    }
}

void InitAreaSelect(void)
{
    if (AppUpgrade_IsIapRequested()) {
        __disable_fault_irq();
        MCU_RESET();
    }
}
