#include "main.h"

SH367309_REG_STORE SH367309_Reg_Store;

//-40到100的数值
const UINT16 iSheldTemp_10K_NTC[141] = {20375, 19204, 18115, 17100, 16152, 15266, 14437, 13661, 12934, 12251,
								  11611, 11008, 10442, 9909, 9407, 8935, 8489, 8068, 7672, 7297,
								  6943, 6608, 6292, 5993, 5710, 5442, 5188, 4948, 4720, 4504,
								  4300, 4105, 3921, 3746, 3580, 3422, 3272, 3130, 2994, 2866,
								  2751, 2627, 2516, 2410, 2310, 2214, 2123, 2036, 1953, 1874,
								  1801, 1726, 1658, 1592, 1530, 1470, 1413, 1358, 1306, 1256,
								  1209, 1163, 1119, 1078, 1038, 1000, 963, 928, 894, 862,
								  831, 801, 773, 746, 719, 694, 670, 647, 625, 604,
								  583, 563, 544, 526, 509, 492, 476, 460, 445, 431,
								  416, 403, 390, 378, 366, 355, 343, 333, 322, 312,
								  303, 294, 285, 276, 268, 260, 252, 244, 237, 230,
								  224, 217, 211, 205, 199, 193, 188, 182, 177, 172,
								  167, 163, 158, 154, 150, 146, 142, 138, 134, 131,
								  127, 124, 120, 117, 114, 111, 108, 106, 103, 100,
								  98};

// 前26个寄存器默认参数
UINT8 ucMTPBuffer[26] = {
	BYTE_00H_SCONF1, BYTE_01H_SCONF2, BYTE_02H_OVT_LDRT_OVH, BYTE_03H_OVL, BYTE_04H_UVT_OVRH,
	BYTE_05H_OVRL, BYTE_06H_UV, BYTE_07H_UVR, BYTE_08H_BALV, BYTE_09H_PREV,
	BYTE_0AH_L0V, BYTE_0BH_PFV, BYTE_0CH_OCD1V_OCD1T, BYTE_0DH_OCD2V_OCD2T, BYTE_0EH_SCV_SCT,
	BYTE_0FH_OCCV_OCCT, BYTE_10H_MOST_OCRT_PFT, BYTE_11H_OTC, BYTE_12H_OTCR, BYTE_13H_UTC,
	BYTE_14H_UTCR, BYTE_15H_OTD, BYTE_16H_OTDR, BYTE_17H_UTD, BYTE_18H_UTDR,
	BYTE_19H_TR};

UINT8 AFE_Reset(void)
{
    UINT8 reset = 0xC0U;

    Fault_PauseMeasurements();
    return MTPWrite(0xEAU, 1U, &reset);
}

UINT8 AFE_Sleep(void)
{
	UINT8 conf;
	/* Read the current permits; a stale shadow must never re-enable a MOS.
	   SLEEP can stop the AFE responding after the command. */
	if (!MTPRead(MTP_CONF, 1U, &conf)) return 0U;
	conf |= 0x02U;
	return MTPWrite(MTP_CONF, 1U, &conf);
}

/* The initial VADC conversion may take several polls. */
UINT8 AFE_IsReady(void)
{
    UINT8 attempt, flags;
    for (attempt = 0U; attempt < 50U; ++attempt)
    {
        if (MTPRead(MTP_BFLAG2, 1U, &flags) && (flags & 0x10U))
            return 0U;
        Delay1ms(20);
    }
    return 1U;
}

/* CONF permits are independent of BSTATUS3's physical MOS output. */
static UINT8 SH367309_WriteConfBits(UINT8 mask, UINT8 value, UINT8 allow_enable)
{
    UINT8 current;
    UINT8 desired;
    UINT8 verify;

    if (!MTPRead(MTP_CONF, 1U, &current))
        return 0U;
    desired = (UINT8)((current & (UINT8)~mask) | (value & mask));
    /* An invalid RUN sample or unapplied profile can only remove permits. */
    if (!allow_enable || !AFE_ParametersApplied())
        desired &= (UINT8)(current | (UINT8)~0x70U);
    if (desired != current)
    {
        if (!MTPWrite(MTP_CONF, 1U, &desired) ||
            !MTPRead(MTP_CONF, 1U, &verify) || (verify & mask) != (desired & mask))
        {
            return 0U;
        }
        current = verify;
    }
    SH367309_Reg_Store.REG_MTP_CONF.all = current;
    return 1U;
}

UINT8 SH367309_SetMosPermits(UINT8 charge_on, UINT8 discharge_on, UINT8 allow_enable)
{
    UINT8 value = (UINT8)(0x08U | (charge_on ? 0x10U : 0U) | (discharge_on ? 0x20U : 0U));
    return SH367309_WriteConfBits(0x38U, value, allow_enable);
}

static void Fault_ChangeToMCU(void)
{
    union MDLCHGFAULT_REG *fault = &g_stCellInfoReport.unMdlFault_Third;
    union MDLCHGFAULT_REG rising = *fault;

    fault->bits.b1CellOvp = SH367309_Reg_Store.REG_BSTATUS1.bits.OV;
    fault->bits.b1CellUvp = SH367309_Reg_Store.REG_BSTATUS1.bits.UV;
    fault->bits.b1IdischgOcp = SH367309_Reg_Store.REG_BSTATUS1.bits.OCD1 ||
                             SH367309_Reg_Store.REG_BSTATUS1.bits.OCD2;
    fault->bits.b1IchgOcp = SH367309_Reg_Store.REG_BSTATUS1.bits.OCC;
    fault->bits.b1CellChgUtp = SH367309_Reg_Store.REG_BSTATUS2.bits.UTC;
    fault->bits.b1CellChgOtp = SH367309_Reg_Store.REG_BSTATUS2.bits.OTC;
    fault->bits.b1CellDischgUtp = SH367309_Reg_Store.REG_BSTATUS2.bits.UTD;
    fault->bits.b1CellDischgOtp = SH367309_Reg_Store.REG_BSTATUS2.bits.OTD;
    SystemError_SetActive(ERROR_CBC_DSG, SH367309_Reg_Store.REG_BSTATUS1.bits.SC);

    rising.all = (UINT16)(fault->all & ~rising.all);
    if (rising.bits.b1CellOvp) FaultWarnRecord2(CellOvp_Third);
    if (rising.bits.b1CellUvp) FaultWarnRecord2(CellUvp_Third);
    if (rising.bits.b1IdischgOcp) FaultWarnRecord2(IdischgOcp_Third);
    if (rising.bits.b1IchgOcp) FaultWarnRecord2(IchgOcp_Third);
    if (rising.bits.b1CellChgUtp) FaultWarnRecord2(CellChgUTp_Third);
    if (rising.bits.b1CellChgOtp) FaultWarnRecord2(CellChgOTp_Third);
    if (rising.bits.b1CellDischgUtp) FaultWarnRecord2(CellDsgUTp_Third);
    if (rising.bits.b1CellDischgOtp) FaultWarnRecord2(CellDsgOTp_Third);
}

UINT8 App_SH367309(void)
{
    if (!MTPRead(MTP_BALANCEH, 5U, &SH367309_Reg_Store.u8_MTP_BALANCEH))
        return 0U;

    SystemRuntime_SetMosStatus(SH367309_Reg_Store.REG_BSTATUS3.bits.CHG_FET,
                               SH367309_Reg_Store.REG_BSTATUS3.bits.DSG_FET);
    Fault_ChangeToMCU();
    SystemError_SetActive(ERROR_EEPROM_COM, SH367309_Reg_Store.REG_BSTATUS3.bits.EEPR_WR);
    if (SH367309_Reg_Store.REG_BSTATUS3.bits.EEPR_WR)
        close_ctlc();
    if (SH367309_Reg_Store.REG_BSTATUS1.bits.PF)
        System_ERROR_UserCallback(ERROR_SPI);
    if (SH367309_Reg_Store.REG_BSTATUS1.bits.WDT)
        System_ERROR_UserCallback(ERROR_UPPER);
    if (SH367309_Reg_Store.REG_BSTATUS3.bits.L0V)
        System_ERROR_UserCallback(ERROR_CLIENT);
    return 1U;
}
