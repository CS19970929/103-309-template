#include "main.h"

static struct {
    STORAGE_FLASH_LOG_DATA ring;
    UINT32 interval_s;
    UINT32 active_events;
    UINT8 startup_pending;
#if PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 0
    UINT32 uptime_s;
    UINT32 seen_events;
    UINT32 last_event_s[EVENT_NUM];
#endif
} s_log_record;

typedef char LogEventMaskCheck[(EVENT_NUM <= 32U) ? 1 : -1];

static UINT8 LogRecord_IntervalCode(UINT32 elapsed_s)
{
    if (elapsed_s <= 60U) return 171U;
    if (elapsed_s > 3600U * 168U) return 170U;
    return (UINT8)((elapsed_s + 3599U) / 3600U);
}

static void LogRecord_Append(LogEventArray event)
{
    STORAGE_FLASH_LOG_DATA *ring = &s_log_record.ring;
    UINT8 *record = ring->records[ring->next];

    record[0] = (UINT8)event;
    record[1] = event == BMS_START_UP ? 0U : LogRecord_IntervalCode(s_log_record.interval_s);
    if (++ring->next == FLASH_STORAGE_LOG_RECORD_COUNT)
        ring->next = 0U;
    s_log_record.interval_s = 0U;
}

static void LogRecord_RecordState(UINT8 active, LogEventArray event)
{
    UINT32 mask = 1UL << (UINT8)event;
    UINT8 was_active = (UINT8)((s_log_record.active_events & mask) != 0U);

    if (active) s_log_record.active_events |= mask;
    else s_log_record.active_events &= ~mask;
    /* Historical CBC records both transitions. Other faults record a rise. */
    if (was_active == (active != 0U) || (!active && event != CBC_ERR))
        return;

#if PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 0
    if ((s_log_record.seen_events & mask) &&
        s_log_record.uptime_s - s_log_record.last_event_s[event] < PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC)
        return;
    s_log_record.last_event_s[event] = s_log_record.uptime_s;
    s_log_record.seen_events |= mask;
#endif
    LogRecord_Append(event);
}

void LogRecord_Init(void)
{
    if (!StorageFlash_LoadLogData(&s_log_record.ring))
        memset(&s_log_record.ring, 0, sizeof(s_log_record.ring));
}

void LogRecord_RequestStartup(void)
{
    s_log_record.startup_pending = 1U;
}

void LogRecord_AddElapsedSeconds(UINT32 seconds)
{
    s_log_record.interval_s += seconds;
}

void LogRecord_Save(void)
{
    if (!StorageFlash_SaveLogData(&s_log_record.ring))
        (void)StorageFlash_SaveLogData(&s_log_record.ring);
}

void LogRecord_AppendSleep(void)
{
    LogRecord_Append(BMS_SLEEP);
}

static UINT8 LogRecord_Clear(void)
{
    const STORAGE_FLASH_LOG_DATA empty = {0};
    if (!StorageFlash_SaveLogData(&empty))
        return 0U;
    s_log_record.ring = empty;
    return 1U;
}

void App_LogRecord(void)
{
	UINT8 temp;

	if (0 == g_st_SysTimeFlag.bits.b1Sys1000msFlag)
	{
		return;
	}

	++s_log_record.interval_s;
#if PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 0
    ++s_log_record.uptime_s;
#endif
    if (s_log_record.startup_pending) {
        LogRecord_Append(BMS_START_UP);
        s_log_record.startup_pending = 0U;
    }

	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp, VCELL_OVP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1BatOvp, VBUS_OVP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1IchgOcp, CHG_OCP);

	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp, VCELL_UVP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1BatUvp, VBUS_UVP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp, DSG_OCP);

	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgUtp, CHG_UTP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgUtp, DSG_UTP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgOtp, CHG_OTP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgOtp, DSG_OTP);
	LogRecord_RecordState(g_stCellInfoReport.unMdlFault_Third.bits.b1VcellDeltaBig, VDELTA_OP);

    LogRecord_RecordState(SystemError_IsActive(ERROR_STATUS_AFE1), AFE1_ERR);
	LogRecord_RecordState(System_ERROR_UserCallback(ERROR_STATUS_AFE2), AFE2_ERR);
	temp = System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE) + System_ERROR_UserCallback(ERROR_STATUS_EEPROM_COM);
	LogRecord_RecordState(temp, EEPROM_ERR);
	LogRecord_RecordState(System_ERROR_UserCallback(ERROR_STATUS_CBC_DSG), CBC_ERR);
}

void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 t_u8BuffTemp[])
{
    UINT16 i, index = s_log_record.ring.next;
    for (i = 0U; i < FLASH_STORAGE_LOG_RECORD_COUNT; ++i)
    {
        if (!index)
            index = FLASH_STORAGE_LOG_RECORD_COUNT;
        --index;
        t_u8BuffTemp[2U * i] = s_log_record.ring.records[index][0];
        t_u8BuffTemp[2U * i + 1U] = s_log_record.ring.records[index][1];
    }
}

void Sci_WrReg_0x06_Reset_EventRecord(struct RS485MSG *s)
{
	UINT16 u16SciRegData = s->u16Buffer[5] + (s->u16Buffer[4] << 8);

	if (0x0000 == u16SciRegData)
	{
		return;
	}

	if (0x0001 == u16SciRegData)
	{
		if (!LogRecord_Clear())
		{
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
		}
	}
	else
	{
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_DATA_INVALID;
	}
}
