#include "main.h"
#include "CurrentCalibration.h"

#define MONITOR_AFE_FAIL_LIMIT ((UINT8)50)
#define MONITOR_AFE_RECOVER_TRIGGER ((UINT8)30)
#define MONITOR_AFE_RECOVER_RETRY_STEP ((UINT8)5U)
#define MONITOR_AFE_WAKE_RETRY_LIMIT ((UINT8)20)
#define AFE_CURRENT_ADC_FULL_SCALE_MV ((UINT32)200U)
#define AFE_CURRENT_ADC_DENOMINATOR ((UINT32)21470U)
#define BOOT_CURRENT_ZERO_SAMPLE_INTERVAL_MS ((UINT16)300U)
#define BOOT_CURRENT_ZERO_MAX_ABS_COUNTS ((UINT32)65U)
#define BOOT_CURRENT_ZERO_MAX_DELTA_COUNTS ((UINT32)15U)
#define BOOT_CURRENT_FET_STATUS_MASK ((UINT8)0x07U)
#define CURRENT_FIXED_SCALE ((UINT32)4U)
#define CURRENT_REPORT_MA_PER_LSB ((UINT16)100U)
/* Preserve the product-visible 0.2 A deadband regardless of calibration result. */
/* CURRENT_DEADBAND_MA is shared with the portable SOC core. */

typedef struct _AFE_CURRENT_RUNTIME
{
    /* Boot zero is stored in raw-count x4 units to retain half-count averaging. */
    INT32 zeroOffsetRawX4;
    INT32 correctedRawX4;
    /* Calibrated signed current before product deadband. Unit: mA. */
    INT32 measured_mA;
    /* Effective signed current after product deadband. Unit: mA. */
    INT32 current_mA;
    INT16 bootRaw1;
    INT16 bootRaw2;
    INT16 runtimeRaw;
    UINT16 deadband_mA;
    UINT8 zeroStatus;
    UINT8 lastMtpConf;
    UINT8 lastBstatus3;
} AFE_CURRENT_RUNTIME;

typedef struct {
    UINT8 fault_count;
    UINT8 recover_count;
    UINT8 reported;
} AFE_MONITOR_RUNTIME;

typedef struct _DATA_RUNTIME
{
    AFE_CURRENT_RUNTIME cur;
    AFE_MONITOR_RUNTIME mon;
} DATA_RUNTIME;

static DATA_RUNTIME s_data = {0};

#if PROJECT_CFG_AFE_CURRENT_DEBUG_INJECT_ENABLE
volatile AFE_CURRENT_DEBUG_INJECT g_afeCurrentDebugInject = {0, 0U};

void AfeCurrent_DebugInjectRaw(INT16 raw, UINT8 targetMask)
{
    g_afeCurrentDebugInject.raw = raw;
    g_afeCurrentDebugInject.targetMask = (UINT8)(targetMask & AFE_CURRENT_DEBUG_INJECT_ALL);
}

void AfeCurrent_DebugInjectClear(void)
{
    g_afeCurrentDebugInject.targetMask = 0U;
    g_afeCurrentDebugInject.raw = 0;
}

static UINT8 AfeCurrent_DebugGetInjectedRaw(UINT8 target, UINT16 *raw_code)
{
    if ((raw_code != 0) &&
        ((g_afeCurrentDebugInject.targetMask & target) != 0U))
    {
        *raw_code = (UINT16)g_afeCurrentDebugInject.raw;
        return 1U;
    }

    return 0U;
}
#endif

UINT16 g_u16CalibCoefK[KB_NUM];
INT16 g_i16CalibCoefB[KB_NUM];

UINT32 g_u32CS_Res_AFE;

struct OTHER_ELEMENT OtherElement;

void DataLoad_CellVolt(void)
{
    UINT8 i;
    for (i = 0U; i < SeriesNum; ++i)
        g_stCellInfoReport.u16VCell[i] = SH367309_Read_AFE1.u16VCell[i];
    for (; i < 32U; ++i)
        g_stCellInfoReport.u16VCell[i] = 61001U;
}

void DataLoad_CellVoltMaxMinFind(void)
{
    UINT8 i;
    UINT16 t_u16VcellTemp;
    UINT16 t_u16VcellMaxTemp;
    UINT16 t_u16VcellMinTemp;
    UINT8 t_u8VcellMaxPosition;
    UINT8 t_u8VcellMinPosition;
    UINT32 u32VCellTotle;

    t_u16VcellMaxTemp = 0;
    t_u16VcellMinTemp = 0x7FFF;
    t_u8VcellMaxPosition = 0;
    t_u8VcellMinPosition = 0;
    u32VCellTotle = 0;

    for (i = 0; i < SeriesNum; i++)
    {
        t_u16VcellTemp = g_stCellInfoReport.u16VCell[i];
        u32VCellTotle += g_stCellInfoReport.u16VCell[i];
        if (t_u16VcellMaxTemp < t_u16VcellTemp)
        {
            t_u16VcellMaxTemp = t_u16VcellTemp;
            t_u8VcellMaxPosition = i;
        }
        if (t_u16VcellMinTemp > t_u16VcellTemp)
        {
            t_u16VcellMinTemp = t_u16VcellTemp;
            t_u8VcellMinPosition = i;
        }
    }

    // 单片机读总压
    // u32VCellTotle = ((ADC_GetResult(ADC_VBC)*g_u16CalibCoefK[VOLT_VBUS])>>10) + (UINT32)g_i16CalibCoefB[VOLT_VBUS]*1000;
    // AFE读总压
    // u32VCellTotle = ((g_stBq769x0_Read_AFE1.u32VBat*g_u16CalibCoefK[VOLT_VBUS])>>10) + (UINT32)g_i16CalibCoefB[VOLT_VBUS]*1000;
    // 所有单节电池电压加起来
    u32VCellTotle = ((u32VCellTotle * g_u16CalibCoefK[VOLT_VBUS]) >> 10) + (UINT32)g_i16CalibCoefB[VOLT_VBUS] * 1000;

    g_stCellInfoReport.u16VCellTotle = (UINT16)((u32VCellTotle * 1638 >> 14) & 0xFFFF); // 除以10
    g_stCellInfoReport.u16VCellMax = t_u16VcellMaxTemp;                                 // max cell voltage
    g_stCellInfoReport.u16VCellMin = t_u16VcellMinTemp;                                 // min cell voltage
    g_stCellInfoReport.u16VCellDelta = t_u16VcellMaxTemp - t_u16VcellMinTemp;           // delta cell voltage
    g_stCellInfoReport.u16VCellMaxPosition = t_u8VcellMaxPosition + 1;                  // max cell voltage
    g_stCellInfoReport.u16VCellMinPosition = t_u8VcellMinPosition + 1;                  // min cell voltage
}

/*这个是数据溢出的问题，其次是>>这个的优先级和别的符号优先级的问题
  运算符优先级太混乱导致数据溢出的问题
   (UINT16)(t_i32temp/100) 和
    (UINT16)(t_i32temp)/100不一样
*/
void DataLoad_Temperature(void)
{
    UINT8 i;
    INT32 t_i32temp;
    UINT8 Select;

    Select = 2;
    // 没纳入统计的，默认值就是0了
    for (i = 0; i < Select; i++)
    {
        t_i32temp = (INT32)SH367309_Read_AFE1.u16TempBat[i] / 10 - 40;
        t_i32temp = ((t_i32temp * g_u16CalibCoefK[MDL_TEMP1 + i]) + g_i16CalibCoefB[MDL_TEMP1 + i]) >> 10;
        g_stCellInfoReport.u16Temperature[i] = (UINT16)(t_i32temp * 10 + 400);
        Monitor_TempBreak(&g_stCellInfoReport.u16Temperature[i]);
    }

    g_stCellInfoReport.u16Temperature[2] = 0;

#if 0
	//环境温度1
	t_i32temp = ADC_GetResult(ADC_TEMP_EV1) / 10 - 40;		//放大1000倍和B值对应的意思
	//t_i32temp =  - 40;
	t_i32temp = ((t_i32temp * g_u16CalibCoefK[MDL_TEMP_ENV1]) + g_i16CalibCoefB[MDL_TEMP_ENV1])>>10;
	g_stCellInfoReport.u16Temperature[ENV_TEMP1] = (UINT16)(t_i32temp*10 + 400);
	Monitor_TempBreak(&g_stCellInfoReport.u16Temperature[ENV_TEMP1]);
#endif

    // 环境温度2
    // 如果没有，这个默认就是0(ADC.c不会调用)
    t_i32temp = ADC_GetResult(ADC_TEMP_EV2) / 10 - 40;
    t_i32temp = -40;
    t_i32temp = ((t_i32temp * g_u16CalibCoefK[MDL_TEMP_ENV2]) + g_i16CalibCoefB[MDL_TEMP_ENV2]) >> 10;
    g_stCellInfoReport.u16Temperature[ENV_TEMP2] = (UINT16)(t_i32temp * 10 + 400);

    // 环境温度3
    t_i32temp = ADC_GetResult(ADC_TEMP_EV3) / 10 - 40;
    t_i32temp = -40;
    t_i32temp = ((t_i32temp * g_u16CalibCoefK[MDL_TEMP_ENV3]) + g_i16CalibCoefB[MDL_TEMP_ENV3]) >> 10;
    g_stCellInfoReport.u16Temperature[ENV_TEMP3] = (UINT16)(t_i32temp * 10 + 400);

#if 1
    // MOS温度为散热片温度
    // 取两者最大值
    // t_i32temp = (ADC_GetResult(ADC_TEMP_MOS1) > ADC_GetResult(ADC_TEMP_MOS2) ? ADC_GetResult(ADC_TEMP_MOS1):ADC_GetResult(ADC_TEMP_MOS2));
    t_i32temp = ADC_GetResult(ADC_TEMP_MOS1);
    t_i32temp = t_i32temp / 10 - 40;
    t_i32temp = ((t_i32temp * g_u16CalibCoefK[MDL_TEMP_MOS1]) + g_i16CalibCoefB[MDL_TEMP_MOS1]) >> 10;
    g_stCellInfoReport.u16Temperature[MOS_TEMP1] = (UINT16)(t_i32temp * 10 + 400);
    // g_stCellInfoReport.u16Temperature[MOS_TEMP1] = (96 + 40) * 10;
    Monitor_TempBreak(&g_stCellInfoReport.u16Temperature[MOS_TEMP1]);
#endif
}

void DataLoad_TemperatureMaxMinFind(void)
{
    UINT8 i;
    UINT16 t_u16VcellTemp;
    UINT16 t_u16VcellMaxTemp;
    UINT16 t_u16VcellMinTemp;
    t_u16VcellMaxTemp = 0;
    t_u16VcellMinTemp = 0x7FFF;

    // 如果是两个环境温度，则改为8便可
    for (i = 0; i < 7; i++)
    { // 默认只有一个环境温度，纳入计算
        if (g_stCellInfoReport.u16Temperature[i] == 0)
        {             // 这段代码什么意思，断了就不判断吗？
            continue; // 有的，则必定会被赋值，要么-29摄氏度。
        } // 空的，则就是默认刚上电的值0
        t_u16VcellTemp = g_stCellInfoReport.u16Temperature[i];
        if (t_u16VcellMaxTemp < t_u16VcellTemp)
        {
            t_u16VcellMaxTemp = t_u16VcellTemp;
        }
        if (t_u16VcellMinTemp > t_u16VcellTemp)
        {
            t_u16VcellMinTemp = t_u16VcellTemp;
        }
    }

    g_stCellInfoReport.u16TempMax = t_u16VcellMaxTemp; // max temp
    g_stCellInfoReport.u16TempMin = t_u16VcellMinTemp; // min temp
}

static INT32 DataLoad_CurrentRawToSigned(UINT16 raw_code)
{
    return (INT32)(INT16)raw_code;
}

static UINT32 DataLoad_CurrentAbsI32(INT32 value)
{
    if (value < 0)
    {
        return (UINT32)(-(value + 1)) + 1U;
    }

    return (UINT32)value;
}

static UINT32 DataLoad_CurrentRawX4ToMilliAmpX4(UINT32 raw_abs_x4)
{
    uint64_t current_mA_x4;

    if ((raw_abs_x4 == 0U) || (g_u32CS_Res_AFE == 0U))
    {
        return 0U;
    }

    current_mA_x4 = (uint64_t)raw_abs_x4 *
                    (uint64_t)AFE_CURRENT_ADC_FULL_SCALE_MV *
                    (uint64_t)g_u32CS_Res_AFE;
    current_mA_x4 = (current_mA_x4 + ((uint64_t)AFE_CURRENT_ADC_DENOMINATOR / 2U)) /
                    (uint64_t)AFE_CURRENT_ADC_DENOMINATOR;

    if (current_mA_x4 > 0xFFFFFFFFULL)
    {
        return 0xFFFFFFFFU;
    }

    return (UINT32)current_mA_x4;
}

static UINT32 DataLoad_CurrentMilliAmpX4ToMilliAmp(UINT32 current_mA_x4)
{
    return (current_mA_x4 + (CURRENT_FIXED_SCALE / 2U)) / CURRENT_FIXED_SCALE;
}

static UINT8 DataLoad_CurrentReadCadcRaw(UINT16 *raw_code)
{
    UINT16 raw_be;

    if (raw_code == 0)
    {
        return 0U;
    }

#if PROJECT_CFG_AFE_CURRENT_DEBUG_INJECT_ENABLE
    if (AfeCurrent_DebugGetInjectedRaw(AFE_CURRENT_DEBUG_INJECT_BOOT_ZERO, raw_code))
    {
        return 1U;
    }
#endif

    raw_be = 0U;
    if (MTPRead(MTP_ADC2, 2, (UINT8 *)&raw_be))
    {
        *raw_code = U16_SwapEndian(raw_be);
        SH367309_Read_AFE1.u16Current = *raw_code;
        return 1U;
    }

    return 0U;
}

static void AfeCurrent_BootZeroFail(UINT8 status)
{
    s_data.cur.zeroOffsetRawX4 = 0;
    s_data.cur.zeroStatus = status;
    s_data.cur.deadband_mA = CURRENT_DEADBAND_MA;
}

static void AfeCurrent_WaitFreshSample(void)
{
    /*
     * SH367309 CADC is 4 Hz. 300 ms guarantees that two reads cannot merely
     * be repeated accesses to the same conversion result.
     */
    __delay_ms(BOOT_CURRENT_ZERO_SAMPLE_INTERVAL_MS);
}

static UINT8 AfeCurrent_PrepareBootZero(void)
{
    SH367309_Reg_Store.REG_MTP_CONF.bits.CADCON = 1U;
    SH367309_Reg_Store.REG_MTP_CONF.bits.CHGMOS = 0U;
    SH367309_Reg_Store.REG_MTP_CONF.bits.DSGMOS = 0U;
    SH367309_Reg_Store.REG_MTP_CONF.bits.PCHMOS = 0U;

    if (!MTPWrite(MTP_CONF, 1U, &SH367309_Reg_Store.REG_MTP_CONF.all))
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_CONFIG_WRITE_ERROR);
        return 0U;
    }

    return 1U;
}

static UINT8 AfeCurrent_CheckBootZeroSafe(void)
{
    MTP_REG_CONF confirmed_conf;
    UINT8 bstatus3;

    confirmed_conf.all = 0U;
    bstatus3 = 0U;

    if (!MTPRead(MTP_CONF, 1U, &confirmed_conf.all))
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_CONFIG_READBACK_ERROR);
        return 0U;
    }

    s_data.cur.lastMtpConf = confirmed_conf.all;

    if ((!confirmed_conf.bits.CADCON) ||
        confirmed_conf.bits.CHGMOS ||
        confirmed_conf.bits.DSGMOS ||
        confirmed_conf.bits.PCHMOS)
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_FET_ACTIVE);
        return 0U;
    }

    if (!MTPRead(MTP_BSTATUS3, 1U, &bstatus3))
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_SAMPLE_READ_ERROR);
        return 0U;
    }

    s_data.cur.lastBstatus3 = bstatus3;
    if ((bstatus3 & BOOT_CURRENT_FET_STATUS_MASK) != 0U)
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_FET_ACTIVE);
        return 0U;
    }

    return 1U;
}

void AfeCurrent_StartupZeroCal(void)
{
    UINT16 raw_code;
    INT32 raw1;
    INT32 raw2;
    INT32 delta;

    if (s_data.cur.zeroStatus != (UINT8)AFE_CURRENT_ZERO_NOT_RUN)
    {
        return;
    }

    s_data.cur.zeroOffsetRawX4 = 0;
    s_data.cur.correctedRawX4 = 0;
    s_data.cur.measured_mA = 0;
    s_data.cur.current_mA = 0;
    s_data.cur.bootRaw1 = 0;
    s_data.cur.bootRaw2 = 0;
    s_data.cur.runtimeRaw = 0;
    s_data.cur.deadband_mA = CURRENT_DEADBAND_MA;
    s_data.cur.lastMtpConf = 0U;
    s_data.cur.lastBstatus3 = 0U;

    if (!AfeCurrent_PrepareBootZero())
    {
        return;
    }

    AfeCurrent_WaitFreshSample();
    if ((!AfeCurrent_CheckBootZeroSafe()) ||
        (!DataLoad_CurrentReadCadcRaw(&raw_code)) ||
        (!AfeCurrent_CheckBootZeroSafe()))
    {
        return;
    }
    raw1 = DataLoad_CurrentRawToSigned(raw_code);
    s_data.cur.bootRaw1 = (INT16)raw1;

    AfeCurrent_WaitFreshSample();
    if ((!AfeCurrent_CheckBootZeroSafe()) ||
        (!DataLoad_CurrentReadCadcRaw(&raw_code)) ||
        (!AfeCurrent_CheckBootZeroSafe()))
    {
        return;
    }
    raw2 = DataLoad_CurrentRawToSigned(raw_code);
    s_data.cur.bootRaw2 = (INT16)raw2;

    if ((DataLoad_CurrentAbsI32(raw1) > BOOT_CURRENT_ZERO_MAX_ABS_COUNTS) ||
        (DataLoad_CurrentAbsI32(raw2) > BOOT_CURRENT_ZERO_MAX_ABS_COUNTS))
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_OUT_OF_RANGE);
        return;
    }

    delta = raw2 - raw1;
    if (DataLoad_CurrentAbsI32(delta) > BOOT_CURRENT_ZERO_MAX_DELTA_COUNTS)
    {
        AfeCurrent_BootZeroFail((UINT8)AFE_CURRENT_ZERO_UNSTABLE);
        return;
    }

    /* ((raw1 + raw2) / 2) * 4 == (raw1 + raw2) * 2. */
    s_data.cur.zeroOffsetRawX4 = (raw1 + raw2) * 2;
    s_data.cur.zeroStatus = (UINT8)AFE_CURRENT_ZERO_VALID;
    s_data.cur.deadband_mA = CURRENT_DEADBAND_MA;
}

INT32 AfeCurrent_GetMeasuredCurrent_mA(void)
{
    return s_data.cur.measured_mA;
}

INT32 AfeCurrent_GetCurrent_mA(void)
{
    return s_data.cur.current_mA;
}

void AfeCurrent_GetDiagnostics(AFE_CURRENT_DIAG *diag)
{
    if (diag == 0)
    {
        return;
    }

    diag->version = AFE_CURRENT_DIAG_VERSION;
    diag->zeroStatus = s_data.cur.zeroStatus;
    diag->zeroValid = (s_data.cur.zeroStatus == (UINT8)AFE_CURRENT_ZERO_VALID) ? 1U : 0U;
    diag->bootRaw1 = s_data.cur.bootRaw1;
    diag->bootRaw2 = s_data.cur.bootRaw2;
    diag->zeroRawX4 = s_data.cur.zeroOffsetRawX4;
    diag->runtimeRaw = s_data.cur.runtimeRaw;
    diag->correctedRawX4 = s_data.cur.correctedRawX4;
    diag->current_mA = s_data.cur.current_mA;
    diag->deadband_mA = s_data.cur.deadband_mA;
    diag->mtpConf = s_data.cur.lastMtpConf;
    diag->bstatus3 = s_data.cur.lastBstatus3;
#if PROJECT_CFG_AFE_CURRENT_DEBUG_INJECT_ENABLE
    diag->debugInjectFlags = (UINT16)g_afeCurrentDebugInject.targetMask;
#else
    diag->debugInjectFlags = 0U;
#endif
}

/*
 * Boot-zero is applied before K/B. K is Q10 and B is signed Q10(A), matching
 * the historical BMS-upper protocol. Internal output remains signed mA.
 * Charge/discharge use separate coefficients and there is no 2 A split.
 */
static INT32 DataLoad_CurrentApplyCalibrationX4(INT32 nominal_mA_x4)
{
    UINT16 calib_index;

    if (nominal_mA_x4 == 0)
    {
        return 0;
    }

    calib_index = (nominal_mA_x4 > 0) ? (UINT16)MDL_ICHG : (UINT16)MDL_IDSG;
    return (INT32)CurrentCalibration_ApplySignedMilliAmpX4(
        (int32_t)nominal_mA_x4,
        (uint16_t)g_u16CalibCoefK[calib_index],
        (int16_t)g_i16CalibCoefB[calib_index]);
}

static UINT16 DataLoad_CurrentMilliAmpX4ToA10(UINT32 current_mA_x4)
{
    UINT32 divisor;
    UINT32 report_value;

    divisor = CURRENT_FIXED_SCALE * (UINT32)CURRENT_REPORT_MA_PER_LSB;
    report_value = (current_mA_x4 + (divisor / 2U)) / divisor;
    if (report_value > 0xFFFFU)
    {
        return 0xFFFFU;
    }

    return (UINT16)report_value;
}

void DataLoad_Current(void)
{
    UINT16 raw_code;
    INT32 raw_signed;
    INT32 corrected_raw_x4;
    INT32 nominal_mA_x4;
    INT32 calibrated_mA_x4;
    UINT32 calibrated_abs_mA_x4;
    UINT32 calibrated_abs_mA;
    UINT16 deadband_mA;

    raw_code = SH367309_Read_AFE1.u16Current;
#if PROJECT_CFG_AFE_CURRENT_DEBUG_INJECT_ENABLE
    (void)AfeCurrent_DebugGetInjectedRaw(AFE_CURRENT_DEBUG_INJECT_RUNTIME, &raw_code);
#endif
    raw_signed = DataLoad_CurrentRawToSigned(raw_code);
    corrected_raw_x4 = raw_signed * (INT32)CURRENT_FIXED_SCALE;
    if (s_data.cur.zeroStatus == (UINT8)AFE_CURRENT_ZERO_VALID)
    {
        corrected_raw_x4 -= s_data.cur.zeroOffsetRawX4;
    }

    calibrated_abs_mA_x4 = DataLoad_CurrentRawX4ToMilliAmpX4(DataLoad_CurrentAbsI32(corrected_raw_x4));
    if ((calibrated_abs_mA_x4 == 0U) || (corrected_raw_x4 == 0))
    {
        nominal_mA_x4 = 0;
    }
    else if (corrected_raw_x4 > 0)
    {
        nominal_mA_x4 = (INT32)calibrated_abs_mA_x4;
    }
    else
    {
        nominal_mA_x4 = -(INT32)calibrated_abs_mA_x4;
    }

    calibrated_mA_x4 = DataLoad_CurrentApplyCalibrationX4(nominal_mA_x4);
    calibrated_abs_mA_x4 = DataLoad_CurrentAbsI32(calibrated_mA_x4);
    calibrated_abs_mA = DataLoad_CurrentMilliAmpX4ToMilliAmp(calibrated_abs_mA_x4);

    if (calibrated_mA_x4 > 0)
    {
        s_data.cur.measured_mA = (INT32)calibrated_abs_mA;
    }
    else if (calibrated_mA_x4 < 0)
    {
        s_data.cur.measured_mA = -(INT32)calibrated_abs_mA;
    }
    else
    {
        s_data.cur.measured_mA = 0;
    }

    deadband_mA = CURRENT_DEADBAND_MA;
    if (calibrated_abs_mA_x4 < ((UINT32)deadband_mA * CURRENT_FIXED_SCALE))
    {
        s_data.cur.current_mA = 0;
    }
    else
    {
        s_data.cur.current_mA = s_data.cur.measured_mA;
    }

    s_data.cur.runtimeRaw = (INT16)raw_signed;
    s_data.cur.correctedRawX4 = corrected_raw_x4;
    s_data.cur.deadband_mA = deadband_mA;

    /*
     * Keep the legacy public data model unchanged: charge/discharge are still
     * separate UINT16 values in A*10 (100 mA/LSB). Only the internal path is
     * upgraded to signed mA.
     */
    g_stCellInfoReport.u16Ichg = 0U;
    g_stCellInfoReport.u16IDischg = 0U;

    if (s_data.cur.current_mA > 0)
    {
        g_stCellInfoReport.u16Ichg = DataLoad_CurrentMilliAmpX4ToA10(calibrated_abs_mA_x4);
    }
    else if (s_data.cur.current_mA < 0)
    {
        g_stCellInfoReport.u16IDischg = DataLoad_CurrentMilliAmpX4ToA10(calibrated_abs_mA_x4);
    }

#ifdef __VIRTURE_CURRENT__
    if (sys_time.isdebugenable == 1)
    {
        INT32 virtual_mA;

        g_stCellInfoReport.u16Ichg = sys_time.CHG;
        g_stCellInfoReport.u16IDischg = sys_time.DSG;

        virtual_mA = ((INT32)sys_time.CHG - (INT32)sys_time.DSG) * 100;
        s_data.cur.measured_mA = virtual_mA;
        s_data.cur.current_mA = virtual_mA;
    }
#endif
}

static void MonitorAFE(UINT8 result)
{
    AFE_MONITOR_RUNTIME *m = &s_data.mon;
    SystemRuntime_SetAfeStatus(0U, result == 0U);
    if (result == 0U) {
        m->fault_count = 0U;
        m->recover_count = 0U;
        m->reported = 0U;
        System_ERROR_UserCallback(ERROR_REMOVE_AFE1);
        return;
    }
    if (m->fault_count < 255U) ++m->fault_count;
    if (m->fault_count >= MONITOR_AFE_FAIL_LIMIT && !m->reported) {
        m->reported = 1U;
        System_ERROR_UserCallback(ERROR_AFE1);
        /* A transient I2C failure is not a MOS trip. Persistent failure
         * requests a safe state without trusting stale samples. */
        (void)SH367309_SetMosState(0U, 0U);
    }
    if (m->fault_count >= MONITOR_AFE_RECOVER_TRIGGER &&
        (m->fault_count - MONITOR_AFE_RECOVER_TRIGGER) / MONITOR_AFE_RECOVER_RETRY_STEP == m->recover_count &&
        m->recover_count < MONITOR_AFE_WAKE_RETRY_LIMIT) {
        ++m->recover_count;
        InitAFE1();
    }
}

void open_ctlc(void)
{
    MCUO_AFE_CTLC = 1;
}
void close_ctlc(void)
{
    MCUO_AFE_CTLC = 0;
}

static void Protection_Update(void)
{
    static UINT16 chg_recover, dsg_recover;
    UINT8 chg = 1U, dsg = 1U;
    if (g_stCellInfoReport.u16Ichg >= AFE_Parameters_RS485_Struction.u16IchgOcp_First.curValue) {
        if (!g_stCellInfoReport.unMdlFault_Second.bits.b1IchgOcp)
            FaultWarnRecord2(IchgOcp_Second);
        g_stCellInfoReport.unMdlFault_Second.bits.b1IchgOcp = 1U;
        chg_recover = 0U;
    }
    if (g_stCellInfoReport.unMdlFault_Second.bits.b1IchgOcp &&
        g_stCellInfoReport.u16IDischg < 10U) {
        chg = 0U;
        if (++chg_recover >= 150U) {
            chg_recover = 0U;
            g_stCellInfoReport.unMdlFault_Second.bits.b1IchgOcp = 0U;
        }
    }
    if (g_stCellInfoReport.u16IDischg >= AFE_Parameters_RS485_Struction.u16IdsgOcp_First.curValue) {
        if (!g_stCellInfoReport.unMdlFault_Second.bits.b1IdischgOcp)
            FaultWarnRecord2(IdischgOcp_Second);
        g_stCellInfoReport.unMdlFault_Second.bits.b1IdischgOcp = 1U;
        dsg_recover = 0U;
    }
    if (g_stCellInfoReport.unMdlFault_Second.bits.b1IdischgOcp &&
        g_stCellInfoReport.u16Ichg < 10U) {
        dsg = 0U;
        if (++dsg_recover >= 150U) {
            dsg_recover = 0U;
            g_stCellInfoReport.unMdlFault_Second.bits.b1IdischgOcp = 0U;
        }
    }
    if ((g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1IchgOcp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgOtp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgUtp) &&
         g_stCellInfoReport.u16IDischg < 10U) chg = 0U;
    if ((g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgOtp ||
         g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgUtp) &&
         g_stCellInfoReport.u16Ichg < 10U) dsg = 0U;
    if (SH367309_Reg_Store.REG_BSTATUS1.bits.SC) dsg = 0U;
    if (AFE_PARAM_WRITE_Flag) { chg = 0U; dsg = 0U; }
    (void)SH367309_SetMosState(chg, dsg);
}

void App_AFEGet(void)
{
    static UINT8 config_delay;
    UINT8 error;
    if (!SysTime_Take200msTaskPeriod()) return;
    MCUO_DEBUG_LED1 = !MCUO_DEBUG_LED1;
    if (config_delay) --config_delay;
    if (AFE_PARAM_WRITE_Flag && !config_delay) {
        if (!SH367309_UpdataAfeConfig()) config_delay = 5U;
    }
    error = AFE_ReadSample();
    if (!error) {
        DataLoad_CellVolt();
        DataLoad_CellVoltMaxMinFind();
        DataLoad_Temperature();
        DataLoad_TemperatureMaxMinFind();
        DataLoad_Current();
        error = !App_SH367309_Monitor();
    }
    if (!error) Protection_Update();
    App_SOC(error == 0U);
    MonitorAFE(error);
}
