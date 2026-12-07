#include "main.h"

#define FLASH_STORAGE_MAGIC_SOC ((UINT32)0x534F4333)
#define FLASH_STORAGE_MAGIC_AFE ((UINT32)0x41464531)
#define FLASH_STORAGE_MAGIC_RW_PARAM ((UINT32)0x52575031)
#define FLASH_STORAGE_MAGIC_FACTORY_AGING ((UINT32)0x41474531)
#define FLASH_STORAGE_VERSION   ((UINT16)0x0001)
#define FLASH_SIZE_REG_ADDR     ((UINT32)0x1FFFF7E0)
#define FLASH_ERASE_RETRY_MAX   ((UINT8)3)
#define APP_UPGRADE_MAILBOX_ADDR ((UINT32)0x20004FE0)
#define APP_UPGRADE_MAILBOX_MAGIC ((UINT32)0x49415031)
#define APP_UPGRADE_MAILBOX_REQUEST ((UINT32)0x5AA55AA5)

typedef struct
{
	UINT32 magic;
	UINT16 version;
	UINT16 length;
	UINT32 sequence;
	UINT16 crc;
	UINT16 reserved;
} STORAGE_FLASH_HEADER;

/* Two existing log pages; 128 x 8-byte records per 1 KiB page.
 * CRC covers sequence+event; commit is programmed last. */
#define LOG_COMMIT ((UINT16)0x4C32U)
#define LOG_CLEAR ((UINT16)0xFFFFU)
typedef struct {
    UINT16 seq;
    UINT16 value;
    UINT16 crc;
    UINT16 commit;
} FLASH_LOG_ENTRY;
typedef char LogEntrySizeCheck[(sizeof(FLASH_LOG_ENTRY)==8U)?1:-1];

typedef struct
{
	UINT32 magic;
	UINT32 magic_inv;
	UINT32 request;
	UINT32 request_inv;
	UINT32 crc;
} APP_UPGRADE_MAILBOX;

typedef struct FLASH_RUNTIME_TAG
{
	volatile UINT8 busy;
} FLASH_RUNTIME;

static FLASH_RUNTIME s_flash;

static void StorageFlash_BeginWrite(void)
{
	s_flash.busy = 1U;
}

static void StorageFlash_EndWrite(void)
{
	s_flash.busy = 0U;
}

UINT8 StorageFlash_IsBusy(void)
{
	return s_flash.busy;
}

static UINT16 StorageFlash_CalcCrc(const UINT8 *data, UINT16 length)
{
	UINT16 crc = 0xFFFFU;
	UINT16 offset;
	UINT8 bit;

	if ((data == 0) || (length == 0))
	{
		return 0xFFFF;
	}

	/* RW parameters now exceed the UINT8 length accepted by Sci_CRC16RTU. */
	for (offset = 0; offset < length; ++offset)
	{
		crc ^= data[offset];
		for (bit = 0; bit < 8U; ++bit)
		{
			crc = (crc & 1U) ? (UINT16)((crc >> 1) ^ 0xA001U) : (UINT16)(crc >> 1);
		}
	}
	return crc;
}

static FLASH_Status FlashErasePageVerified(uint32_t page_addr)
{
	UINT32 offset;
	FLASH_Status result;

	result = FLASH_ErasePage(page_addr);
	if (result != FLASH_COMPLETE)
	{
		return result;
	}

	for (offset = 0; offset < FLASH_STORAGE_PAGE_SIZE; offset += 2)
	{
		if (FlashReadOneHalfWord(page_addr + offset) != 0xFFFF)
		{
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
		return result;
	}

	if (FlashReadOneHalfWord(addr) != data)
	{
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

static UINT16 StorageFlash_RecordSpan(UINT16 payload_length)
{
	UINT16 record_span;

	record_span = (UINT16)(sizeof(STORAGE_FLASH_HEADER) + payload_length);
	if (record_span & 0x0001)
	{
		record_span += 1;
	}

	return record_span;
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

static UINT8 StorageFlash_ReadSlot(uint32_t slot_addr,
								   UINT32 expect_magic,
								   UINT16 expect_length,
								   UINT8 *payload,
								   UINT32 *sequence)
{
	const STORAGE_FLASH_HEADER *header = (const STORAGE_FLASH_HEADER *)slot_addr;
	const UINT8 *payload_addr = (const UINT8 *)(slot_addr + sizeof(STORAGE_FLASH_HEADER));
	UINT16 crc;

	if ((header->magic != expect_magic) || (header->version != FLASH_STORAGE_VERSION) || (header->length != expect_length))
	{
		return 0;
	}

	crc = StorageFlash_CalcCrc(payload_addr, expect_length);
	if (crc != header->crc)
	{
		return 0;
	}

	if (payload != 0)
	{
		memcpy(payload, payload_addr, expect_length);
	}

	if (sequence != 0)
	{
		*sequence = header->sequence;
	}

	return 1;
}

static FLASH_Status StorageFlash_ProgramRecord(uint32_t record_addr,
											   UINT32 magic,
											   const UINT8 *payload,
											   UINT16 length,
											   UINT32 sequence)
{
	STORAGE_FLASH_HEADER header;
	FLASH_Status result;

	header.magic = magic;
	header.version = FLASH_STORAGE_VERSION;
	header.length = length;
	header.sequence = sequence;
	header.crc = StorageFlash_CalcCrc(payload, length);
	header.reserved = 0xFFFF;

	result = FlashProgramBytesVerified(record_addr, (const UINT8 *)&header, (UINT16)sizeof(header));
	if (result == FLASH_COMPLETE)
	{
		result = FlashProgramBytesVerified(record_addr + sizeof(header), payload, length);
	}

	return result;
}

static UINT8 StorageFlash_LoadPair(uint32_t slot_a,
								   uint32_t slot_b,
								   UINT32 expect_magic,
								   UINT16 expect_length,
								   UINT8 *payload)
{
	UINT8 buffer_a[sizeof(STORAGE_FLASH_RW_PARAM_DATA)];
	UINT8 buffer_b[sizeof(STORAGE_FLASH_RW_PARAM_DATA)];
	UINT8 *chosen = 0;
	UINT32 seq_a = 0;
	UINT32 seq_b = 0;
	UINT8 valid_a;
	UINT8 valid_b;

	if (expect_length > sizeof(buffer_a))
	{
		return 0;
	}

	valid_a = StorageFlash_ReadSlot(slot_a, expect_magic, expect_length, buffer_a, &seq_a);
	valid_b = StorageFlash_ReadSlot(slot_b, expect_magic, expect_length, buffer_b, &seq_b);

	if (!valid_a && !valid_b)
	{
		return 0;
	}

	if (valid_a && valid_b)
	{
		chosen = (seq_a >= seq_b) ? buffer_a : buffer_b;
	}
	else if (valid_a)
	{
		chosen = buffer_a;
	}
	else
	{
		chosen = buffer_b;
	}

	memcpy(payload, chosen, expect_length);
	return 1;
}

static FLASH_Status StorageFlash_WriteSlot(uint32_t slot_addr,
								   UINT32 magic,
								   const UINT8 *payload,
								   UINT16 length,
								   UINT32 sequence)
{
	FLASH_Status result;

	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

	result = FlashErasePageVerified(slot_addr);
	if (result == FLASH_COMPLETE)
	{
		result = StorageFlash_ProgramRecord(slot_addr, magic, payload, length, sequence);
	}

	FLASH_Lock();
	return result;
}

static UINT8 StorageFlash_SavePair(uint32_t slot_a,
								   uint32_t slot_b,
								   UINT32 magic,
								   const UINT8 *payload,
								   UINT16 length)
{
	UINT8 verify_buffer[sizeof(STORAGE_FLASH_RW_PARAM_DATA)];
	UINT8 valid_a;
	UINT8 valid_b;
	UINT32 seq_a = 0;
	UINT32 seq_b = 0;
	UINT32 next_sequence = 1;
	uint32_t target_slot = slot_a;
	FLASH_Status result;

	if (length > sizeof(verify_buffer))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	valid_a = StorageFlash_ReadSlot(slot_a, magic, length, verify_buffer, &seq_a);
	valid_b = StorageFlash_ReadSlot(slot_b, magic, length, verify_buffer, &seq_b);
	if ((magic == FLASH_STORAGE_MAGIC_RW_PARAM) &&
		(length == sizeof(STORAGE_FLASH_RW_PARAM_DATA)))
	{
		/* Preserve the latest old-format slot during the first upgraded write. */
		if (!valid_a)
		{
			valid_a = StorageFlash_ReadSlot(slot_a, magic, FLASH_STORAGE_RW_PARAM_LEGACY_SIZE, 0, &seq_a);
		}
		if (!valid_b)
		{
			valid_b = StorageFlash_ReadSlot(slot_b, magic, FLASH_STORAGE_RW_PARAM_LEGACY_SIZE, 0, &seq_b);
		}
	}

	if (valid_a && valid_b)
	{
		if (seq_a >= seq_b)
		{
			next_sequence = seq_a + 1;
			target_slot = slot_b;
		}
		else
		{
			next_sequence = seq_b + 1;
			target_slot = slot_a;
		}
	}
	else if (valid_a)
	{
		next_sequence = seq_a + 1;
		target_slot = slot_b;
	}
	else if (valid_b)
	{
		next_sequence = seq_b + 1;
		target_slot = slot_a;
	}

	result = StorageFlash_WriteSlot(target_slot, magic, payload, length, next_sequence);
	if (result != FLASH_COMPLETE)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	if (!StorageFlash_ReadSlot(target_slot, magic, length, verify_buffer, &seq_a))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	return 1;
}

static UINT8 StorageFlash_LoadJournalPage(uint32_t slot_addr,
										  UINT32 expect_magic,
										  UINT16 expect_length,
										  UINT8 *payload,
										  UINT32 *sequence,
										  UINT32 *next_addr)
{
	UINT8 temp_payload[256];
	UINT16 record_span;
	UINT32 offset;
	UINT32 record_addr;
	UINT32 latest_sequence = 0;
	UINT32 current_sequence = 0;
	UINT32 blank_addr = slot_addr + FLASH_STORAGE_PAGE_SIZE;
	UINT8 found = 0;

	if ((payload != 0) && (expect_length > sizeof(temp_payload)))
	{
		return 0;
	}

	record_span = StorageFlash_RecordSpan(expect_length);
	if (record_span > FLASH_STORAGE_PAGE_SIZE)
	{
		return 0;
	}

	for (offset = 0; (offset + record_span) <= FLASH_STORAGE_PAGE_SIZE; offset += record_span)
	{
		record_addr = slot_addr + offset;

		if (StorageFlash_IsAreaBlank(record_addr, record_span))
		{
			blank_addr = record_addr;
			break;
		}

		if (StorageFlash_ReadSlot(record_addr,
								  expect_magic,
								  expect_length,
								  payload != 0 ? temp_payload : 0,
								  &current_sequence))
		{
			if ((!found) || (current_sequence >= latest_sequence))
			{
				latest_sequence = current_sequence;
				found = 1;
				if (payload != 0)
				{
					memcpy(payload, temp_payload, expect_length);
				}
			}
		}
	}

	if (sequence != 0)
	{
		*sequence = found ? latest_sequence : 0;
	}

	if (next_addr != 0)
	{
		*next_addr = blank_addr;
	}

	return found;
}

static UINT8 StorageFlash_LoadJournalPair(uint32_t slot_a,
										  uint32_t slot_b,
										  UINT32 expect_magic,
										  UINT16 expect_length,
										  UINT8 *payload)
{
	UINT8 buffer_a[256];
	UINT8 buffer_b[256];
	UINT8 *chosen = 0;
	UINT32 seq_a = 0;
	UINT32 seq_b = 0;
	UINT8 valid_a;
	UINT8 valid_b;

	if (expect_length > sizeof(buffer_a))
	{
		return 0;
	}

	valid_a = StorageFlash_LoadJournalPage(slot_a, expect_magic, expect_length, buffer_a, &seq_a, 0);
	valid_b = StorageFlash_LoadJournalPage(slot_b, expect_magic, expect_length, buffer_b, &seq_b, 0);

	if (!valid_a && !valid_b)
	{
		return 0;
	}

	if (valid_a && valid_b)
	{
		chosen = (seq_a >= seq_b) ? buffer_a : buffer_b;
	}
	else if (valid_a)
	{
		chosen = buffer_a;
	}
	else
	{
		chosen = buffer_b;
	}

	memcpy(payload, chosen, expect_length);
	return 1;
}

static UINT8 StorageFlash_SaveJournalPair(uint32_t slot_a,
										  uint32_t slot_b,
										  UINT32 magic,
										  const UINT8 *payload,
										  UINT16 length)
{
	UINT8 verify_buffer[256];
	UINT16 record_span;
	UINT8 valid_a;
	UINT8 valid_b;
	UINT32 seq_a = 0;
	UINT32 seq_b = 0;
	UINT32 next_addr_a = slot_a;
	UINT32 next_addr_b = slot_b;
	UINT32 next_sequence = 1;
	UINT32 target_page = slot_a;
	UINT32 target_addr = slot_a;
	UINT32 verify_sequence = 0;
	FLASH_Status result;
	UINT8 erase_target_page = 0;

	if (length > sizeof(verify_buffer))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	record_span = StorageFlash_RecordSpan(length);
	if (record_span > FLASH_STORAGE_PAGE_SIZE)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	valid_a = StorageFlash_LoadJournalPage(slot_a, magic, length, 0, &seq_a, &next_addr_a);
	valid_b = StorageFlash_LoadJournalPage(slot_b, magic, length, 0, &seq_b, &next_addr_b);

	if (valid_a && valid_b)
	{
		if (seq_a >= seq_b)
		{
			next_sequence = seq_a + 1;
			target_page = slot_a;
			target_addr = next_addr_a;
		}
		else
		{
			next_sequence = seq_b + 1;
			target_page = slot_b;
			target_addr = next_addr_b;
		}
	}
	else if (valid_a)
	{
		next_sequence = seq_a + 1;
		target_page = slot_a;
		target_addr = next_addr_a;
	}
	else if (valid_b)
	{
		next_sequence = seq_b + 1;
		target_page = slot_b;
		target_addr = next_addr_b;
	}
	else
	{
		erase_target_page = 1;
	}

	if ((target_addr + record_span) > (target_page + FLASH_STORAGE_PAGE_SIZE))
	{
		target_page = (target_page == slot_a) ? slot_b : slot_a;
		target_addr = target_page;
		erase_target_page = 1;
	}

	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

	if (erase_target_page)
	{
		result = FlashErasePageVerified(target_page);
		if (result != FLASH_COMPLETE)
		{
			FLASH_Lock();
			System_ERROR_UserCallback(ERROR_EEPROM_STORE);
			return 0;
		}
	}

	result = StorageFlash_ProgramRecord(target_addr, magic, payload, length, next_sequence);
	FLASH_Lock();
	if (result != FLASH_COMPLETE)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	if (!StorageFlash_ReadSlot(target_addr, magic, length, verify_buffer, &verify_sequence))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	if ((verify_sequence != next_sequence) || (memcmp(verify_buffer, payload, length) != 0))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	return 1;
}

static UINT8 StorageFlash_SaveJournalPage(uint32_t slot_addr,
										  UINT32 magic,
										  const UINT8 *payload,
										  UINT16 length)
{
	UINT8 verify_buffer[256];
	UINT16 record_span;
	UINT8 valid;
	UINT32 sequence = 0;
	UINT32 next_addr = slot_addr;
	UINT32 next_sequence = 1;
	FLASH_Status result;
	UINT8 erase_page = 0;

	if (length > sizeof(verify_buffer))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	record_span = StorageFlash_RecordSpan(length);
	if (record_span > FLASH_STORAGE_PAGE_SIZE)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	valid = StorageFlash_LoadJournalPage(slot_addr, magic, length, 0, &sequence, &next_addr);
	if (valid)
	{
		next_sequence = sequence + 1;
	}
	else
	{
		erase_page = StorageFlash_IsAreaBlank(slot_addr, (UINT16)FLASH_STORAGE_PAGE_SIZE) ? 0U : 1U;
		next_addr = slot_addr;
	}

	if ((next_addr + record_span) > (slot_addr + FLASH_STORAGE_PAGE_SIZE))
	{
		erase_page = 1;
		next_addr = slot_addr;
	}

	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

	if (erase_page)
	{
		result = FlashErasePageVerified(slot_addr);
		if (result != FLASH_COMPLETE)
		{
			FLASH_Lock();
			System_ERROR_UserCallback(ERROR_EEPROM_STORE);
			return 0;
		}
	}

	result = StorageFlash_ProgramRecord(next_addr, magic, payload, length, next_sequence);
	FLASH_Lock();
	if (result != FLASH_COMPLETE)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	if (!StorageFlash_ReadSlot(next_addr, magic, length, verify_buffer, &sequence))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	if ((sequence != next_sequence) || (memcmp(verify_buffer, payload, length) != 0))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	return 1;
}

FLASH_Status FlashWriteOneHalfWord(uint32_t StartAddr, uint16_t Buffer)
{
	FLASH_Status result;
	UINT8 retry;

	StorageFlash_BeginWrite();
	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
	result = FLASH_ERROR_PG;
	for (retry = 0U; retry < FLASH_ERASE_RETRY_MAX; ++retry)
	{
		result = FlashErasePageVerified(StartAddr);
		if (result == FLASH_COMPLETE)
		{
			break;
		}
		FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
	}
	if (result == FLASH_COMPLETE)
	{
		result = FlashProgramHalfWordVerified(StartAddr, Buffer);
	}
	FLASH_Lock();
	StorageFlash_EndWrite();
	return result;
}

UINT16 FlashReadOneHalfWord(UINT32 faddr)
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

UINT8 StorageFlash_LoadSocData(STORAGE_FLASH_SOC_DATA *data)
{
    if (data == 0) return 0U;
    return StorageFlash_LoadJournalPair(FLASH_ADDR_STORAGE_SOC_SLOT_A,
        FLASH_ADDR_STORAGE_SOC_SLOT_B, FLASH_STORAGE_MAGIC_SOC,
        (UINT16)sizeof(*data), (UINT8 *)data);
}

UINT8 StorageFlash_SaveSocData(const STORAGE_FLASH_SOC_DATA *data)
{
    UINT8 result;
    if (data == 0) return 0U;
    StorageFlash_BeginWrite();
    result = StorageFlash_SaveJournalPair(FLASH_ADDR_STORAGE_SOC_SLOT_A,
        FLASH_ADDR_STORAGE_SOC_SLOT_B, FLASH_STORAGE_MAGIC_SOC,
        (const UINT8 *)data, (UINT16)sizeof(*data));
    StorageFlash_EndWrite();
    return result;
}

UINT8 StorageFlash_LoadAfeData(UINT16 *values, UINT16 word_count)
{
	if ((values == 0) || (word_count != FLASH_STORAGE_AFE_WORD_COUNT))
	{
		return 0;
	}

	return StorageFlash_LoadPair(FLASH_ADDR_STORAGE_AFE_SLOT_A,
								 FLASH_ADDR_STORAGE_AFE_SLOT_B,
								 FLASH_STORAGE_MAGIC_AFE,
								 (UINT16)(word_count * sizeof(UINT16)),
								 (UINT8 *)values);
}

UINT8 StorageFlash_SaveAfeData(const UINT16 *values, UINT16 word_count)
{
	UINT8 result;

	if ((values == 0) || (word_count != FLASH_STORAGE_AFE_WORD_COUNT))
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	StorageFlash_BeginWrite();
	result = StorageFlash_SavePair(FLASH_ADDR_STORAGE_AFE_SLOT_A,
								   FLASH_ADDR_STORAGE_AFE_SLOT_B,
								   FLASH_STORAGE_MAGIC_AFE,
								   (const UINT8 *)values,
								   (UINT16)(word_count * sizeof(UINT16)));
	StorageFlash_EndWrite();
		return result;
}

static UINT8 StorageFlash_ReadRwParamSlot(uint32_t slot_addr, UINT8 *payload, UINT32 *sequence)
{
	if (StorageFlash_ReadSlot(slot_addr, FLASH_STORAGE_MAGIC_RW_PARAM,
							  (UINT16)sizeof(STORAGE_FLASH_RW_PARAM_DATA), payload, sequence))
	{
		return 1;
	}
	return StorageFlash_ReadSlot(slot_addr, FLASH_STORAGE_MAGIC_RW_PARAM,
							 FLASH_STORAGE_RW_PARAM_LEGACY_SIZE, payload, sequence);
}

UINT8 StorageFlash_LoadRwParamData(STORAGE_FLASH_RW_PARAM_DATA *data)
{
	UINT8 valid_a;
	UINT8 valid_b;
	UINT32 seq_a = 0;
	UINT32 seq_b = 0;
	uint32_t chosen_slot;

	if (data == 0)
	{
		return 0;
	}

	valid_a = StorageFlash_ReadRwParamSlot(FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A, 0, &seq_a);
	valid_b = StorageFlash_ReadRwParamSlot(FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B, 0, &seq_b);
	if (!valid_a && !valid_b)
	{
		return 0;
	}
	chosen_slot = (valid_a && (!valid_b || (seq_a >= seq_b))) ?
		FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A : FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B;
	return StorageFlash_ReadRwParamSlot(chosen_slot, (UINT8 *)data, 0);
}

UINT8 StorageFlash_SaveRwParamData(const STORAGE_FLASH_RW_PARAM_DATA *data)
{
	UINT8 result;

	if (data == 0)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	StorageFlash_BeginWrite();
	result = StorageFlash_SavePair(FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A,
								   FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B,
								   FLASH_STORAGE_MAGIC_RW_PARAM,
								   (const UINT8 *)data,
								   (UINT16)sizeof(STORAGE_FLASH_RW_PARAM_DATA));
	StorageFlash_EndWrite();
	return result;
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
    LogScan scan=log_scan();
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

UINT8 StorageFlash_LoadFactoryAgingData(STORAGE_FLASH_FACTORY_AGING_DATA *data)
{
	if (data == 0)
	{
		return 0;
	}

	if (StorageFlash_LoadJournalPage(FLASH_ADDR_FACTORY_AGING_FLAG,
									 FLASH_STORAGE_MAGIC_FACTORY_AGING,
									 (UINT16)sizeof(STORAGE_FLASH_FACTORY_AGING_DATA),
									 (UINT8 *)data,
									 0,
									 0))
	{
		return 1;
	}

	if (FlashReadOneHalfWord(FLASH_ADDR_FACTORY_AGING_FLAG) == FLASH_FACTORY_AGING_DONE_VALUE)
	{
		memset(data, 0, sizeof(*data));
		data->u16State = FLASH_FACTORY_AGING_STATE_DONE;
		return 1;
	}

	return 0;
}

UINT8 StorageFlash_SaveFactoryAgingData(const STORAGE_FLASH_FACTORY_AGING_DATA *data)
{
	UINT8 result;

	if (data == 0)
	{
		System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		return 0;
	}

	StorageFlash_BeginWrite();
	result = StorageFlash_SaveJournalPage(FLASH_ADDR_FACTORY_AGING_FLAG,
										  FLASH_STORAGE_MAGIC_FACTORY_AGING,
										  (const UINT8 *)data,
										  (UINT16)sizeof(STORAGE_FLASH_FACTORY_AGING_DATA));
	StorageFlash_EndWrite();
	return result;
}

static char StorageFlash_SelectLabel(UINT8 valid_a, UINT32 seq_a, UINT8 valid_b, UINT32 seq_b)
{
	if (valid_a && valid_b)
	{
		return (seq_a >= seq_b) ? 'A' : 'B';
	}
	if (valid_a)
	{
		return 'A';
	}
	if (valid_b)
	{
		return 'B';
	}
	return '-';
}

void StorageFlash_PrintBootCheck(void)
{
	UINT16 flash_size_kb = *((volatile UINT16 *)FLASH_SIZE_REG_ADDR);
	UINT8 afe_valid_a;
	UINT8 afe_valid_b;
	UINT8 rw_valid_a;
	UINT8 rw_valid_b;
	UINT8 soc_valid_a;
	UINT8 soc_valid_b;
	UINT32 afe_seq_a = 0;
	UINT32 afe_seq_b = 0;
	UINT32 rw_seq_a = 0;
	UINT32 rw_seq_b = 0;
	UINT32 soc_seq_a = 0;
	UINT32 soc_seq_b = 0;
	UINT32 soc_next_a = FLASH_ADDR_STORAGE_SOC_SLOT_A;
	UINT32 soc_next_b = FLASH_ADDR_STORAGE_SOC_SLOT_B;
	UINT16 upgrade_flag = 0xFFFF;
	UINT16 aging_flag = 0xFFFF;
	STORAGE_FLASH_FACTORY_AGING_DATA aging_data;
	UINT8 aging_valid;
	UINT8 iap_request_pending;

	printf("\r\n[FLASH_BOOT] flash_size_reg=%uKB page=%lu\r\n",
		   flash_size_kb,
		   (unsigned long)FLASH_STORAGE_PAGE_SIZE);

	if (flash_size_kb < 128U)
	{
		printf("[FLASH_BOOT] rear64 unavailable: skip 0x08010000+ storage check\r\n");
		return;
	}

	afe_valid_a = StorageFlash_ReadSlot(FLASH_ADDR_STORAGE_AFE_SLOT_A,
										FLASH_STORAGE_MAGIC_AFE,
										(UINT16)(FLASH_STORAGE_AFE_WORD_COUNT * sizeof(UINT16)),
										0,
										&afe_seq_a);
	afe_valid_b = StorageFlash_ReadSlot(FLASH_ADDR_STORAGE_AFE_SLOT_B,
										FLASH_STORAGE_MAGIC_AFE,
										(UINT16)(FLASH_STORAGE_AFE_WORD_COUNT * sizeof(UINT16)),
										0,
										&afe_seq_b);

	rw_valid_a = StorageFlash_ReadRwParamSlot(FLASH_ADDR_STORAGE_RW_PARAM_SLOT_A, 0, &rw_seq_a);
	rw_valid_b = StorageFlash_ReadRwParamSlot(FLASH_ADDR_STORAGE_RW_PARAM_SLOT_B, 0, &rw_seq_b);

	soc_valid_a = StorageFlash_LoadJournalPage(FLASH_ADDR_STORAGE_SOC_SLOT_A,
											   FLASH_STORAGE_MAGIC_SOC,
											   (UINT16)sizeof(STORAGE_FLASH_SOC_DATA),
											   0,
											   &soc_seq_a,
											   &soc_next_a);
	soc_valid_b = StorageFlash_LoadJournalPage(FLASH_ADDR_STORAGE_SOC_SLOT_B,
											   FLASH_STORAGE_MAGIC_SOC,
											   (UINT16)sizeof(STORAGE_FLASH_SOC_DATA),
											   0,
											   &soc_seq_b,
											   &soc_next_b);
	printf("[FLASH_BOOT] AFE A=%u seq=%lu B=%u seq=%lu selected=%c\r\n",
		   afe_valid_a,
		   (unsigned long)afe_seq_a,
		   afe_valid_b,
		   (unsigned long)afe_seq_b,
		   StorageFlash_SelectLabel(afe_valid_a, afe_seq_a, afe_valid_b, afe_seq_b));
	printf("[FLASH_BOOT] RW_PARAM A=%u seq=%lu B=%u seq=%lu selected=%c\r\n",
		   rw_valid_a,
		   (unsigned long)rw_seq_a,
		   rw_valid_b,
		   (unsigned long)rw_seq_b,
		   StorageFlash_SelectLabel(rw_valid_a, rw_seq_a, rw_valid_b, rw_seq_b));
	printf("[FLASH_BOOT] SOC A=%u seq=%lu next=0x%04lX B=%u seq=%lu next=0x%04lX selected=%c\r\n",
		   soc_valid_a,
		   (unsigned long)soc_seq_a,
		   (unsigned long)(soc_next_a - FLASH_ADDR_STORAGE_SOC_SLOT_A),
		   soc_valid_b,
		   (unsigned long)soc_seq_b,
		   (unsigned long)(soc_next_b - FLASH_ADDR_STORAGE_SOC_SLOT_B),
		   StorageFlash_SelectLabel(soc_valid_a, soc_seq_a, soc_valid_b, soc_seq_b));

	iap_request_pending = AppUpgrade_IsIapRequested();
	upgrade_flag = FlashReadOneHalfWord(FLASH_ADDR_UPGRADE_PARAM_FLAG);
	aging_flag = FlashReadOneHalfWord(FLASH_ADDR_FACTORY_AGING_FLAG);
	aging_valid = StorageFlash_LoadFactoryAgingData(&aging_data);
	printf("[FLASH_BOOT] iap_mailbox=%u upgrade_param=0x%04X factory_aging_raw=0x%04X\r\n",
		   iap_request_pending,
		   upgrade_flag,
		   aging_flag);
	printf("[FLASH_BOOT] factory_aging valid=%u state=0x%04X elapsed10ms=%lu\r\n",
		   aging_valid,
		   aging_valid ? aging_data.u16State : 0xFFFFU,
		   aging_valid ? (unsigned long)aging_data.u32Elapsed10ms : 0UL);
}

void App_FlashUpdate(void)
{
	if (1 == u8FlashUpdateFlag)
	{
		SH367309_DriverMos_Ctrl(GPIO_CHG, 0);
		SH367309_DriverMos_Ctrl(GPIO_DSG, 0);
		__delay_ms(10);
		u8FlashUpdateFlag = 0;
		__disable_fault_irq();
		MCU_RESET();
	}
}

void APP_To_IAP_Jump(void)
{
	if (AppUpgrade_RequestIap() != 0U)
	{
		__disable_fault_irq();
		MCU_RESET();
	}
}

void InitAreaSelect(void)
{
	if (AppUpgrade_IsIapRequested() != 0U)
	{
		__disable_fault_irq();
		MCU_RESET();
	}
}
