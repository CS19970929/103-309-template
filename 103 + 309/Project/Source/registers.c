#include "main.h"
#include "CurrentCalibration.h"
#include "FaultSnapshot.h"
#include "registers.h"

static UINT8 g_u8SCITxBuff[SCI_TX_BUF_LEN];

struct stCell_Info g_stCellInfoReport;
volatile UINT8 u8FlashUpdateFlag = 0;
volatile UINT8 u8FlashUpdateE2PROM = 0;

/*
 * Temporary V25~V32 diagnostic overlay.
 * RAM-only by design: power-on/reset defaults to normal cell display.
 * Host function ID 0x07 enables/disables it through 0x1102/0x1103.
 */
#define SCI_BMS_FUNCTION_CURRENT_DIAG_DISPLAY ((UINT16)0x0007U)
static UINT8 g_u8CurrentDiagVcellDisplayEnable = 0U;

static void Sci_SetWrError(struct RS485MSG *s, UINT8 error);
static UINT8 Sci_RangeFits(UINT16 offset, UINT16 count, UINT16 total);
static UINT8 Sci_GetReadWindowWordCount(UINT16 actual_addr, UINT16 *word_count);

void Sci_WrRegs_0x10_CalibCoef(UINT16 u16Channel, struct RS485MSG *s);
void Sci_WrRegs_0x10_Protect(UINT16 u16Channel, struct RS485MSG *s);
void Sci_WrRegs_0x10_SocTable(struct RS485MSG *s);
void Sci_WrRegs_0x10_RTC(struct RS485MSG *s);
void Sci_WrRegs_0x10_OtherElement(UINT16 u16Channel, struct RS485MSG *s);
void Sci_WrRegs_0x10_FlashConnect(struct RS485MSG *s);
void Sci_WrRegs_0x10_SN_Version(UINT16 startADDR, struct RS485MSG *s);

void Sci_WrReg_0x06_Reset_CalibCoef(struct RS485MSG *s);
void Sci_WrReg_0x06_Reset_ProtectRecord(struct RS485MSG *s);
void Sci_WrReg_0x06_Reset_ProtectElement(struct RS485MSG *s);
void Sci_WrReg_0x06_Reset_OtherCanAdd(struct RS485MSG *s);
void Sci_WrReg_0x06_BMS_FunctionON(struct RS485MSG *s);
void Sci_WrReg_0x06_BMS_FunctionOFF(struct RS485MSG *s);
void Sci_WrReg_0x06_SetSocOnce(struct RS485MSG *s);
static UINT8 Sci_BmsFunctionIdIsSupported(UINT16 id)
{
	switch (id)
	{
	case 1U:
	case 2U:
	case 3U:
	case 5U:
	case 7U:
	case 8U:
	case 9U:
	case 10U:
	case 11U:
		return 1U;
	default:
		return 0U;
	}
}
void Sci_Deal_ReadRegs_0x03(struct RS485MSG *s)
{
	UINT16 t_u16Temp;
	UINT16 u16ActualAddr;
	UINT16 u16RegCount;
	UINT16 u16WindowWords;
	UINT16 u16ReadByteNum;
	UINT16 u16ValidateOffset;

	t_u16Temp = s->u16Buffer[3] + (s->u16Buffer[2] << 8);
	u16ActualAddr = t_u16Temp;
	s->u16RdRegStartAddrActure = t_u16Temp;

	if (t_u16Temp >= RS485_ADDR_RO_START2)
	{ // D200 offset maps to combined RO buffer
		t_u16Temp -= (RS485_ADDR_RO_START2 - 63 - 33);
	}

	else if (t_u16Temp >= RS485_ADDR_RO_START1)
	{ // D100 offset maps to combined RO buffer
		t_u16Temp -= (RS485_ADDR_RO_START1 - 63);
	}

	else if (t_u16Temp >= RS485_ADDR_RO_START0)
	{ // D000 base window
		t_u16Temp -= RS485_ADDR_RO_START0;
	}
	// Independent read-only sub-blocks
	else if (t_u16Temp >= RS485_ADDR_RO_LCD)
	{
		t_u16Temp -= RS485_ADDR_RO_LCD;
	}
	else if (t_u16Temp >= RS485_ADDR_RW_AFE_PARAMETER)
	{
		t_u16Temp -= RS485_ADDR_RW_AFE_PARAMETER;
	}
	else if (t_u16Temp >= RS485_ADDR_RW_OTHER_CANADD)
	{
		t_u16Temp -= RS485_ADDR_RW_OTHER_CANADD;
	}
	else if (t_u16Temp >= RS485_ADDR_RW_OTHER)
	{
		t_u16Temp -= RS485_ADDR_RW_OTHER;
	}
	else if (t_u16Temp >= RS485_ADDR_RW_PORTECT)
	{
		t_u16Temp -= RS485_ADDR_RW_PORTECT;
	}
	else if (t_u16Temp >= RS485_ADDR_RW_CALIB)
	{
		t_u16Temp -= RS485_ADDR_RW_CALIB;
	}

	s->u16RdRegStartAddr = t_u16Temp;
	u16RegCount = (UINT16)(s->u16Buffer[5] + (s->u16Buffer[4] << 8));
	u16ReadByteNum = (UINT16)(u16RegCount << 1);

	if ((u16RegCount == 0U) ||
		(u16RegCount > (UINT16)((RS485_MAX_BUFFER_SIZE - 5U)/2U)))
	{
		s->u16RdRegByteNum = 0;
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_DATA_INVALID;
		return;
	}

	u16ValidateOffset = t_u16Temp;
	if ((u16ActualAddr >= RS485_ADDR_RO_LCD) && (u16ActualAddr < RS485_ADDR_RO_START0))
	{
		u16ValidateOffset = 0U;
		if ((u16ActualAddr >= RS485_ADDR_CURRENT_DIAG) &&
			(u16ActualAddr < (UINT16)(RS485_ADDR_CURRENT_DIAG + RS485_ADDR_CURRENT_DIAG_WORDS)))
		{
			u16ValidateOffset = (UINT16)(u16ActualAddr - RS485_ADDR_CURRENT_DIAG);
		}
		else if ((u16ActualAddr >= RS485_ADDR_EVENT_RECORD) &&
			(u16ActualAddr < (UINT16)(RS485_ADDR_EVENT_RECORD + FLASH_STORAGE_LOG_RECORD_COUNT)))
		{
			u16ValidateOffset = (UINT16)(u16ActualAddr - RS485_ADDR_EVENT_RECORD);
		}
		else if ((u16ActualAddr >= RS485_ADDR_AGING_STATUS) &&
			(u16ActualAddr < (UINT16)(RS485_ADDR_AGING_STATUS + RS485_ADDR_AGING_STATUS_WORDS)))
		{
			u16ValidateOffset = (UINT16)(u16ActualAddr - RS485_ADDR_AGING_STATUS);
		}
	}

	if ((!Sci_GetReadWindowWordCount(u16ActualAddr, &u16WindowWords)) ||
		(!Sci_RangeFits(u16ValidateOffset, u16RegCount, u16WindowWords)))
	{
		s->u16RdRegByteNum = 0;
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_ADDR_INVALID;
		return;
	}

	s->u16RdRegByteNum = (UINT8)u16ReadByteNum;
}
void Sci_Deal_WrReg_0x06(struct RS485MSG *s)
{
#if PROJECT_CFG_HOST_WRITE_ENABLE
	UINT16 u16SciRegAddr;
	u16SciRegAddr = s->u16Buffer[3] + (s->u16Buffer[2] << 8);
	switch (u16SciRegAddr)
	{
	case RS485_CMD_ADDR_RESET_CALIB_COEF:
		Sci_WrReg_0x06_Reset_CalibCoef(s);
		break;

	case RS485_CMD_ADDR_RESET_PROTECT_RECORD:
		Sci_WrReg_0x06_Reset_ProtectRecord(s);
		break;

	case RS485_CMD_ADDR_RESET_PROTECT_ELEMENT:
		Sci_WrReg_0x06_Reset_ProtectElement(s);
		break;

	case RS485_CMD_ADDR_RESET_OTHER_CANADD:
		Sci_WrReg_0x06_Reset_OtherCanAdd(s);
		break;

	case RS485_CMD_ADDR_SYSTEM_FUNCTION_ON:
		Sci_WrReg_0x06_BMS_FunctionON(s);
		break;

	case RS485_CMD_ADDR_SYSTEM_FUNCTION_OFF:
		Sci_WrReg_0x06_BMS_FunctionOFF(s);
		break;

	case RS485_CMD_ADDR_SET_ONCE_SOC:
		Sci_WrReg_0x06_SetSocOnce(s);
		break;

	// �颖AFE参数�读可写新�
	case RS485_CMD_ADDR_RESET_AFE_PARAMETERS:
		Sci_WrReg_0x06_Reset_AFE_Parameters(s);
		break;

	case RS485_CMD_ADDR_RESET_EVENT_RECORD:
		Sci_WrReg_0x06_Reset_EventRecord(s);
		break;

	// case RS485_CMD_ADDR_FACTORY_AGING_RESET_TIME:
	// 	Sci_WrReg_0x06_FactoryAgingResetTime(s);
	// 	break;

	// case RS485_CMD_ADDR_FACTORY_AGING_SET_HOURS:
	// 	Sci_WrReg_0x06_FactoryAgingSetHours(s);
	// 	break;

	default:
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_NO_PERMISSION;
		break;
	}
#else
	Sci_SetWrError(s, RS485_ERROR_NO_PERMISSION);
#endif
}

static void Sci_SetWrError(struct RS485MSG *s, UINT8 error)
{
	s->AckType = RS485_ACK_NEG;
	s->ErrorType = error;
}

static UINT16 Sci_GetWrRegNum(const struct RS485MSG *s)
{
	return (UINT16)(s->u16Buffer[5] + (s->u16Buffer[4] << 8));
}

static UINT16 Sci_GetWrValue(const struct RS485MSG *s, UINT16 index)
{
	return (UINT16)(s->u16Buffer[2 * index + 8] + (s->u16Buffer[2 * index + 7] << 8));
}

#if PROJECT_CFG_HOST_WRITE_ENABLE
static UINT8 Sci_IsCalibPairStart(UINT16 addr)
{
	if ((addr < RS485_CMD_ADDR_VC1CALIB_K) || (addr > RS485_CMD_ADDR_TEMP_MOS_CALIB_K))
	{
		return 0;
	}

	return (UINT8)(((addr - RS485_CMD_ADDR_VC1CALIB_K) & 1U) == 0U);
}
#endif

static void Sci_PutWordBE(UINT8 buff[], UINT16 *index, UINT16 value)
{
	buff[(*index)++] = (UINT8)(value >> 8);
	buff[(*index)++] = (UINT8)value;
}

static void Sci_PutDWordBE(UINT8 buff[], UINT16 *index, UINT32 value)
{
	Sci_PutWordBE(buff, index, (UINT16)(value >> 16));
	Sci_PutWordBE(buff, index, (UINT16)value);
}

static UINT16 Sci_EncodeSignedWord(INT32 value, INT32 bias)
{
	INT32 encoded = value + bias;

	if (encoded < 0)
	{
		encoded = 0;
	}
	else if (encoded > 0xFFFF)
	{
		encoded = 0xFFFF;
	}

	return (UINT16)encoded;
}

static UINT16 Sci_GetCurrentDiagVcellWord(const AFE_CURRENT_DIAG *diag, UINT16 vcell_index)
{
	if (diag == 0)
	{
		return 61001U;
	}

	switch (vcell_index)
	{
	case 24U: /* V25 */
		return (UINT16)diag->zeroStatus;
	case 25U: /* V26 */
		return Sci_EncodeSignedWord((INT32)diag->bootRaw1, 1000);
	case 26U: /* V27 */
		return Sci_EncodeSignedWord((INT32)diag->bootRaw2, 1000);
	case 27U: /* V28 */
		return Sci_EncodeSignedWord(diag->zeroRawX4, 10000);
	case 28U: /* V29 */
		return Sci_EncodeSignedWord((INT32)diag->runtimeRaw, 1000);
	case 29U: /* V30 */
		return Sci_EncodeSignedWord(diag->correctedRawX4, 10000);
	case 30U: /* V31: charge current, 1 mA/LSB */
		if (diag->current_mA <= 0)
		{
			return 0U;
		}
		if ((UINT32)diag->current_mA > 0xFFFFU)
		{
			return 0xFFFFU;
		}
		return (UINT16)diag->current_mA;
	case 31U: /* V32: discharge current magnitude, 1 mA/LSB */
		if (diag->current_mA >= 0)
		{
			return 0U;
		}
		if (diag->current_mA < -65535)
		{
			return 0xFFFFU;
		}
		return (UINT16)(-diag->current_mA);
	default:
		return 61001U;
	}
}

static void Sci_PutCurrentDiagWords(UINT8 buff[], UINT16 *index)
{
	AFE_CURRENT_DIAG diag;
	UINT16 flags = 0U;

	AfeCurrent_GetDiagnostics(&diag);

	if (diag.zeroValid != 0U)
	{
		flags |= 0x0001U;
	}
	if (Power_WokeFromStop() != 0U)
	{
		flags |= 0x0002U;
	}
	if (diag.current_mA > 0)
	{
		flags |= 0x0004U;
	}
	else if (diag.current_mA < 0)
	{
		flags |= 0x0008U;
	}
	if (diag.zeroValid == 0U)
	{
		flags |= 0x0010U;
	}

	Sci_PutWordBE(buff, index, diag.version);                       /* C100 */
	Sci_PutWordBE(buff, index, (UINT16)diag.zeroStatus);           /* C101 */
	Sci_PutWordBE(buff, index, flags);                             /* C102 */
	Sci_PutWordBE(buff, index, (UINT16)diag.bootRaw1);             /* C103 */
	Sci_PutWordBE(buff, index, (UINT16)diag.bootRaw2);             /* C104 */
	Sci_PutDWordBE(buff, index, (UINT32)diag.zeroRawX4);           /* C105-C106 */
	Sci_PutWordBE(buff, index, (UINT16)diag.runtimeRaw);           /* C107 */
	Sci_PutDWordBE(buff, index, (UINT32)diag.correctedRawX4);      /* C108-C109 */
	Sci_PutDWordBE(buff, index, (UINT32)diag.current_mA);          /* C10A-C10B */
	Sci_PutWordBE(buff, index, diag.deadband_mA);                  /* C10C */
	Sci_PutWordBE(buff, index, (UINT16)diag.mtpConf);              /* C10D */
	Sci_PutWordBE(buff, index, (UINT16)diag.bstatus3);             /* C10E */
	Sci_PutWordBE(buff, index, diag.debugInjectFlags);              /* C10F debug injection flags */
}

static void Sci_PutZeroWordsBE(UINT8 buff[], UINT16 *index, UINT16 count)
{
	while (count != 0U)
	{
		buff[(*index)++] = 0U;
		buff[(*index)++] = 0U;
		--count;
	}
}

/* This board does not implement factory aging; preserve the four-word
 * read window without reporting invented state or shifting protocol fields. */
static void Sci_PutFactoryAgingStatusWords(UINT8 buff[], UINT16 *index)
{
    UINT8 i;
    for (i = 0U; i < RS485_ADDR_AGING_STATUS_WORDS; ++i)
        Sci_PutWordBE(buff, index, 0U);
}

static void Sci_PutLatestFaultWords(UINT8 buff[], UINT16 *index)
{
    Sci_PutWordBE(buff,index,(UINT16)((LogRecord_RecentFault(0U)<<8)|LogRecord_RecentFault(1U)));
    Sci_PutWordBE(buff,index,(UINT16)((LogRecord_RecentFault(2U)<<8)|LogRecord_RecentFault(3U)));
}

static void Sci_CopyProductIdBytes(UINT8 dst[],
								   UINT16 *length,
								   const struct RS485MSG *s,
								   UINT16 byte_count)
{
	UINT8 i;

	for (i = 0; i < PRODUCT_ID_LENGTH_MAX; ++i)
	{
		dst[i] = (i < byte_count) ? (UINT8)s->u16Buffer[7 + i] : 0U;
	}

	*length = byte_count;
}

static void Sci_PutBytes(UINT8 buff[], UINT16 *index, const UINT8 src[], UINT16 count)
{
	UINT16 i;

	for (i = 0; i < count; ++i)
	{
		buff[(*index)++] = src[i];
	}
}

static UINT8 Sci_WrRegsByteCountValid(const struct RS485MSG *s, UINT16 reg_count)
{
	return (UINT8)(s->u16Buffer[6] == (UINT8)(reg_count << 1));
}

static UINT8 Sci_RangeFits(UINT16 offset, UINT16 count, UINT16 total)
{
	if ((count == 0) || (offset >= total))
	{
		return 0;
	}
	return (UINT8)(count <= (UINT16)(total - offset));
}

static UINT8 Sci_GetReadWindowWordCount(UINT16 actual_addr, UINT16 *word_count)
{
	if (word_count == 0)
	{
		return 0;
	}

	if (actual_addr >= RS485_ADDR_RO_START0)
	{
		*word_count = RS485_RO_TOTAL_WORDS;
		return 1;
	}
	if (actual_addr >= RS485_ADDR_RO_LCD)
	{
		if ((actual_addr >= RS485_ADDR_CURRENT_DIAG) &&
			(actual_addr < (UINT16)(RS485_ADDR_CURRENT_DIAG + RS485_ADDR_CURRENT_DIAG_WORDS)))
		{
			*word_count = RS485_ADDR_CURRENT_DIAG_WORDS;
			return 1;
		}
		if ((actual_addr >= RS485_ADDR_EVENT_RECORD) &&
			(actual_addr < (UINT16)(RS485_ADDR_EVENT_RECORD + FLASH_STORAGE_LOG_RECORD_COUNT)))
		{
			*word_count = FLASH_STORAGE_LOG_RECORD_COUNT;
			return 1;
		}
		switch (actual_addr)
		{
		case RS485_ADDR_RO_LCD:
			*word_count = 5U;
			return 1;
		case RS485_ADDR_RO_FA_RTC:
			*word_count = (UINT16)(Record_len * 7U);
			return 1;
		case RS485_ADDR_SN_READ:
			*word_count = (UINT16)(((UINT16)PRODUCT_ID_LENGTH_MAX * 3U + 1U) / 2U);
			return 1;
		case RS485_ADDR_EVENT_RECORD:
			/* Each event log entry is two bytes, exactly one Modbus register. */
			*word_count = FLASH_STORAGE_LOG_RECORD_COUNT;
			return 1;
		case RS485_ADDR_AGING_STATUS:
			*word_count = RS485_ADDR_AGING_STATUS_WORDS;
			return 1;
		default:
			if ((actual_addr >= RS485_ADDR_AGING_STATUS) &&
				(actual_addr < (UINT16)(RS485_ADDR_AGING_STATUS + RS485_ADDR_AGING_STATUS_WORDS)))
			{
				*word_count = RS485_ADDR_AGING_STATUS_WORDS;
				return 1;
			}
			return 0;
		}
	}
	if (actual_addr >= RS485_ADDR_RW_AFE_PARAMETER)
	{
		*word_count = AFE_PARAMETES_TOTAL_LENGTH;
		return 1;
	}
	if (actual_addr >= RS485_ADDR_RW_OTHER_CANADD)
	{
		*word_count = E2P_PARA_NUM_OTHER_ELEMENT1;
		return 1;
	}
	if (actual_addr >= RS485_ADDR_RW_OTHER)
	{
		*word_count = (UINT16)(SOC_TABLE_SIZE + 16 + 16 + E2P_PARA_NUM_RTC);
		return 1;
	}
	if (actual_addr >= RS485_ADDR_RW_PORTECT)
	{
		*word_count = E2P_PARA_NUM_PROTECT;
		return 1;
	}
	if (actual_addr >= RS485_ADDR_RW_CALIB)
	{
		*word_count = (UINT16)(KB_NUM * 2U);
		return 1;
	}

	return 0;
}

static void Sci_ApplyOtherElementSideEffects(const struct OTHER_ELEMENT *old)
{
    if (old->u16Sys_SeriesNum!=OtherElement.u16Sys_SeriesNum ||
        old->u16Sys_CS_Res!=OtherElement.u16Sys_CS_Res ||
        old->u16Sys_CS_Res_Num!=OtherElement.u16Sys_CS_Res_Num ||
        old->u16CBC_DelayT!=OtherElement.u16CBC_DelayT ||
        old->u16CBC_Cur_DSG!=OtherElement.u16CBC_Cur_DSG) {
        ConfigStore_ApplyRuntime();
        Protection_Interrupt();
        AFE_RequestConfig();
    }
    if (old->u16Sys_SeriesNum!=OtherElement.u16Sys_SeriesNum ||
        old->u16Soc_Ah!=OtherElement.u16Soc_Ah ||
        old->u16Soc_V_100!=OtherElement.u16Soc_V_100 ||
        old->u16Soc_V_0!=OtherElement.u16Soc_V_0) SOC_ConfigChanged();
}

void Sci_Deal_WrRegs_0x10(struct RS485MSG *s)
{
#if PROJECT_CFG_HOST_WRITE_ENABLE
	UINT16 u16SciRegStartAddr;
	u16SciRegStartAddr = s->u16Buffer[3] + (s->u16Buffer[2] << 8);

	if (Sci_WrRegs_0x10_AFE_Parameters(u16SciRegStartAddr, s))
	{
		return;
	}

	if ((u16SciRegStartAddr >= RS485_CMD_ADDR_VCELL_OVP_FIRST) &&
		(u16SciRegStartAddr < (UINT16)(RS485_CMD_ADDR_VCELL_OVP_FIRST + E2P_PARA_NUM_PROTECT)))
	{
		Sci_WrRegs_0x10_Protect(u16SciRegStartAddr, s);
		return;
	}

	if ((u16SciRegStartAddr >= RS485_CMD_ADDR_BALANCE_OV) &&
		(u16SciRegStartAddr < (UINT16)(RS485_CMD_ADDR_BALANCE_OV + E2P_PARA_NUM_OTHER_ELEMENT1)))
	{
		Sci_WrRegs_0x10_OtherElement(u16SciRegStartAddr, s);
		return;
	}

	if (Sci_IsCalibPairStart(u16SciRegStartAddr))
	{
		Sci_WrRegs_0x10_CalibCoef(u16SciRegStartAddr, s);
		return;
	}

	switch (u16SciRegStartAddr)
	{
	case RS485_CMD_ADDR_SOC_VOLTAGE1:
		Sci_WrRegs_0x10_SocTable(s);
		break;

	case RS485_CMD_ADDR_RTC_TIME_YEAR:
		Sci_WrRegs_0x10_RTC(s);
		break;

	case RS485_ADDR_SN_SERIAL_NUM:
	case RS485_ADDR_SN_HAEDWARE_VER:
	case RS485_ADDR_SN_SOFTWARE_VER:
		Sci_WrRegs_0x10_SN_Version(u16SciRegStartAddr, s);
		break;

	case RS485_CMD_ADDR_FLASH_CONNECT:
		Sci_WrRegs_0x10_FlashConnect(s);
		break; // 少了个BREAK导致OVER�

	default:
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_CMD_INVALID;
		break;
	}
#else
	Sci_SetWrError(s, RS485_ERROR_NO_PERMISSION);
#endif
}

void Sci_ACK_0x03_ReadRegs_LCD(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{
	UINT16 i;
	UINT16 u16SourceOffset = 0U;

	i = 0;
	if ((s->u16RdRegStartAddr >= (UINT16)(RS485_ADDR_CURRENT_DIAG - RS485_ADDR_RO_LCD)) &&
		(s->u16RdRegStartAddr < (UINT16)(RS485_ADDR_CURRENT_DIAG - RS485_ADDR_RO_LCD + RS485_ADDR_CURRENT_DIAG_WORDS)))
	{
		u16SourceOffset = (UINT16)(s->u16RdRegStartAddr - (UINT16)(RS485_ADDR_CURRENT_DIAG - RS485_ADDR_RO_LCD));
		Sci_PutCurrentDiagWords(t_u8BuffTemp, &i);
	}
	else if ((s->u16RdRegStartAddr >= (UINT16)(RS485_ADDR_EVENT_RECORD - RS485_ADDR_RO_LCD)) &&
		(s->u16RdRegStartAddr < (UINT16)(RS485_ADDR_EVENT_RECORD - RS485_ADDR_RO_LCD + FLASH_STORAGE_LOG_RECORD_COUNT)))
	{
		u16SourceOffset = (UINT16)(s->u16RdRegStartAddr - (UINT16)(RS485_ADDR_EVENT_RECORD - RS485_ADDR_RO_LCD));
		Sci_ACK_0x03_ReadRegs_EventRecord(t_u8BuffTemp);
	}
	else if ((s->u16RdRegStartAddr >= (UINT16)(RS485_ADDR_AGING_STATUS - RS485_ADDR_RO_LCD)) &&
		(s->u16RdRegStartAddr < (UINT16)(RS485_ADDR_AGING_STATUS - RS485_ADDR_RO_LCD + RS485_ADDR_AGING_STATUS_WORDS)))
	{
		u16SourceOffset = (UINT16)(s->u16RdRegStartAddr - (UINT16)(RS485_ADDR_AGING_STATUS - RS485_ADDR_RO_LCD));
		Sci_PutFactoryAgingStatusWords(t_u8BuffTemp, &i);
	}
	else
	{
		switch (s->u16RdRegStartAddr)
		{
		case 0: // LCD
			break;
		case 1: // 上位机�三级保护�60+10=70�
			/* This legacy detailed record window was never populated. */
			Sci_PutZeroWordsBE(t_u8BuffTemp,&i,Record_len*7U);
			break;

		case 2: // 序列号，�件版�号，�件版��
			Sci_PutBytes(t_u8BuffTemp, &i, ProductionInfor.BMS_SerialNumber, PRODUCT_ID_LENGTH_MAX);
			Sci_PutBytes(t_u8BuffTemp, &i, ProductionInfor.BMS_HardWareVersion, PRODUCT_ID_LENGTH_MAX);
			Sci_PutBytes(t_u8BuffTemp, &i, ProductionInfor.BMS_SoftWareVersion, PRODUCT_ID_LENGTH_MAX);
			break;

		case 8:
			Sci_ACK_0x03_ReadRegs_EventRecord(t_u8BuffTemp);
			break;

		default:
			s->u16RdRegStartAddr = 0;
			break;
		}
	}
	s->u16RdRegStartAddr = u16SourceOffset;
}

void Sci_ACK_0x03_ReadRegs_Data(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{
	UINT16 u16SciTemp;
	UINT16 i = 0, j;
	UINT32 status_snapshot;
	UINT32 feature_mask;
	AFE_CURRENT_DIAG current_diag;

	AfeCurrent_GetDiagnostics(&current_diag);

	for (j = 0; j < 63; j++)
	{ // 0xD000_63
		if ((g_u8CurrentDiagVcellDisplayEnable != 0U) &&
			(j >= 24U) && (j <= 31U))
		{
			/*
			 * Diagnostic display is explicitly enabled by the host. Only the
			 * Modbus D000 readback overlays unused V25~V32; the real
			 * g_stCellInfoReport.u16VCell[] remains untouched, so
			 * CAN/protection/SOC keep their original data.
			 */
			u16SciTemp = Sci_GetCurrentDiagVcellWord(&current_diag, j);
		}
		else
		{
			u16SciTemp = *(&g_stCellInfoReport.u16VCell[0] + j);
		}
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}

	// 0xD100_33
	u16SciTemp = (UINT16)(RTC_time.RTC_Time_Month) | (RTC_time.RTC_Time_Year << 8);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	u16SciTemp = (UINT16)(RTC_time.RTC_Time_Hour) | (RTC_time.RTC_Time_Day << 8);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	u16SciTemp = (UINT16)(RTC_time.RTC_Time_Second) | (RTC_time.RTC_Time_Minute << 8);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	Sci_PutZeroWordsBE(t_u8BuffTemp, &i, 4U);
	Sci_PutLatestFaultWords(t_u8BuffTemp, &i);

	for (j = 0; j < 12; j++)
	{ // 0xD002到这里�
		u16SciTemp = ((*(&System_ErrFlag.u8ErrFlag_Com_AFE1 + 2 * j)) << 8) | (*(&System_ErrFlag.u8ErrFlag_Com_AFE1 + 2 * j + 1));
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}

	status_snapshot = SystemRuntime_GetStatusSnapshot();
	feature_mask = 0;
	switch (OPEN)
	{
	case 0:
		u16SciTemp = ((~((UINT16)(status_snapshot & 0x0000FFFF))) & 0x00FE) | (((UINT16)(status_snapshot & 0x0000FFFF)) & 0xFF01);
		break;
	case 1:
		u16SciTemp = (UINT16)(status_snapshot & 0x0000FFFF);
		break;
	default:
		u16SciTemp = (UINT16)(status_snapshot & 0x0000FFFF);
		break;
	}
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	u16SciTemp = (UINT16)(status_snapshot >> 16);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	u16SciTemp = (UINT16)(feature_mask & 0x0000FFFF);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	u16SciTemp = (UINT16)(feature_mask >> 16);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	Sci_PutZeroWordsBE(t_u8BuffTemp, &i, 8U);

	// 0xD200_2: last Cortex fault reason and inverse snapshot.
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
	PWR_BackupAccessCmd(ENABLE);
	u16SciTemp = BKP_ReadBackupRegister(FAULT_BKP_REASON_REG);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	u16SciTemp = BKP_ReadBackupRegister(FAULT_BKP_REASON_INV_REG);
	Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);

	/* SOC_TEST status padding (16 words) — retained for protocol compatibility */
	Sci_PutZeroWordsBE(t_u8BuffTemp, &i, 16U);
}

/*=================================================================
 * FUNCTION: Sci_Tx_RW_Fun
 * PURPOSE : 将需要发送的数据进�更�
 * INPUT:    void
 *
 * RETURN:   void
 *
 * CALLS:    void
 *
 * CALLED BY:Sci2_Updata()
 *
 *=================================================================*/
void Sci_ACK_0x03_RW_Data_Pro(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{ // 65�
	UINT16 u16SciTemp;
	UINT16 i, j;
	i = 0;
	for (j = 0; j < E2P_PARA_NUM_PROTECT; j++)
	{
		memcpy(&u16SciTemp,(const UINT8 *)&PRT_E2ROMParas+j*sizeof(u16SciTemp),sizeof(u16SciTemp));
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}
}

void Sci_ACK_0x03_RW_Data_Cali(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{ // 94�
	UINT16 u16SciTemp;
	UINT16 i, j;
	i = 0;
	for (j = 0; j < KB_NUM; j++)
	{
		u16SciTemp = g_u16CalibCoefK[j];
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
		if ((j == (UINT16)MDL_ICHG) || (j == (UINT16)MDL_IDSG))
		{
			u16SciTemp = (UINT16)CurrentCalibration_EncodeReadbackB((int16_t)g_i16CalibCoefB[j]);
		}
		else
		{
			u16SciTemp = (UINT16)g_i16CalibCoefB[j];
		}
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}
}

static UINT16 Sci_GetSocTableWord(UINT16 index)
{
#if (PROJECT_CFG_BAT_CHEMISTRY == 1)
	return SOC_Table_LiFePO[index];
#else
	return SocTable_TernaryLi[index];
#endif
}

void Sci_ACK_0x03_RW_Data_Other(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{ // 86
	UINT16 u16SciTemp;
	UINT16 i, j;
	i = 0;
	for (j = 0; j < SOC_TABLE_SIZE; j++)
	{ // 由于GetEndValue()函数的问题，�能混在一�
		u16SciTemp = Sci_GetSocTableWord(j);
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}

	/* CopperLoss + CopperLoss_Num slots (32 words) — retained for protocol compatibility */
	for (j = 0; j < 32U; j++)
	{
		Sci_PutWordBE(t_u8BuffTemp, &i, 0U);
	}

	for (j = 0; j < E2P_PARA_NUM_RTC; j++)
	{
		memcpy(&u16SciTemp,(const UINT8 *)&RTC_time+j*sizeof(u16SciTemp),sizeof(u16SciTemp));
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}
}

void Sci_ACK_0x03_RW_Data_OtherCanAdd(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{ // 32�
	UINT16 u16SciTemp;
	UINT16 i = 0, j;

	for (j = 0; j < E2P_PARA_NUM_OTHER_ELEMENT1; j++)
	{
		memcpy(&u16SciTemp,(const UINT8 *)&OtherElement+j*sizeof(u16SciTemp),sizeof(u16SciTemp));
		Sci_PutWordBE(t_u8BuffTemp, &i, u16SciTemp);
	}
}

void Sci_ACK_0x03(struct RS485MSG *s)
{
	UINT8 i = 0U;
	UINT16 u16SciTemp;
	if (s->AckType == RS485_ACK_POS)
	{
        memset(g_u8SCITxBuff,0,sizeof(g_u8SCITxBuff));
		if (s->u16RdRegStartAddrActure >= RS485_ADDR_RW_CALIB)
		{
			if (s->u16RdRegStartAddrActure >= RS485_ADDR_RO_START0)
			{
				Sci_ACK_0x03_ReadRegs_Data(s, g_u8SCITxBuff);
			}
			else if (s->u16RdRegStartAddrActure >= RS485_ADDR_RO_LCD)
			{
				Sci_ACK_0x03_ReadRegs_LCD(s, g_u8SCITxBuff);
			}
			else if (s->u16RdRegStartAddrActure >= RS485_ADDR_RW_AFE_PARAMETER)
			{
				Sci_ACK_0x03_RW_AFE_Parameters(s, g_u8SCITxBuff);
			}
			else if (s->u16RdRegStartAddrActure >= RS485_ADDR_RW_OTHER_CANADD)
			{
				Sci_ACK_0x03_RW_Data_OtherCanAdd(s, g_u8SCITxBuff);
			}
			else if (s->u16RdRegStartAddrActure >= RS485_ADDR_RW_OTHER)
			{
				Sci_ACK_0x03_RW_Data_Other(s, g_u8SCITxBuff);
			}
			else if (s->u16RdRegStartAddrActure >= RS485_ADDR_RW_PORTECT)
			{
				Sci_ACK_0x03_RW_Data_Pro(s, g_u8SCITxBuff);
			}
			else
			{
				Sci_ACK_0x03_RW_Data_Cali(s, g_u8SCITxBuff);
			}
			// 头码，前三个字节保持不变
			s->u16Buffer[0] = (s->u16Buffer[0] != 0) ? RS485_SLAVE_ADDR : s->u16Buffer[0];
			s->u16Buffer[1] = s->enRs485CmdType;
			s->u16Buffer[2] = s->u16RdRegByteNum;
			// 数据
			for (i = 0; i < (s->u16RdRegByteNum); i++)
			{
				s->u16Buffer[i + 3] = g_u8SCITxBuff[i + ((s->u16RdRegStartAddr) << 1)];
			}
			i = s->u16RdRegByteNum + 3;
		}
	}
	else
	{
		i = 1;
		s->u16Buffer[i++] = s->enRs485CmdType | 0x80;
		s->u16Buffer[i++] = s->ErrorType;
	}
	u16SciTemp = Sci_CRC16RTU((UINT8 *)s->u16Buffer, i);
	s->u16Buffer[i++] = u16SciTemp & 0x00FF;
	s->u16Buffer[i++] = u16SciTemp >> 8;
	s->AckLenth = i;

	s->ptr_no = 0;
	s->csr = RS485_STA_TX_COMPLETE;
}

void Sci_ACK_0x06_0x10(struct RS485MSG *s)
{
	UINT8 i;
	UINT16 u16SciTemp;

	if (s->AckType == RS485_ACK_POS)
	{
		i = 6;
	}
	else
	{
		i = 1;
		s->u16Buffer[i++] = s->enRs485CmdType | 0x80;
		s->u16Buffer[i++] = s->ErrorType;
	}

	u16SciTemp = Sci_CRC16RTU((UINT8 *)s->u16Buffer, i);
	s->u16Buffer[i++] = u16SciTemp & 0x00FF;
	s->u16Buffer[i++] = u16SciTemp >> 8;
	s->AckLenth = i;

	s->ptr_no = 0;
	s->csr = RS485_STA_TX_COMPLETE;
}

UINT8 Sci_HostReadWords(UINT16 u16StartAddr, UINT16 u16Count, UINT16 *pu16Words)
{
	struct RS485MSG stMsg;
	UINT16 i;

	if ((pu16Words == 0) ||
		(u16Count == 0U) ||
		((u16Count << 1) > (UINT16)(RS485_MAX_BUFFER_SIZE - 5U)))
	{
		return RS485_ERROR_DATA_INVALID;
	}

	memset(&stMsg, 0, sizeof(stMsg));
	stMsg.AckType = RS485_ACK_POS;
	stMsg.ErrorType = RS485_ERROR_NULL;
	stMsg.enRs485CmdType = RS485_CMD_READ_REGS;
	stMsg.u16Buffer[0] = RS485_SLAVE_ADDR;
	stMsg.u16Buffer[1] = RS485_CMD_READ_REGS;
	stMsg.u16Buffer[2] = (UINT8)(u16StartAddr >> 8);
	stMsg.u16Buffer[3] = (UINT8)u16StartAddr;
	stMsg.u16Buffer[4] = (UINT8)(u16Count >> 8);
	stMsg.u16Buffer[5] = (UINT8)u16Count;

	Sci_Deal_ReadRegs_0x03(&stMsg);
	if (stMsg.AckType != RS485_ACK_POS)
	{
		return stMsg.ErrorType;
	}

	Sci_ACK_0x03(&stMsg);
	if ((stMsg.AckType != RS485_ACK_POS) ||
		(stMsg.AckLenth < (UINT8)(5U + (u16Count << 1))) ||
		(stMsg.u16Buffer[1] != RS485_CMD_READ_REGS) ||
		(stMsg.u16Buffer[2] != (UINT8)(u16Count << 1)))
	{
		return (stMsg.ErrorType != RS485_ERROR_NULL) ? stMsg.ErrorType : RS485_ERROR_DATA_INVALID;
	}

	for (i = 0; i < u16Count; ++i)
	{
		pu16Words[i] = (UINT16)(((UINT16)stMsg.u16Buffer[3U + (i << 1)] << 8) |
								stMsg.u16Buffer[4U + (i << 1)]);
	}

	return 0U;
}

UINT8 Sci_HostWriteWords(UINT16 u16StartAddr, const UINT16 *pu16Words, UINT16 u16Count)
{
	struct RS485MSG stMsg;
	UINT16 i;

	if ((pu16Words == 0) ||
		(u16Count == 0U) ||
		((u16Count << 1) > (UINT16)(RS485_MAX_BUFFER_SIZE - 9U)))
	{
		return RS485_ERROR_DATA_INVALID;
	}

	memset(&stMsg, 0, sizeof(stMsg));
	stMsg.AckType = RS485_ACK_POS;
	stMsg.ErrorType = RS485_ERROR_NULL;
	stMsg.u16Buffer[0] = RS485_SLAVE_ADDR;

	if ((u16Count == 1U) && (u16StartAddr < RS485_ADDR_RW_CALIB))
	{
		stMsg.enRs485CmdType = RS485_CMD_WRITE_REG;
		stMsg.u16Buffer[1] = RS485_CMD_WRITE_REG;
		stMsg.u16Buffer[2] = (UINT8)(u16StartAddr >> 8);
		stMsg.u16Buffer[3] = (UINT8)u16StartAddr;
		stMsg.u16Buffer[4] = (UINT8)(pu16Words[0] >> 8);
		stMsg.u16Buffer[5] = (UINT8)pu16Words[0];
		Sci_Deal_WrReg_0x06(&stMsg);
	}
	else
	{
		stMsg.enRs485CmdType = RS485_CMD_WRITE_REGS;
		stMsg.u16Buffer[1] = RS485_CMD_WRITE_REGS;
		stMsg.u16Buffer[2] = (UINT8)(u16StartAddr >> 8);
		stMsg.u16Buffer[3] = (UINT8)u16StartAddr;
		stMsg.u16Buffer[4] = (UINT8)(u16Count >> 8);
		stMsg.u16Buffer[5] = (UINT8)u16Count;
		stMsg.u16Buffer[6] = (UINT8)(u16Count << 1);
		for (i = 0; i < u16Count; ++i)
		{
			stMsg.u16Buffer[7U + (i << 1)] = (UINT8)(pu16Words[i] >> 8);
			stMsg.u16Buffer[8U + (i << 1)] = (UINT8)pu16Words[i];
		}
		Sci_Deal_WrRegs_0x10(&stMsg);
	}

	if (stMsg.AckType != RS485_ACK_POS)
	{
		return stMsg.ErrorType;
	}

	return 0U;
}

void Sci_WrRegs_0x10_CalibCoef(UINT16 u16Channel, struct RS485MSG *s)
{
	UINT16 u16WrRegNum;
	UINT16 k;
	UINT16 b_raw;
	UINT16 calib_index;
	UINT16 old_k;
	INT16 b;
	INT16 old_b;

	/*
	 * Current K/B follows the historical pair-write protocol:
	 *   ICHGCALIB_K + ICHGCALIB_B
	 *   IDISCHGCALIB_K + IDISCHGCALIB_B
	 * Exactly two registers must be written atomically.
	 */
	if ((u16Channel != RS485_CMD_ADDR_ICHGCALIB_K) &&
		(u16Channel != RS485_CMD_ADDR_IDISCHGCALIB_K))
	{
		Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
		return;
	}

	u16WrRegNum = Sci_GetWrRegNum(s);
	if (!Sci_WrRegsByteCountValid(s, u16WrRegNum) || (u16WrRegNum != 2U))
	{
		Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
		return;
	}

	k = Sci_GetWrValue(s, 0U);
	b_raw = Sci_GetWrValue(s, 1U);
	b = (INT16)CurrentCalibration_DecodeWriteProtocolB((uint16_t)b_raw);

	if ((k < CURRENT_CAL_K_MIN) || (k > CURRENT_CAL_K_MAX) ||
		(b < CURRENT_CAL_B_MIN_Q10_A) || (b > CURRENT_CAL_B_MAX_Q10_A))
	{
		Sci_SetWrError(s, RS485_ERROR_DATA_INVALID);
		return;
	}

	calib_index = (u16Channel == RS485_CMD_ADDR_ICHGCALIB_K) ?
		(UINT16)MDL_ICHG : (UINT16)MDL_IDSG;
	old_k = g_u16CalibCoefK[calib_index];
	old_b = g_i16CalibCoefB[calib_index];

	g_u16CalibCoefK[calib_index] = k;
	g_i16CalibCoefB[calib_index] = b;

	if (!ConfigStore_Save())
	{
		g_u16CalibCoefK[calib_index] = old_k;
		g_i16CalibCoefB[calib_index] = old_b;
		Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
	}
}

// 节省了很多代码量吧？
void Sci_WrRegs_0x10_Protect(UINT16 u16Channel, struct RS485MSG *s)
{
    UINT16 offset=(UINT16)(u16Channel-RS485_CMD_ADDR_VCELL_OVP_FIRST);
    UINT16 count=Sci_GetWrRegNum(s),i,value;
    UINT16 words[E2P_PARA_NUM_PROTECT],lo[E2P_PARA_NUM_PROTECT],hi[E2P_PARA_NUM_PROTECT];
    const struct PRT_E2ROM_PARAS lower=E2P_PROTECT_MIN_PRT,upper=E2P_PROTECT_MAX_PRT;
    struct PRT_E2ROM_PARAS old=PRT_E2ROMParas;
    if (!Sci_WrRegsByteCountValid(s,count) || !Sci_RangeFits(offset,count,E2P_PARA_NUM_PROTECT)) {
        Sci_SetWrError(s,RS485_ERROR_DATA_INVALID); return;
    }
    memcpy(words,&old,sizeof(words));
    memcpy(lo,&lower,sizeof(lo)); memcpy(hi,&upper,sizeof(hi));
    for (i=0U;i<count;++i) {
        value=Sci_GetWrValue(s,i);
        if (value<lo[offset+i] || value>hi[offset+i]) {
            Sci_SetWrError(s,RS485_ERROR_DATA_INVALID); return;
        }
        words[offset+i]=value;
    }
    if (!memcmp(words,&old,sizeof(words))) return;
    memcpy(&PRT_E2ROMParas,words,sizeof(words));
    if (!ConfigStore_Save()) {
        PRT_E2ROMParas=old;
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID); return;
    }
    Protection_Interrupt();
}

void Sci_WrRegs_0x10_SocTable(struct RS485MSG *s)
{
	s->AckType = RS485_ACK_NEG;
	s->ErrorType = RS485_ERROR_CMD_INVALID;
}

void Sci_WrRegs_0x10_RTC(struct RS485MSG *s)
{
    Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
}

static void scale_pack_limits(UINT16 previous, UINT16 next)
{
    ProtectionLimit limits[PROT_COUNT];
    unsigned i;
    if (previous==next || !previous) return;
    memcpy(limits,&PRT_E2ROMParas,sizeof(limits));
    for (i=PROT_PACK_OV;i<=PROT_PACK_UV;++i) {
        ProtectionLimit *l=&limits[i];
        l->alarm1=(UINT16)(((UINT32)l->alarm1*next+previous/2U)/previous);
        l->alarm2=(UINT16)(((UINT32)l->alarm2*next+previous/2U)/previous);
        l->trip=(UINT16)(((UINT32)l->trip*next+previous/2U)/previous);
        l->release=(UINT16)(((UINT32)l->release*next+previous/2U)/previous);
    }
    memcpy(&PRT_E2ROMParas,limits,sizeof(limits));
}

void Sci_WrRegs_0x10_OtherElement(UINT16 u16Channel, struct RS485MSG *s)
{
    UINT16 offset=(UINT16)(u16Channel-RS485_CMD_ADDR_BALANCE_OV);
    UINT16 count= Sci_GetWrRegNum(s), i, value, requested_cycles;
    UINT16 words[E2P_PARA_NUM_OTHER_ELEMENT1], old_words[E2P_PARA_NUM_OTHER_ELEMENT1];
    UINT16 lo[E2P_PARA_NUM_OTHER_ELEMENT1], hi[E2P_PARA_NUM_OTHER_ELEMENT1];
    const struct OTHER_ELEMENT omin=OtherElement_min, omax=OtherElement_max;
    struct OTHER_ELEMENT old=OtherElement;
    struct PRT_E2ROM_PARAS old_protect=PRT_E2ROMParas;
    UINT16 old_short_delay=AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue;
    UINT16 old_short_current=AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue;
    if (!Sci_WrRegsByteCountValid(s,count) || !Sci_RangeFits(offset,count,E2P_PARA_NUM_OTHER_ELEMENT1)) {
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID); return;
    }
    memcpy(words,&OtherElement,sizeof(words)); memcpy(old_words,words,sizeof(words));
    memcpy(lo,&omin,sizeof(lo)); memcpy(hi,&omax,sizeof(hi));
    for (i=0U;i<count;++i) {
        UINT16 index=offset+i;
        value=Sci_GetWrValue(s,i);
        if (!ConfigStore_OtherWritable(index)) {
            if (value!=words[index]) { Sci_SetWrError(s,RS485_ERROR_RONLY_NO_W); return; }
        } else if (value<lo[index] || value>hi[index]) {
            Sci_SetWrError(s,RS485_ERROR_DATA_INVALID); return;
        }
        words[index]=value;
    }
    if (!memcmp(words,old_words,sizeof(words))) return;
    memcpy(&OtherElement,words,sizeof(words));
    requested_cycles=OtherElement.u16Soc_Cycle_times;
    OtherElement.u16Soc_Cycle_times=old.u16Soc_Cycle_times;
    if (!memcmp(&OtherElement,&old,sizeof(old))) {
        if (!SOC_SetCycles(requested_cycles)) Sci_SetWrError(s,RS485_ERROR_CMD_INVALID);
        return;
    }
    AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue=OtherElement.u16CBC_DelayT;
    AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue=OtherElement.u16CBC_Cur_DSG;
    scale_pack_limits(old.u16Sys_SeriesNum,OtherElement.u16Sys_SeriesNum);
    if (!ConfigStore_Save()) {
        OtherElement=old;
        PRT_E2ROMParas=old_protect;
        AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue=old_short_delay;
        AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue=old_short_current;
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID);
        return;
    }
    Sci_ApplyOtherElementSideEffects(&old);
    if (requested_cycles!=old.u16Soc_Cycle_times && !SOC_SetCycles(requested_cycles))
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID);
}

void Sci_WrRegs_0x10_FlashConnect(struct RS485MSG *s)
{
	UINT16 u16WrRegNum;
	u16WrRegNum = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	if (u16WrRegNum == 1)
	{
		if (AppUpgrade_RequestIap() == 0U)
		{
			// System_ERROR_UserCallback(ERROR_FLASH);
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
		}
		else
		{
			u8FlashUpdateE2PROM = 1;
		}
	}
	else
	{
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_CMD_INVALID;
	}
}

/* 把BMS序列号，�件版�号， �件版�号写� ohterInfor结构�
 * startADDR  如起始地�
 */
void Sci_WrRegs_0x10_SN_Version(UINT16 startADDR, struct RS485MSG *s)
{
    UINT16 count = (UINT16)((UINT16)s->u16Buffer[5] + ((UINT16)s->u16Buffer[4] << 8));
    UINT8 serial[PRODUCT_ID_LENGTH_MAX];
    UINT16 length;
    if (startADDR != RS485_ADDR_SN_SERIAL_NUM ||
        count == 0U || count > PRODUCT_ID_LENGTH_MAX/2U ||
        !Sci_WrRegsByteCountValid(s, count)) {
        Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
        return;
    }
    Sci_CopyProductIdBytes(serial, &length, s, (UINT16)(count*2U));
    if (!ProductionID_SetSerial(serial))
        Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
}

void Sci_WrReg_0x06_Reset_CalibCoef(struct RS485MSG *s)
{
	UINT16 command;
	UINT16 old_chg_k;
	UINT16 old_dsg_k;
	INT16 old_chg_b;
	INT16 old_dsg_b;
	UINT8 reset_chg = 0U;
	UINT8 reset_dsg = 0U;

	command = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	switch (command)
	{
	case 0x0001U: /* reset both current K/B pairs */
		reset_chg = 1U;
		reset_dsg = 1U;
		break;
	case 0x55AFU: /* historical: reset discharge current K/B */
		reset_dsg = 1U;
		break;
	case 0x55B0U: /* historical: reset charge current K/B */
		reset_chg = 1U;
		break;
	default:
		Sci_SetWrError(s, RS485_ERROR_DATA_INVALID);
		return;
	}

	old_chg_k = g_u16CalibCoefK[MDL_ICHG];
	old_chg_b = g_i16CalibCoefB[MDL_ICHG];
	old_dsg_k = g_u16CalibCoefK[MDL_IDSG];
	old_dsg_b = g_i16CalibCoefB[MDL_IDSG];

	if (reset_chg != 0U)
	{
		g_u16CalibCoefK[MDL_ICHG] = SYSKDEFAULT;
		g_i16CalibCoefB[MDL_ICHG] = SYSBDEFAULT;
	}
	if (reset_dsg != 0U)
	{
		g_u16CalibCoefK[MDL_IDSG] = SYSKDEFAULT;
		g_i16CalibCoefB[MDL_IDSG] = SYSBDEFAULT;
	}

	if (!ConfigStore_Save())
	{
		g_u16CalibCoefK[MDL_ICHG] = old_chg_k;
		g_i16CalibCoefB[MDL_ICHG] = old_chg_b;
		g_u16CalibCoefK[MDL_IDSG] = old_dsg_k;
		g_i16CalibCoefB[MDL_IDSG] = old_dsg_b;
		Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
	}
}

void Sci_WrReg_0x06_Reset_ProtectRecord(struct RS485MSG *s)
{
    if ((s->u16Buffer[5]+(s->u16Buffer[4]<<8))==1U)
        LogRecord_ClearRecentFaults();
    else {
        s->AckType=RS485_ACK_NEG;
        s->ErrorType=RS485_ERROR_DATA_INVALID;
    }
}

void Sci_WrReg_0x06_Reset_ProtectElement(struct RS485MSG *s)
{
    const struct PRT_E2ROM_PARAS defaults=E2P_PROTECT_DEFAULT_PRT;
    struct PRT_E2ROM_PARAS old=PRT_E2ROMParas;
    if ((s->u16Buffer[5]+(s->u16Buffer[4]<<8))!=1U) {
        Sci_SetWrError(s,RS485_ERROR_DATA_INVALID); return;
    }
    PRT_E2ROMParas=defaults;
    scale_pack_limits(SNum,SeriesNum);
    if (!ConfigStore_Save()) {
        PRT_E2ROMParas=old;
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID); return;
    }
    Protection_Interrupt();
}

void Sci_WrReg_0x06_Reset_OtherCanAdd(struct RS485MSG *s)
{
    const struct OTHER_ELEMENT defaults=OtherElement_default;
    struct OTHER_ELEMENT old=OtherElement;
    struct PRT_E2ROM_PARAS old_protect=PRT_E2ROMParas;
    if ((UINT16)(s->u16Buffer[5]+(s->u16Buffer[4]<<8))!=1U) {
        Sci_SetWrError(s,RS485_ERROR_DATA_INVALID); return;
    }
    OtherElement=defaults;
    OtherElement.u16Soc_Cycle_times=old.u16Soc_Cycle_times;
    OtherElement.u16CBC_DelayT=AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue;
    OtherElement.u16CBC_Cur_DSG=AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue;
    scale_pack_limits(old.u16Sys_SeriesNum,OtherElement.u16Sys_SeriesNum);
    if (!ConfigStore_Save()) {
        OtherElement=old;
        PRT_E2ROMParas=old_protect;
        Sci_SetWrError(s,RS485_ERROR_CMD_INVALID); return;
    }
    Sci_ApplyOtherElementSideEffects(&old);
}

void Sci_WrReg_0x06_BMS_FunctionON(struct RS485MSG *s)
{
	UINT16 u16SciRegData;
	u16SciRegData = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	if (Sci_BmsFunctionIdIsSupported(u16SciRegData))
	{
		switch (u16SciRegData)
		{		// 如果�以下功能�打开，则�要初始化验证，别的功能直接关就好
		case 1: // 均衡
			break;
		case 3: // MOS或�接触器功能
			break;
		case SCI_BMS_FUNCTION_CURRENT_DIAG_DISPLAY:
			g_u8CurrentDiagVcellDisplayEnable = 1U;
			break;
		case 8: // �活模拟前端AFE1
			break;
		case 0x0A: 
			Power_RequestStop();
			break;
		default:
			break;
		}
		
	}
	else
	{
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_DATA_INVALID;
	}
}

void Sci_WrReg_0x06_BMS_FunctionOFF(struct RS485MSG *s)
{
	UINT16 u16SciRegData;
	u16SciRegData = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	if (Sci_BmsFunctionIdIsSupported(u16SciRegData))
	{
		if (u16SciRegData == SCI_BMS_FUNCTION_CURRENT_DIAG_DISPLAY)
		{
			g_u8CurrentDiagVcellDisplayEnable = 0U;
		}
	}
	else
	{
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_DATA_INVALID;
	}
}

void Sci_WrReg_0x06_SetSocOnce(struct RS485MSG *s)
{
	UINT16 u16SciRegData;
	u16SciRegData = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	if (u16SciRegData <= 100)
	{
		if (!SOC_RequestSetOnce((UINT8)u16SciRegData)) Sci_SetWrError(s, RS485_ERROR_CMD_INVALID);
	}
	else
	{
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_DATA_INVALID;
	}
}





