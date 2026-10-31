#include "main.h"
#include "DebugWatch.h"

const unsigned char SeriesSelect_AFE1[16][16] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 1´®
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 2´®
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 3
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 4
    {0, 1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 5
    {0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 6
    {0, 1, 2, 3, 4, 5, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0},      // 7
    {0, 1, 2, 3, 4, 5, 6, 7, 0, 0, 0, 0, 0, 0, 0, 0},      // 8
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0, 0, 0, 0},      // 9
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 0, 0, 0, 0, 0},      // 10
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 0, 0, 0, 0},     // 11
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 0, 0, 0},    // 12
    {0, 1, 2, 3, 4, 5, 6, 7, 9, 9, 10, 11, 12, 0, 0, 0},   // 13
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0, 0},  // 14
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0}, // 15
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15} // 16
};

#define MONITOR_AFE_FAIL_LIMIT ((UINT8)50)
#define MONITOR_AFE_RECOVER_TRIGGER ((UINT8)30)
#define MONITOR_AFE_RECOVER_RETRY_STEP ((UINT8)5U)
#define MONITOR_AFE_WAKE_RETRY_LIMIT ((UINT8)20)
#define MONITOR_AFE_TASK_PERIOD_MS ((UINT16)200)
#define MONITOR_AFE_SLEEP_DELAY_SEC ((UINT16)(5U * 60U))
#define MONITOR_AFE_SLEEP_DELAY_TICKS ((UINT16)((MONITOR_AFE_SLEEP_DELAY_SEC * 1000U) / MONITOR_AFE_TASK_PERIOD_MS))
#define SH309_CADC_NUMERATOR_REDUCED 20000u
#define SH309_CADC_DENOMINATOR_REDUCED 2147u
#define BOOT_CURRENT_ZERO_SAMPLE_INTERVAL_MS 300u
#define BOOT_CURRENT_CADC_DATA_LENGTH 2u
#define BOOT_CURRENT_ZERO_MAX_ABS_COUNTS 65
#define BOOT_CURRENT_ZERO_MAX_DELTA_COUNTS 15
#define BOOT_CURRENT_FET_STATUS_MASK 0x07u
#define CURRENT_FIXED_SCALE 4u
#define CURRENT_REPORT_MA_PER_LSB 100u
#define CURRENT_DEADBAND_CALIBRATED_MA 0u
#define CURRENT_DEADBAND_FALLBACK_MA 500u
#define CURRENT_CALIBRATION_Q10_SCALE 1024u
#define CURRENT_MA_PER_A 1000u
#define CURRENT_MAX_MA_X4 0x7FFFFFFFu
#define AFE_CURRENT_KB_CALIB_ENABLE 0U

typedef struct _AFE_MONITOR_CH
{
    UINT8 faultCnt;
    UINT8 wakeCnt;
    UINT8 errorReported;
} AFE_MONITOR_CH;

typedef struct _AFE_MONITOR_RUNTIME
{
    AFE_MONITOR_CH ch[2];
    UINT16 sleepDelay[3];
} AFE_MONITOR_RUNTIME;

typedef struct _DATA_RUNTIME
{
    AFE_MONITOR_RUNTIME mon;
    UINT32 afeSeq;
} DATA_RUNTIME;

static DATA_RUNTIME s_data =
    {
        {{{0U, 0U, 0U},
          {0U, 0U, 0U}},
         {0U, 0U, 0U}},
        0U};

/* Boot offset is RAM-only; it stays fixed until the next MCU boot. */
static INT32 g_i32BootCurrentZeroRawX4 = 0;
static UINT8 g_u8BootCurrentZeroStatus = BOOT_CURRENT_ZERO_NOT_RUN;
static INT32 g_i32Current_mA = 0;

UINT16 g_u16CalibCoefK[KB_NUM];
INT16 g_i16CalibCoefB[KB_NUM];

UINT32 g_u32CS_Res_AFE;

struct OTHER_ELEMENT OtherElement;

#if DEBUG_WATCH_ENABLED
void DataDeal_DebugWatchBind(DEBUG_WATCH_ROOT *watch)
{
    watch->runtime.data = &s_data;
    watch->public_data.other = &OtherElement;
    watch->calib.coef_k = g_u16CalibCoefK;
    watch->calib.coef_b = g_i16CalibCoefB;
    watch->calib.cs_res_afe = &g_u32CS_Res_AFE;
}
#endif

void charger_detect_and_keyLogi_200ms(void)
{
    static uint8_t state = 0;

    switch (state)
    {
    case 0:
        if (!GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN))
        {
            state = 1;
            open_chg_close_dsg();
        }
        break;
    case 1:
        if (GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN))
        {
            state = 0;
            if (GPIO_ReadInputDataBit(GPIO_MAIN_SW, PIN_MAIN_SW) == Bit_RESET)
            {
                open_dsg_close_chg();
                LowPower_Request(NO_SLEEP);
            }
            else
            {
                LowPower_Request(DEEP_MODE);
            }
        }
        else
        {
        }
        break;
    default:
        state = 0;
        break;
    }
}

void Init_Registers(UINT8 num)
{
    UINT8 j;
    switch (num)
    {
    case 0:
        for (j = 0; j < 21; j++)
        {
            *(&(Registers_AFE1.Temp1) + j) = 0;
        }
        break;

    case 1:
        break;

    default:
        break;
    }
    // CHG_OFF;
    // DSG_OFF;
}

// 这里排列好就行，不需要电池位号映射表。>61000为不用
// 经过验算，AFE1校准一次，然后本身再校准一次叠加是可以的。不需要确定某一个KB值的做法。
// 假设先确定用AFE1还是本身的KB的话，会出现问题。如下：
// 假设需要整体校准，行，AFE1先行，然后发现某几串出问题，继续使用本身KB值，然后本身KB值需要同步前面AFE1的KB值一起算才行
// 如果又变成单独使用本身KB值校准，出现错误。
#if 0
void DataLoad_CellVolt(void)
{
    UINT8 i;
    UINT8 series_num = SeriesNum;
    INT32 t_i32temp;

    for (i = 0; i < series_num; ++i)
    {
        UINT8 afe_index = i;

        if (series_num < 5U)
        {
            afe_index = 0U;
        }
        else if ((series_num == 13U) && (i == 8U))
        {
            afe_index = 9U;
        }

        t_i32temp = (UINT32)SH367309_Read_AFE1.u16VCell[afe_index];
        g_stCellInfoReport.u16VCell[i] = (UINT16)t_i32temp;
    }

    if (series_num < 32)
    {
        for (i = series_num; i < 25; ++i)
        {
            g_stCellInfoReport.u16VCell[i] = 61001;
        }
    }
}
#endif

void DataLoad_CellVolt(void)
{
    UINT8 i;
    INT32 t_i32temp;

    for (i = 0; i < SeriesNum; ++i)
    {
        t_i32temp = (UINT32)SH367309_Read_AFE1.u16VCell[SeriesSelect_AFE1[SeriesNum - 1][i]];
        g_stCellInfoReport.u16VCell[i] = (UINT16)t_i32temp;
    }

#ifndef VCELL_DISP_TEST
    if (SeriesNum < 32)
    {
        for (i = SeriesNum; i < 32; ++i)
        {
            g_stCellInfoReport.u16VCell[i] = 61001;
        }
    }
#endif // !1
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

static INT32 BmsCurrent_RawToSigned(UINT16 raw)
{
    return (INT32)(INT16)raw;
}

static UINT32 BmsCurrent_AbsI32(INT32 value)
{
    return (value < 0) ? (UINT32)(-value) : (UINT32)value;
}

static uint64_t SH309_CurrentRawX4To_mAX4(UINT32 raw_abs_x4)
{
    UINT32 res_mohm = (UINT32)OtherElement.u16Sys_CS_Res;
    UINT32 res_num = (UINT32)OtherElement.u16Sys_CS_Res_Num;
    uint64_t numerator;
    UINT32 denominator;

    if (res_mohm == 0u)
        res_mohm = (UINT32)CS_Res;
    if (res_num == 0u)
        res_num = (UINT32)CS_Res_Num;

    if ((raw_abs_x4 == 0u) || (res_mohm == 0u) || (res_num == 0u))
        return 0u;

    /* Configurable shunt ratios can overflow a 32-bit intermediate. */
    numerator = (uint64_t)raw_abs_x4 * SH309_CADC_NUMERATOR_REDUCED * res_num;
    denominator = SH309_CADC_DENOMINATOR_REDUCED * res_mohm;
    return (numerator + (denominator / 2u)) / denominator;
}

static UINT32 BmsCurrent_ApplyCalibration_mAX4(uint64_t current_mA_x4, UINT8 channel)
{
#if AFE_CURRENT_KB_CALIB_ENABLE
    UINT16 gain_q10 = g_u16CalibCoefK[channel];
    INT16 offset_a_q10 = g_i16CalibCoefB[channel];
    int64_t calibrated_mA_x4_q10;
    int64_t calibrated_mA_x4;
    int64_t offset_mA_x4_q10;
    int64_t offset_limit_q10;

    /* Apply K/B at every nonzero magnitude; zero has no active direction. */
    if (current_mA_x4 == 0u)
        return 0u;

    /* EEPROM loading flags invalid values but leaves them in the arrays. */
    if ((gain_q10 < SYSKMIN) || (gain_q10 > SYSKMAX))
        gain_q10 = SYSKDEFAULT;
    if ((offset_a_q10 < SYSBMIN) || (offset_a_q10 > SYSBMAX))
        offset_a_q10 = SYSBDEFAULT;

    /* Legacy K/B units are unchanged. Limit the intercept to the measured
     * magnitude: one CADC count must not turn into an ampere at zero.
     * For magnitude >= |B| in mA, the original full K/B applies. */
    offset_mA_x4_q10 = (int64_t)offset_a_q10 * CURRENT_MA_PER_A * CURRENT_FIXED_SCALE;
    offset_limit_q10 = (int64_t)current_mA_x4 * CURRENT_CALIBRATION_Q10_SCALE;
    if (offset_mA_x4_q10 > offset_limit_q10)
        offset_mA_x4_q10 = offset_limit_q10;
    else if (offset_mA_x4_q10 < -offset_limit_q10)
        offset_mA_x4_q10 = -offset_limit_q10;
    calibrated_mA_x4_q10 = (int64_t)current_mA_x4 * gain_q10 + offset_mA_x4_q10;
    if (calibrated_mA_x4_q10 <= 0)
        return 0u;

    calibrated_mA_x4 = (calibrated_mA_x4_q10 + (CURRENT_CALIBRATION_Q10_SCALE / 2u)) / CURRENT_CALIBRATION_Q10_SCALE;
    if (calibrated_mA_x4 > (int64_t)CURRENT_MAX_MA_X4)
        return CURRENT_MAX_MA_X4;

    return (UINT32)calibrated_mA_x4;
#else
    /* D009 keeps its existing K/B-disabled policy. */
    (void)channel;
    return (current_mA_x4 > CURRENT_MAX_MA_X4) ? CURRENT_MAX_MA_X4 : (UINT32)current_mA_x4;
#endif
}

static UINT32 BmsCurrent_mAX4To_mA(UINT32 current_mA_x4)
{
    return (current_mA_x4 + (CURRENT_FIXED_SCALE / 2u)) / CURRENT_FIXED_SCALE;
}

static UINT32 BmsCurrent_Deadband_mA(void)
{
    return (g_u8BootCurrentZeroStatus == BOOT_CURRENT_ZERO_VALID)
               ? CURRENT_DEADBAND_CALIBRATED_MA
               : CURRENT_DEADBAND_FALLBACK_MA;
}

static UINT16 BmsCurrent_mAX4ToReport(UINT32 current_mA_x4, UINT16 report_divisor_mA)
{
    UINT32 divisor = CURRENT_FIXED_SCALE * (UINT32)report_divisor_mA;
    UINT32 report_value = (current_mA_x4 + (divisor / 2u)) / divisor;

    if (report_value > 0xFFFFu)
        return 0xFFFFu;

    return (UINT16)report_value;
}

static INT32 BmsCurrent_ApplyBootZeroX4(INT32 raw_signed)
{
    INT32 corrected_raw_x4 = raw_signed * (INT32)CURRENT_FIXED_SCALE;

    if (g_u8BootCurrentZeroStatus == BOOT_CURRENT_ZERO_VALID)
        corrected_raw_x4 -= g_i32BootCurrentZeroRawX4;

    return corrected_raw_x4;
}

static void BmsCurrent_BootZeroFail(UINT8 status)
{
    g_i32BootCurrentZeroRawX4 = 0;
    g_u8BootCurrentZeroStatus = status;
}

static void SH309_CurrentWaitFreshSample(void)
{
    UINT16 remain_ms = BOOT_CURRENT_ZERO_SAMPLE_INTERVAL_MS;

    while (remain_ms > 0u)
    {
        UINT16 slice_ms = (remain_ms > 100u) ? 100u : remain_ms;
        __delay_ms(slice_ms);
        remain_ms -= slice_ms;
    }
}

static UINT8 SH309_CurrentPrepareBootZero(void)
{
    /* Keep the external CTLC path disabled for the whole learning window. */
    MCUO_AFE_CTLC = 0;

    SH367309_Reg_Store.REG_MTP_CONF.bits.CADCON = 1u;
    SH367309_Reg_Store.REG_MTP_CONF.bits.CHGMOS = 0u;
    SH367309_Reg_Store.REG_MTP_CONF.bits.DSGMOS = 0u;
    SH367309_Reg_Store.REG_MTP_CONF.bits.PCHMOS = 0u;

    if (!MTPWrite(MTP_CONF, 1u, &SH367309_Reg_Store.REG_MTP_CONF.all))
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_CONFIG_WRITE_ERROR);
        return 0u;
    }

    return 1u;
}

static UINT8 SH309_CurrentCheckBootZeroSafe(void)
{
    MTP_REG_CONF confirmed_conf;
    UINT8 bstatus3 = 0u;

    confirmed_conf.all = 0u;
    if (!MTPRead(MTP_CONF, 1u, &confirmed_conf.all))
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_CONFIG_READBACK_ERROR);
        return 0u;
    }

    if (!confirmed_conf.bits.CADCON || confirmed_conf.bits.CHGMOS || confirmed_conf.bits.DSGMOS || confirmed_conf.bits.PCHMOS)
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_FET_ACTIVE);
        return 0u;
    }

    if (!MTPRead(MTP_BSTATUS3, 1u, &bstatus3))
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_SAMPLE_READ_ERROR);
        return 0u;
    }

    if ((bstatus3 & BOOT_CURRENT_FET_STATUS_MASK) != 0u)
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_FET_ACTIVE);
        return 0u;
    }

    return 1u;
}

static UINT8 SH309_CurrentReadRaw(INT32 *raw_signed)
{
    UINT8 cadc_data[BOOT_CURRENT_CADC_DATA_LENGTH];
    UINT16 raw_current;

    if (raw_signed == 0)
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_SAMPLE_READ_ERROR);
        return 0u;
    }

    if (!MTPRead(MTP_ADC2, BOOT_CURRENT_CADC_DATA_LENGTH, cadc_data))
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_SAMPLE_READ_ERROR);
        return 0u;
    }

    raw_current = ((UINT16)cadc_data[0] << 8) | (UINT16)cadc_data[1];
    *raw_signed = BmsCurrent_RawToSigned(raw_current);
    return 1u;
}

UINT8 BmsCurrent_BootZeroCalibrate(void)
{
#if 1
    INT32 raw1;
    INT32 raw2;
    INT32 delta;

    if (g_u8BootCurrentZeroStatus != BOOT_CURRENT_ZERO_NOT_RUN)
        return (g_u8BootCurrentZeroStatus == BOOT_CURRENT_ZERO_VALID) ? 1u : 0u;

    g_i32BootCurrentZeroRawX4 = 0;

    if (!SH309_CurrentPrepareBootZero())
        return 0u;

    SH309_CurrentWaitFreshSample();
    if (!SH309_CurrentCheckBootZeroSafe() || !SH309_CurrentReadRaw(&raw1) || !SH309_CurrentCheckBootZeroSafe())
        return 0u;

    SH309_CurrentWaitFreshSample();
    if (!SH309_CurrentCheckBootZeroSafe() || !SH309_CurrentReadRaw(&raw2) || !SH309_CurrentCheckBootZeroSafe())
        return 0u;

    if ((BmsCurrent_AbsI32(raw1) > (UINT32)BOOT_CURRENT_ZERO_MAX_ABS_COUNTS) || (BmsCurrent_AbsI32(raw2) > (UINT32)BOOT_CURRENT_ZERO_MAX_ABS_COUNTS))
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_OUT_OF_RANGE);
        return 0u;
    }

    delta = raw2 - raw1;
    if (BmsCurrent_AbsI32(delta) > (UINT32)BOOT_CURRENT_ZERO_MAX_DELTA_COUNTS)
    {
        BmsCurrent_BootZeroFail(BOOT_CURRENT_ZERO_UNSTABLE);
        return 0u;
    }

    g_i32BootCurrentZeroRawX4 = (raw1 + raw2) * 2;
    g_u8BootCurrentZeroStatus = BOOT_CURRENT_ZERO_VALID;
    return 1u;
#endif

    return 1u;
}

UINT8 BmsCurrent_IsBootZeroValid(void)
{
    return (g_u8BootCurrentZeroStatus == BOOT_CURRENT_ZERO_VALID) ? 1u : 0u;
}

UINT8 BmsCurrent_GetBootZeroStatus(void)
{
    return g_u8BootCurrentZeroStatus;
}

INT32 BmsCurrent_GetBootZeroRawX4(void)
{
    return BmsCurrent_IsBootZeroValid() ? g_i32BootCurrentZeroRawX4 : 0;
}

INT32 BmsCurrent_GetCurrent_mA(void)
{
    return g_i32Current_mA;
}

void BmsCurrent_Update(void)
{
    INT32 raw_signed = BmsCurrent_RawToSigned(U16_SwapEndian(Registers_AFE1.Cadc));
    INT32 corrected_raw_x4 = BmsCurrent_ApplyBootZeroX4(raw_signed);
    uint64_t measured_mA_x4 = SH309_CurrentRawX4To_mAX4(BmsCurrent_AbsI32(corrected_raw_x4));
    UINT32 deadband_mA = BmsCurrent_Deadband_mA();
    UINT32 current_mA_x4;
    UINT32 current_mA;

    if (measured_mA_x4 < (deadband_mA * CURRENT_FIXED_SCALE))
        measured_mA_x4 = 0u;

    current_mA_x4 = BmsCurrent_ApplyCalibration_mAX4(measured_mA_x4,
                                                     (corrected_raw_x4 > 0) ? MDL_ICHG : MDL_IDSG);
    current_mA = BmsCurrent_mAX4To_mA(current_mA_x4);
    if (current_mA_x4 == 0u)
        g_i32Current_mA = 0;
    else if (corrected_raw_x4 > 0)
        g_i32Current_mA = (INT32)current_mA;
    else
        g_i32Current_mA = -(INT32)current_mA;

    g_stCellInfoReport.u16Ichg = BmsCurrent_mAX4ToReport(
        (g_i32Current_mA > 0) ? current_mA_x4 : 0u,
        CURRENT_REPORT_MA_PER_LSB);
    g_stCellInfoReport.u16IDischg = BmsCurrent_mAX4ToReport(
        (g_i32Current_mA < 0) ? current_mA_x4 : 0u,
        CURRENT_REPORT_MA_PER_LSB);

#ifdef __VIRTURE_CURRENT__
    if (sys_time.isdebugenable == 1)
    {
        g_stCellInfoReport.u16Ichg = sys_time.CHG;
        g_stCellInfoReport.u16IDischg = sys_time.DSG;
    }
#endif
}

UINT32 AfeCurrent_GetSeq(void)
{
    return s_data.afeSeq;
}

static void AfeCurrent_NextSeq(void)
{
    if (++s_data.afeSeq == 0U)
    {
        ++s_data.afeSeq;
    }
}

void DataLoad_soc_test(void)
{
    static uint8_t test_state = 0;

    switch (test_state)
    {
    case 0:
        if (sys_time.isdebugenable == 1)
        {
            g_stCellInfoReport.u16Ichg = sys_time.CHG;
            g_stCellInfoReport.u16IDischg = 0;
            test_state = 1;
        }
        else
        {
            g_stCellInfoReport.u16Ichg = 0;
            g_stCellInfoReport.u16IDischg = sys_time.DSG;
            test_state = 1;
        }
        break;
    case 1:
        g_stCellInfoReport.u16Ichg = 0;
        g_stCellInfoReport.u16IDischg = 0;
        test_state = 0;
        break;
    default:
        test_state = 0;
        break;
    }
}
void DataLoad_Current(void)
{
    BmsCurrent_Update();
}

static void MonitorAFE_SetStatus(UINT8 num, UINT8 is_ok)
{
    switch (num)
    {
    case 0:
        SystemRuntime_SetAfeStatus(0U, is_ok);
        break;
    case 1:
        SystemRuntime_SetAfeStatus(1U, is_ok);
        break;
    default:
        break;
    }
}

static AFE_MONITOR_CH *MonitorAFE_GetChannel(UINT8 num);
static void MonitorAFE_ReportError(UINT8 num)
{
    switch (num)
    {
    case 0:
        System_ERROR_UserCallback(ERROR_AFE1);
        break;
    case 1:
        System_ERROR_UserCallback(ERROR_AFE2);
        break;
    default:
        break;
    }
}

static void MonitorAFE_ClearError(UINT8 num)
{
    switch (num)
    {
    case 0:
        System_ERROR_UserCallback(ERROR_REMOVE_AFE1);
        break;
    case 1:
        System_ERROR_UserCallback(ERROR_REMOVE_AFE2);
        break;
    default:
        break;
    }
}

static void MonitorAFE_Recover(UINT8 num)
{
    switch (num)
    {
    case 0:
        InitAFE1();
        break;
    case 1:
        SH367309_Enable_AFE_Wdt_Cadc_Drivers();
        break;
    default:
        break;
    }
}

static void MonitorAFE_UpdateChannel(UINT8 num, UINT8 result, UINT8 *fault_cnt, UINT8 *wake_cnt)
{
    AFE_MONITOR_CH *channel;

    if ((fault_cnt == 0) || (wake_cnt == 0))
    {
        return;
    }

    channel = MonitorAFE_GetChannel(num);
    if (channel == 0)
    {
        return;
    }

    if (result != 0)
    {
        UINT8 recover_slot;

        if (*fault_cnt < 0xFFU)
        {
            ++(*fault_cnt);
        }

        if (*fault_cnt >= MONITOR_AFE_RECOVER_TRIGGER)
        {
            recover_slot = (UINT8)((*fault_cnt - MONITOR_AFE_RECOVER_TRIGGER) / MONITOR_AFE_RECOVER_RETRY_STEP);
            if ((recover_slot == *wake_cnt) && (*wake_cnt < MONITOR_AFE_WAKE_RETRY_LIMIT))
            {
                MonitorAFE_Recover(num);
                ++(*wake_cnt);
            }
        }

        if ((*fault_cnt >= MONITOR_AFE_FAIL_LIMIT) && (channel->errorReported == 0U))
        {
            Init_Registers(num);
            channel->errorReported = 1U;
            MonitorAFE_ReportError(num);
        }

        MonitorAFE_SetStatus(num, 0);
    }
    else
    {
        *fault_cnt = 0U;
        *wake_cnt = 0U;
        channel->errorReported = 0U;

        MonitorAFE_SetStatus(num, 1);
        MonitorAFE_ClearError(num);
    }
}

static void MonitorAFE_UpdateSleepDelay(UINT8 is_error, UINT16 *delay_tick)
{
    if (delay_tick == 0)
    {
        return;
    }

    if (is_error)
    {
        if (++(*delay_tick) >= MONITOR_AFE_SLEEP_DELAY_TICKS)
        {
            *delay_tick = 0;
            LowPower_Request(NORMAL_MODE);
        }
    }
    else
    {
        *delay_tick = 0;
    }
}

static AFE_MONITOR_CH *MonitorAFE_GetChannel(UINT8 num)
{
    if (num >= 2U)
    {
        return 0;
    }

    return &s_data.mon.ch[num];
}

void MonitorAFE(UINT8 num, UINT8 Result)
{
    AFE_MONITOR_CH *channel;

    channel = MonitorAFE_GetChannel(num);
    if (channel != 0)
    {
        MonitorAFE_UpdateChannel(num, Result, &channel->faultCnt, &channel->wakeCnt);
    }

    MonitorAFE_UpdateSleepDelay(System_ERROR_UserCallback(ERROR_STATUS_AFE1), &s_data.mon.sleepDelay[0]);
    MonitorAFE_UpdateSleepDelay(System_ERROR_UserCallback(ERROR_STATUS_AFE2), &s_data.mon.sleepDelay[1]);
    /* Sleep after persistent storage communication faults too. */
    MonitorAFE_UpdateSleepDelay((UINT8)(System_ERROR_UserCallback(ERROR_STATUS_EEPROM_COM) ||
                                        System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE)),
                                &s_data.mon.sleepDelay[2]);
}

void open_ctlc(void)
{
    if (BmsCurrent_GetBootZeroStatus() == BOOT_CURRENT_ZERO_NOT_RUN)
    {
        return;
    }
    MCUO_AFE_CTLC = 1;
}
void close_ctlc(void)
{
    MCUO_AFE_CTLC = 0;
    // todo 会不会存在冲突，逻辑完备？？？
    GPIO_WriteBit(GPIO_MCC_C, PIN_MCC_C, Bit_RESET);
}

void new_todo_logi(void)
{
    static uint8_t mos_state = 0;

    charger_detect_and_keyLogi_200ms();

#if 1
    {
#ifdef DISP_VBAT_AND_TEMP_
        g_stCellInfoReport.u16VCell[29] = 0U;
        g_stCellInfoReport.u16VCell[30] = ADC_GetVbatMilliVolt();
        // g_stCellInfoReport.u16VCell[31] = Vbat_mv;
#endif // ! FAC_TEST
        UINT32 Vbat_mv = ADC_GetVbatMilliVolt();
        UINT32 fuse_vbat_threshold_mV = (UINT32)4280U * (UINT32)SeriesNum;
        UINT8 adc_vbat_fuse_ovp = (UINT8)((ADC_IsReady() != 0U) && (Vbat_mv >= fuse_vbat_threshold_mV));
        sys_time.test_adc_vbat_fuse_ovp = adc_vbat_fuse_ovp;
        sys_time.test_Vbat_mv = Vbat_mv;
#ifdef _UL_RENZHENG_ENABLE_
        static uint8_t state_fuse = 0;
        static uint32_t rong_fuse_afe_err_cnt = 0;
        static uint32_t rong_fuse = 0;
#endif

        switch (mos_state)
        {
        case 0:
            if (g_stCellInfoReport.u16Temperature[MOS_TEMP1] >= (95 + 40) * 10)
            {
                close_ctlc();
                FaultWarnRecord2(MosOTp_Third);
                mos_state = 1;
            }
            break;
        case 1:
            if (g_stCellInfoReport.u16Temperature[MOS_TEMP1] <= (75 + 40) * 10)
            {
                open_ctlc();
                mos_state = 0;
            }
            break;
        default:
            mos_state = 0;
            break;
        }

#ifdef _UL_RENZHENG_ENABLE_
        static bool err_afe = false;

        if (System_ERROR_UserCallback(ERROR_STATUS_AFE1) != 0U)
        {
            err_afe = 1;
            rong_fuse = 0;
            state_fuse = 0;

            close_ctlc();
            // todo mcc关了，when 开
            if ((adc_vbat_fuse_ovp != 0U))
            {
                if (++rong_fuse_afe_err_cnt >= (5 * 10))
                {
                    rong_fuse_afe_err_cnt = 0;
#ifdef _UL_RENZHENG_ENABLE_
                    GPIO_WriteBit(GPIO_RF_EN, PIN_RF_EN, Bit_SET);
                    sys_time.test_rf_en = 1;
#endif
                }
            }
            else
            {
                rong_fuse_afe_err_cnt = 0;
            }
        }
        else
        {
            static uint16_t delay_cnt = 0;
            rong_fuse_afe_err_cnt = 0;
            if (err_afe && (System_ERROR_UserCallback(ERROR_STATUS_AFE1) == 0U))
            {
                err_afe = 0;
                open_ctlc();
            }

            switch (state_fuse)
            {
            case 0:
                if ((g_stCellInfoReport.u16VCellMax >= 4270) && (g_stCellInfoReport.u16VCellMin >= 2000))
                {
                    ++delay_cnt;
                    if (delay_cnt >= 15)
                    {
                        delay_cnt = 0;
                        state_fuse = 1;
                        close_ctlc();
                        // 是否应该强制关掉放电？？？
                        FaultWarnRecord2(CellOvp_Third);
                        FaultWarnRecord2(BatOvp_Third);
                    }
                }
                else
                    delay_cnt = 0;
                break;
            case 1:
                if ((g_stCellInfoReport.u16VCellMax <= 4150))
                {
                    state_fuse = 0;
                    open_ctlc();
                }
                if (((g_stCellInfoReport.u16VCellMax >= 4280) || (adc_vbat_fuse_ovp != 0U)) && (g_stCellInfoReport.u16Ichg >= 2))
                {
                    if (++rong_fuse >= (15))
                    {
                        rong_fuse = 0;
#ifdef _UL_RENZHENG_ENABLE_
                        GPIO_WriteBit(GPIO_RF_EN, PIN_RF_EN, Bit_SET);
                        sys_time.test_rf_en = 1;
#endif
                    }
                }
                else
                {
                    rong_fuse = 0;
                }
                break;
            default:
                state_fuse = 0;
                break;
            }
        }
#endif
    }

    // 74hc595 控制5pin 18 seg led ,待完善spi驱动、配置
#endif
}

void App_AFEGet(void)
{
    // if (0 == g_st_SysTimeFlag.bits.b1Sys200msFlag || 0 != Sci_IsAnyPortBusy())
    if (0U == SysTime_Take200msTaskPeriod())
        return;

    MCUO_DEBUG_LED1 = !MCUO_DEBUG_LED1;
    MonitorAFE(0, UpdateVoltageFromBqMaximo());

    DataLoad_CellVolt();
    DataLoad_CellVoltMaxMinFind();
    DataLoad_Temperature();
    DataLoad_TemperatureMaxMinFind();
    DataLoad_Current();
    // DataLoad_soc_test();

    AfeCurrent_NextSeq();

    App_SH367309();
    new_todo_logi();
    App_SOC();

#ifdef VCELL_DISP_TEST
    // {
    //     g_stCellInfoReport.u16VCell[27] = g_stLowPowerRtcStatus.test_sample_voltage;
    //     g_stCellInfoReport.u16VCell[28] = g_stLowPowerRtcStatus.last;
    //     g_stCellInfoReport.u16VCell[29] = g_stLowPowerRtcStatus.cycles;
    //     g_stCellInfoReport.u16VCell[30] = g_stLowPowerRtcStatus.sleep;
    // }
    g_stCellInfoReport.u16VCell[31] = sys_time.rtc_sec_cnt;
#endif
}
