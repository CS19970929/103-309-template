#ifndef LOG_RECORD_H
#define LOG_RECORD_H

typedef enum _LogEventArray {
	BMS_EVENT_NULL1 = 0,
	BMS_START_UP,
	BMS_SLEEP,
	BALANCE_OPEN,
	EVENT_RESERVED_4,
	EVENT_RESERVED_5,
	
	VCELL_OVP,
	VBUS_OVP,
	CHG_OCP,
	
	VCELL_UVP,
	VBUS_UVP,
	DSG_OCP,

	CHG_UTP,
	DSG_UTP,
	CHG_OTP,
	DSG_OTP,
	VDELTA_OP,
	CBC_ERR,
	AFE1_ERR,
	AFE2_ERR,
	EEPROM_ERR,

	EVENT_NUM
}LogEventArray;


void LogRecord_Init(void);
void LogRecord_AddSeconds(UINT32 seconds);
UINT8 LogRecord_RecentFault(UINT16 back);
void LogRecord_ClearRecentFaults(void);
void App_LogRecord(void);
void LogRecord_RequestStartup(void);
void LogRecord_RequestSleep(void);
UINT8 LogRecord_Flush(void);
void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 t_u8BuffTemp[]);
void Sci_WrReg_0x06_Reset_EventRecord(struct RS485MSG *s);

#endif	/* LOG_RECORD_H */
