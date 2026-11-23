#include "main.h"
#include "SH367309_DataDeal.h"
#include "string.h"

int AFE_PARAM_WRITE_Flag = 1;

static const UINT16 s_sh_afe_ocd1v_occv[16] = {20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 160, 180, 200};
const UINT16 g_u16ShAfeScvTable[16] = {50, 80, 110, 140, 170, 200, 230, 260, 290, 320, 350, 400, 500, 600, 800, 1000};
static const UINT16 s_sh_afe_ovt_uvt[16] = {100, 200, 300, 400, 600, 800, 1000, 2000, 3000, 4000, 6000, 8000, 10000, 20000, 30000, 40000};
const UINT16 g_u16ShAfeSctTable[16] = {0, 64, 128, 192, 256, 320, 384, 448, 512, 576, 640, 704, 768, 832, 896, 960};
static const UINT16 s_sh_afe_ocd1t[16] = {50, 100, 200, 400, 600, 800, 1000, 2000, 4000, 6000, 8000, 10000, 15000, 20000, 30000, 40000};
static const UINT16 s_sh_afe_occt_ocd2t[16] = {10, 20, 40, 60, 80, 100, 200, 400, 600, 800, 1000, 2000, 4000, 8000, 10000, 20000};

AFE_ROM_PARAMETERS_TypeDef AFE_ROM_PARAMETERS_Struction = {0};
AFE_Parameters_RS485_Typedef AFE_Parameters_RS485_Struction = AFE_PARAMETERS_RS485_STRUCTION_DEFAULT;

extern UINT8 ucMTPBuffer[26];
extern const UINT16 iSheldTemp_10K_NTC[141];


int Choose_Right_Value(UINT32 cur_Value, const UINT16 *AFE_list)
{
	int i = 0;
	for (i = 0; i < 15; i++)
	{
		if (cur_Value <= AFE_list[i])
		{
			break;
		}
	}
	return i;
}

UINT8 AFE_ValidateSettings(const UINT16 values[AFE_PARAMETES_TOTAL_LENGTH],
                           UINT16 series, UINT16 shunt, UINT16 parallel)
{
    const AFE_Value_Typedef *parameters = &AFE_Parameters_RS485_Struction.u16VcellOvp;
    UINT32 shunt_factor;
    UINT16 i;

    if (series < 5U || series > 16U || shunt == 0U || parallel == 0U) return 0U;
    shunt_factor = ((UINT32)parallel * 1000U) / shunt;
    if (!shunt_factor) return 0U;
    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i)
        if (values[i]<parameters[i].minValue || values[i]>parameters[i].maxValue) return 0U;
    for (i=14U; i<22U; ++i)
        if (values[i]/10U >= sizeof(iSheldTemp_10K_NTC)/sizeof(iSheldTemp_10K_NTC[0])) return 0U;

    /* Compare the actual encoded voltage resolution and reject silent LUT saturation. */
    return (UINT8)(values[0]/5U > values[1]/5U && values[3]/20U < values[4]/20U &&
        values[14]/10U > values[15]/10U && values[16]/10U < values[17]/10U &&
        values[18]/10U > values[19]/10U && values[20]/10U < values[21]/10U &&
        (UINT32)values[2]*10U <= s_sh_afe_ovt_uvt[15] &&
        (UINT32)values[5]*10U <= s_sh_afe_ovt_uvt[15] &&
        (UINT32)values[8]*100U/shunt_factor <= s_sh_afe_ocd1v_occv[15] &&
        (UINT32)values[9]*10U <= s_sh_afe_occt_ocd2t[15] &&
        (UINT32)values[12]*100U/shunt_factor <= s_sh_afe_ocd1v_occv[15] &&
        (UINT32)values[13]*10U <= s_sh_afe_ocd1t[15] &&
        (UINT32)values[22]*1000U/shunt_factor <= g_u16ShAfeScvTable[15] &&
        values[23] <= g_u16ShAfeSctTable[15]);
}

static UINT8 AFE_BuildRomProfile(AFE_ROM_PARAMETERS_TypeDef *profile, UINT16 series,
                                 UINT16 shunt, UINT16 parallel, UINT8 *tr)
{
    UINT16 values[AFE_PARAMETES_TOTAL_LENGTH];
    const AFE_Value_Typedef *parameters = &AFE_Parameters_RS485_Struction.u16VcellOvp;
    UINT16 AFE_TEMPERATURE[8];
    UINT32 shunt_factor, tr_res, temp = 0U;
    UINT16 i;

    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i) values[i]=parameters[i].curValue;
    if (!AFE_ValidateSettings(values,series,shunt,parallel) || !MTPRead(0x19,1,tr))
        return 0U;
    *tr &= 0x7FU;
    tr_res = 680U + 5U * (*tr);
    shunt_factor = ((UINT32)parallel * 1000U) / shunt;
    memcpy(profile,ucMTPBuffer,sizeof(*profile));
    ((UINT8 *)profile)[25] = *tr;

	profile->m00H_01H.CN = series;
	profile->m00H_01H.CTLC = 3;
	// todo 待测试均衡
	profile->m00H_01H.BAL = 0;
	// temp = (OtherElement.u16Balance_OpenVoltage + 10) / 20;
#ifdef TERNARYLI
	temp = (4180 + 10) / 20;
	if (temp > 0xFF)
	{
		temp = 0xFF;
	}
#elif (defined(LIFEPO))
	temp = (3400 + 10) / 20;
	if (temp > 0xFF)
	{
		temp = 0xFF;
	}
#endif

	profile->m08H_09H.BALV = (UINT8)temp;

	profile->m02H_03H.OVH = ((AFE_Parameters_RS485_Struction.u16VcellOvp.curValue / 5) >> 8) & 0x3;
	profile->m02H_03H.OVL = (AFE_Parameters_RS485_Struction.u16VcellOvp.curValue / 5) & 0x00FF;
	temp = AFE_Parameters_RS485_Struction.u16VcellOvp_Filter.curValue * 10;
	profile->m02H_03H.OVT = Choose_Right_Value(temp, s_sh_afe_ovt_uvt);
	profile->m04H_05H.OVRH = ((AFE_Parameters_RS485_Struction.u16VcellOvp_Rcv.curValue / 5) >> 8) & 0x3;
	profile->m04H_05H.OVRL = (AFE_Parameters_RS485_Struction.u16VcellOvp_Rcv.curValue / 5) & 0x00FF;

	temp = AFE_Parameters_RS485_Struction.u16VcellUvp_Filter.curValue * 10;
	profile->m04H_05H.UVT = Choose_Right_Value(temp, s_sh_afe_ovt_uvt);
	profile->m06H_07H.UV = (AFE_Parameters_RS485_Struction.u16VcellUvp.curValue / 20) & 0x00FF;
	profile->m06H_07H.UVR = (AFE_Parameters_RS485_Struction.u16VcellUvp_Rcv.curValue / 20) & 0x00FF;

	temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Second.curValue * 100 / shunt_factor;
	profile->m0CH_0DH.OCD1V = Choose_Right_Value(temp, s_sh_afe_ocd1v_occv);
	temp = (UINT32)AFE_Parameters_RS485_Struction.u16IdsgOcp_Filter_Second.curValue * 10U;
	profile->m0CH_0DH.OCD1T = Choose_Right_Value(temp, s_sh_afe_ocd1t);

	// temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Second.curValue * 100 / shunt_factor;
	// profile->m0CH_0DH.OCD2V = Choose_Right_Value(temp, s_sh_afe_ocd2v);
	// temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Filter_Second.curValue * 10;
	// profile->m0CH_0DH.OCD2T = Choose_Right_Value(temp, s_sh_afe_occt_ocd2t);

	temp = AFE_Parameters_RS485_Struction.u16IchgOcp_Second.curValue * 100 / shunt_factor;
	profile->m0EH_0FH.OCCV = Choose_Right_Value(temp, s_sh_afe_ocd1v_occv);
	temp = AFE_Parameters_RS485_Struction.u16IchgOcp_Filter_Second.curValue * 10;
	profile->m0EH_0FH.OCCT = Choose_Right_Value(temp, s_sh_afe_occt_ocd2t);

	// InitShortCur();
	temp = AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue;
	profile->m0EH_0FH.SCT = Choose_Right_Value(temp, g_u16ShAfeSctTable);
	temp = AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue * 1000 / shunt_factor; // 当前对应多少mv
	profile->m0EH_0FH.SCV = Choose_Right_Value(temp, g_u16ShAfeScvTable);

	AFE_TEMPERATURE[0] = AFE_Parameters_RS485_Struction.u16TChgOTp.curValue / 10;
	AFE_TEMPERATURE[1] = AFE_Parameters_RS485_Struction.u16TChgOTp_Rcv.curValue / 10;
	AFE_TEMPERATURE[2] = AFE_Parameters_RS485_Struction.u16TchgUTp.curValue / 10;
	AFE_TEMPERATURE[3] = AFE_Parameters_RS485_Struction.u16TchgUTp_Rcv.curValue / 10;
	AFE_TEMPERATURE[4] = AFE_Parameters_RS485_Struction.u16TdischgOTp.curValue / 10;
	AFE_TEMPERATURE[5] = AFE_Parameters_RS485_Struction.u16TdischgOTp_Rcv.curValue / 10;
	AFE_TEMPERATURE[6] = AFE_Parameters_RS485_Struction.u16TdischgUTp.curValue / 10;
	AFE_TEMPERATURE[7] = AFE_Parameters_RS485_Struction.u16TdischgUTp_Rcv.curValue / 10;

	for (i = 0; i < 8; i++)
	{
		temp = iSheldTemp_10K_NTC[AFE_TEMPERATURE[i]];
		*(((UINT8 *)&profile->m11H_19H) + i) = (UINT8)(((UINT32)temp << 9) / ((UINT32)tr_res + temp));
	}
	return 1U;
}

UINT8 AFE_PreflightSettings(UINT16 series, UINT16 shunt, UINT16 parallel)
{
    AFE_ROM_PARAMETERS_TypeDef profile;
    UINT8 tr;
    return AFE_BuildRomProfile(&profile,series,shunt,parallel,&tr);
}

static UINT8 Refresh_Parameters(void)
{
    AFE_ROM_PARAMETERS_TypeDef profile;
    UINT8 tr;
    if (!AFE_BuildRomProfile(&profile,SeriesNum,OtherElement.u16Sys_CS_Res,
                            OtherElement.u16Sys_CS_Res_Num,&tr)) return 0U;
    AFE_ROM_PARAMETERS_Struction = profile;
    SH367309_Reg_Store.TR_ResRef = 680U + 5U * tr;
    g_u32CS_Res_AFE = ((UINT32)OtherElement.u16Sys_CS_Res_Num*1000U) / OtherElement.u16Sys_CS_Res;
    return 1U;
}

static void AFE_CopyCurValues(UINT16 *values)
{
	UINT16 i;
	AFE_Value_Typedef *param = &AFE_Parameters_RS485_Struction.u16VcellOvp;

	for (i = 0; i < AFE_PARAMETES_TOTAL_LENGTH; ++i)
	{
		values[i] = (param + i)->curValue;
	}
}

static void AFE_RestoreCurValues(const UINT16 *values)
{
	UINT16 i;
	AFE_Value_Typedef *param = &AFE_Parameters_RS485_Struction.u16VcellOvp;

	for (i = 0; i < AFE_PARAMETES_TOTAL_LENGTH; ++i)
	{
		(param + i)->curValue = values[i];
	}
}

static UINT8 AFE_SaveCurValuesToFlash(void)
{
	UINT16 values[AFE_PARAMETES_TOTAL_LENGTH];

	AFE_CopyCurValues(values);
	return StorageFlash_SaveAfeData(values, AFE_PARAMETES_TOTAL_LENGTH);
}

bool Write_Parameters(void)
{
	int i = 0;
	UINT8 temp[26] = {0};
	UINT8 verify[26] = {0};
	UINT8 *P = (UINT8 *)&AFE_ROM_PARAMETERS_Struction;

	if (!MTPRead(0x00, 25, temp))
	{
		return false;
	}

	for (i = 0; i < 25; i++)
	{
		if ((temp[i] != P[i]) && !MTPWriteROM((UINT8)i, 1, P + i))
		{
			return false;
		}
	}

	if (!MTPRead(0x00, 25, verify))
	{
		return false;
	}

	for (i = 0; i < 25; i++)
	{
		if (verify[i] != P[i])
		{
			return false;
		}
	}

	return true;
}

bool SH367309_UpdataAfeConfig(void)
{
	bool ret = false;
	UINT8 isdiff = 0;
	UINT8 can_compare = 0;
    UINT8 temp[25];

	if (AFE_PARAM_WRITE_Flag)
	{
		AFE_PARAM_WRITE_Flag = 0;
		if (!Refresh_Parameters())
		{
			AFE_PARAM_WRITE_Flag = 1;
			return false;
		}
		{
			int i = 0;
			UINT8 *P = (UINT8 *)&AFE_ROM_PARAMETERS_Struction;

			if (MTPRead(0x00, 25, temp))
			{
				can_compare = 1;
				for (i = 0; i < 25; i++)
				{
					if (temp[i] != P[i])
					{
						isdiff = 1;
						break;
					}
				}
			}
		}

		if (!can_compare)
		{
			AFE_PARAM_WRITE_Flag = 1;
			return false;
		}

		if (isdiff)
		{
			MCUO_AFE_VPRO = 1;
			Delay1ms(20);
			Feed_IWatchDog;

			ret = Write_Parameters();

			Feed_IWatchDog;
			MCUO_AFE_VPRO = 0;
			Delay1ms(1);

			/* No reset on failed/partial EEPROM programming. */
			close_ctlc();
			if (ret)
			{
				AFE_Reset();
				Delay1ms(5);
				if (AFE_IsReady() != 0U || !MTPRead(0x00,25,temp) ||
                    memcmp(temp,&AFE_ROM_PARAMETERS_Struction,25U)!=0)
                    ret = false;
			}
			if (!ret)
			{
				AFE_PARAM_WRITE_Flag = 1;
			}
		}
		else
		{
			ret = (AFE_IsReady() == 0U);
			if (!ret)
				AFE_PARAM_WRITE_Flag = 1;
		}
	}

	return ret;
}

UINT8 Sci_WrRegs_0x10_AFE_Parameters(UINT16 u16Channel, struct RS485MSG *s)
{
	UINT16 u16WrRegNum;
	UINT16 u16SciRegStartAddr;
	int i = 0;
	UINT16 offset = 0;
	AFE_Value_Typedef *parameters = &AFE_Parameters_RS485_Struction.u16VcellOvp;
	UINT16 snapshot[AFE_PARAMETES_TOTAL_LENGTH];
    UINT8 rom_changed = 0U, changed = 0U;
	(void)u16Channel;

	u16SciRegStartAddr = s->u16Buffer[3] + (s->u16Buffer[2] << 8);
	u16WrRegNum = s->u16Buffer[5] + (s->u16Buffer[4] << 8);

	if ((u16SciRegStartAddr >= RS485_CMD_ADDR_AFE_ROM_PARAMETERS_START) &&
		(u16SciRegStartAddr <= RS485_CMD_ADDR_AFE_ROM_PARAMETERS_END))
	{
		offset = u16SciRegStartAddr - RS485_CMD_ADDR_AFE_ROM_PARAMETERS_START;
		if (u16WrRegNum == 0U || u16WrRegNum > AFE_PARAMETES_TOTAL_LENGTH - offset ||
			s->u16Buffer[6] != u16WrRegNum * 2U)
		{
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
			return 1U;
		}
        AFE_CopyCurValues(snapshot);

        for (i = 0; i < u16WrRegNum; ++i)
        {
            UINT16 index = (UINT16)(offset + i);
            UINT16 value = (UINT16)(s->u16Buffer[8 + i * 2] |
                                    (s->u16Buffer[7 + i * 2] << 8));
            if (value == snapshot[index]) continue;
            if (index == 7U || index == 11U) {
                s->AckType = RS485_ACK_NEG;
                s->ErrorType = RS485_ERROR_DATA_INVALID;
                return 1U;
            }
            changed = 1U;
            if (index != 6U && index != 10U) rom_changed = 1U;
        }
        if (!changed) return 1U;
        if (rom_changed && AFE_GetParameterApplyStatus() == 1U) {
            s->AckType = RS485_ACK_NEG;
            s->ErrorType = RS485_ERROR_CMD_INVALID;
            return 1U;
        }
        Feed_IWatchDog;
		for (i = 0; i < u16WrRegNum; i++)
		{
			parameters[i + offset].curValue = s->u16Buffer[8 + i * 2] + (s->u16Buffer[7 + i * 2] << 8);
		}
		Feed_IWatchDog;
		if (!AFE_PreflightSettings(SeriesNum, OtherElement.u16Sys_CS_Res, OtherElement.u16Sys_CS_Res_Num))
		{
			AFE_RestoreCurValues(snapshot);
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_DATA_INVALID;
			return 1U;
		}

		if (!AFE_SaveCurValuesToFlash())
		{
			AFE_RestoreCurValues(snapshot);
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
			return 1;
		}

        if (snapshot[3]!=parameters[3].curValue) SOC_ResetVoltageCalibration();
        if (rom_changed) AFE_RequestParameterApply();
		return 1;
	}

	return 0;
}

void Sci_WrReg_0x06_Reset_AFE_Parameters(struct RS485MSG *s)
{
	UINT16 u16SciRegData = s->u16Buffer[5] + (s->u16Buffer[4] << 8);
	if (0x0001 == u16SciRegData)
	{
		if (!EEPROM_ResetData_AFE_ParametersToDefault())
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

void Sci_ACK_0x03_RW_AFE_Parameters(struct RS485MSG *s, UINT8 t_u8BuffTemp[])
{
	UINT16 u16SciTemp;
	UINT16 i = 0;
	UINT16 j;
	UINT16 *P = (UINT16 *)&AFE_Parameters_RS485_Struction;
	(void)s;

	for (j = 0; j < AFE_PARAMETES_TOTAL_LENGTH; j++)
	{
		u16SciTemp = *(P + j * 4);
		t_u8BuffTemp[i++] = (u16SciTemp >> 8) & 0x00FF;
		t_u8BuffTemp[i++] = u16SciTemp & 0x00FF;
	}
}

UINT8 EEPROM_ResetData_AFE_ParametersToDefault(void)
{
    UINT8 i, changed = 0U, rom_changed = 0U;
	UINT16 snapshot[AFE_PARAMETES_TOTAL_LENGTH];
	UINT16 *P = (UINT16 *)&AFE_Parameters_RS485_Struction.u16VcellOvp.defaultValue;

    AFE_CopyCurValues(snapshot);
    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i) {
        if (snapshot[i]==P[i*4U]) continue;
        changed=1U;
        if (i!=6U && i!=7U && i!=10U && i!=11U) rom_changed=1U;
    }
    if (!changed) return 1U;
    if (rom_changed && AFE_GetParameterApplyStatus()==1U) return 0U;
    Feed_IWatchDog;
	for (i = 0; i < AFE_PARAMETES_TOTAL_LENGTH; ++i)
	{
		*(P + i * 4 - 1) = *(P + i * 4);
	}
	Feed_IWatchDog;

    if ((rom_changed && !AFE_PreflightSettings(SeriesNum, OtherElement.u16Sys_CS_Res,
                                               OtherElement.u16Sys_CS_Res_Num)) ||
        !AFE_SaveCurValuesToFlash())
    {
        AFE_RestoreCurValues(snapshot);
        return 0;
	}

    if (snapshot[3]!=P[3U*4U]) SOC_ResetVoltageCalibration();
    if (rom_changed) AFE_RequestParameterApply();
	return 1;
}
