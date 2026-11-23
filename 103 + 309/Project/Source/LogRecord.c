#include "main.h"

#define EVENT_RECORD_LENGTH 100

typedef struct LOG_RECORD_RUNTIME_TAG
{
	UINT8 point;
	UINT8 records[EVENT_RECORD_LENGTH][2];
	LOG_RECORD_FLAG flags;
	UINT32 uptimeSeconds;
    UINT32 retryEvents;
	UINT32 lastSaveSeconds[EVENT_NUM];
	UINT8 lastSaveValid[EVENT_NUM];
	UINT8 eventLatch[EVENT_NUM];
	UINT8 cbcTemp;
} LogRecordRuntime;

UINT32 su32_Interval_S_Tcnt = 0;

static LogRecordRuntime s_log_record;

void LogEvent_Record(UINT8 temp, LogEventArray event, UINT32 *Time_S_Cnt);

static UINT8 LogRecord_CanSaveEvent(LogEventArray event)
{
#if PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 0
	UINT32 elapsed;

	if ((event == BMS_START_UP) || (event == BMS_SLEEP))
	{
		return 1;
	}

	if (event >= EVENT_NUM)
	{
		return 0;
	}

	if (!s_log_record.lastSaveValid[event])
	{
		return 1;
	}

	elapsed = s_log_record.uptimeSeconds - s_log_record.lastSaveSeconds[event];
	return (elapsed >= (UINT32)PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC) ? 1U : 0U;
#else
	(void)event;
	return 1;
#endif
}

static void LogRecord_MarkEventSaved(LogEventArray event)
{
	if (event < EVENT_NUM)
	{
		s_log_record.lastSaveSeconds[event] = s_log_record.uptimeSeconds;
		s_log_record.lastSaveValid[event] = 1;
	}
}

void LogRecord_RequestStartup(void)
{
	s_log_record.flags.bits.Log_StartUp = 1U;
}

void LogRecord_RequestSleep(void)
{
	LogEvent_Record(1U, BMS_SLEEP, &su32_Interval_S_Tcnt);
}

UINT8 LogTime_Map(UINT32 *Time_S_Cnt)
{
	UINT8 result = 0;

	if ((*Time_S_Cnt) <= 60)
	{
		result = 171;
	}
	else if ((*Time_S_Cnt) <= 3600 * 168)
	{
		result = (UINT8)((*Time_S_Cnt) / 3600 + (((*Time_S_Cnt) % 3600) > 0 ? 1 : 0));
	}
	else
	{
		result = 170;
	}

	(*Time_S_Cnt) = 0;
	return result;
}

static UINT8 LogEvent_EEPROM(LogEventArray event, UINT32 *Time_S_Cnt)
{
	UINT32 elapsed=*Time_S_Cnt;
	UINT8 delta;
    UINT32 event_bit;
	if (event>=EVENT_NUM) return 0U;
	if (!LogRecord_CanSaveEvent(event))
	{
		return 1U;
	}
	delta=LogTime_Map(&elapsed);
	if (event==BMS_START_UP) delta=0U;
    event_bit=1UL<<(UINT8)event;
    if (!StorageFlash_AppendLog((UINT8)event,delta)) {
        if (event==BMS_SLEEP) return 0U;
        if (s_log_record.retryEvents & event_bit) {
            s_log_record.retryEvents &= ~event_bit;
            return 1U; /* Consume the event after its one retry. */
        }
        s_log_record.retryEvents |= event_bit;
        return 0U;
    }
    s_log_record.retryEvents &= ~event_bit;

	if (s_log_record.point >= EVENT_RECORD_LENGTH)
	{
		s_log_record.point = 0;
	}

	s_log_record.records[s_log_record.point][0] = event;
	s_log_record.records[s_log_record.point][1] = delta;
	++s_log_record.point;
	*Time_S_Cnt=0U;
	LogRecord_MarkEventSaved(event);
	return 1U;
}

void LogEvent_Record(UINT8 temp, LogEventArray event, UINT32 *Time_S_Cnt)
{
	if (event>=EVENT_NUM || !Time_S_Cnt) return;
	if (BMS_START_UP == event)
	{
		if (s_log_record.flags.bits.Log_StartUp)
		{
			if (LogEvent_EEPROM(event, Time_S_Cnt)) s_log_record.flags.bits.Log_StartUp = 0U;
		}
	}
	else if (BMS_SLEEP == event)
	{
		LogEvent_EEPROM(event, Time_S_Cnt);
	}
	else if (CBC_ERR == event)
	{
		if (s_log_record.cbcTemp != temp)
		{
			if (LogEvent_EEPROM(event, Time_S_Cnt)) s_log_record.cbcTemp = temp;
		}
	}
	else
	{
		switch (s_log_record.eventLatch[event])
		{
		case 0:
			if (temp)
			{
				if (LogEvent_EEPROM(event, Time_S_Cnt)) s_log_record.eventLatch[event] = 1;
			}
            else s_log_record.retryEvents &= ~(1UL<<(UINT8)event);
			break;

		case 1:
			if (!temp)
			{
				s_log_record.eventLatch[event] = 0;
			}
			break;

		default:
			break;
		}
	}
}

void App_LogRecord(void)
{
	UINT8 temp;

	if (0 == g_st_SysTimeFlag.bits.b1Sys1000msFlag)
	{
		return;
	}

	++su32_Interval_S_Tcnt;
	++s_log_record.uptimeSeconds;

	LogEvent_Record(s_log_record.flags.bits.Log_StartUp, BMS_START_UP, &su32_Interval_S_Tcnt);

	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp, VCELL_OVP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1BatOvp, VBUS_OVP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1IchgOcp, CHG_OCP, &su32_Interval_S_Tcnt);

	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp, VCELL_UVP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1BatUvp, VBUS_UVP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp, DSG_OCP, &su32_Interval_S_Tcnt);

	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgUtp, CHG_UTP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgUtp, DSG_UTP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgOtp, CHG_OTP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgOtp, DSG_OTP, &su32_Interval_S_Tcnt);
	LogEvent_Record(g_stCellInfoReport.unMdlFault_Third.bits.b1VcellDeltaBig, VDELTA_OP, &su32_Interval_S_Tcnt);

    LogEvent_Record(SystemError_IsActive(ERROR_STATUS_AFE1), AFE1_ERR, &su32_Interval_S_Tcnt);
	LogEvent_Record(System_ERROR_UserCallback(ERROR_STATUS_AFE2), AFE2_ERR, &su32_Interval_S_Tcnt);
	temp = System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE) + System_ERROR_UserCallback(ERROR_STATUS_EEPROM_COM);
	LogEvent_Record(temp, EEPROM_ERR, &su32_Interval_S_Tcnt);
	LogEvent_Record(System_ERROR_UserCallback(ERROR_STATUS_CBC_DSG), CBC_ERR, &su32_Interval_S_Tcnt);
}

void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 t_u8BuffTemp[])
{
	UINT16 i = 0;
	UINT16 j;
	INT8 k;

	for (j = 0; j < EVENT_RECORD_LENGTH; j++)
	{
		k = (INT8)(s_log_record.point - 1 - j);
		if (k < 0)
		{
			k = EVENT_RECORD_LENGTH + k;
		}
		t_u8BuffTemp[i++] = s_log_record.records[k][0];
		t_u8BuffTemp[i++] = s_log_record.records[k][1];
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
		if (!EEPROM_ResetData_EventRecord_ToDefault())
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

UINT8 EEPROM_ResetData_EventRecord_ToDefault(void)
{
	UINT8 i;
	if (!StorageFlash_ClearLog()) return 0U;

	for (i = 0; i < EVENT_RECORD_LENGTH; ++i)
	{
		s_log_record.records[i][0] = 0;
		s_log_record.records[i][1] = 0;
	}
	s_log_record.point = 0;
    s_log_record.retryEvents=0U;

	return 1U;
}

void ReadEEPROM_EventRecord_Parameters(void)
{
    UINT8 point;
    if (StorageFlash_LoadLogData(&point,s_log_record.records))
        s_log_record.point=point;
    else {
        s_log_record.point=0U;
        memset(s_log_record.records,0,sizeof(s_log_record.records));
    }
}
