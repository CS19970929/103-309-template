#include "main.h"
#include "afe.h"

/* SH3673520: GPIO, SPI transport, register configuration and hardware operations. */

static bool s_afe_configured = false;
static uint8_t s_config_expected[21];

bool afe_is_configured(void)
{
    return s_afe_configured;
}

#define AFE3520_SCONF6_PROTECT_EN ((UINT8)0x7fu)
#define AFE3520_READBACK_MASK_ALL ((UINT8)0xffu)
#define AFE3520_SCONF2_CHECK_MASK ((UINT8)0x7fu)

static UINT8 AFE3520_WriteRegChecked(UINT8 reg, UINT8 val);
static UINT8 AFE3520_WriteRegMaskedChecked(UINT8 reg, UINT8 val, UINT8 mask);
static UINT8 AFE3520_ReadbackRegChecked(UINT8 reg, UINT8 val, UINT8 mask);
static UINT8 InitAFE3520_Registers(UINT8 chgmos, UINT8 dsgmos);


AFEDATA Registers_AFE1;
struct SH367309_Read SH367309_Read_AFE1;
UINT8 AFE1_LastFlag2ConversionFlags;

#define LENGTH_TBLTEMP_AFE_10K ((UINT16)56)
#define AFE3520_CELL_MAX ((UINT8)(sizeof(Registers_AFE1.Cell) / sizeof(Registers_AFE1.Cell[0])))
#define AFE3520_TEMP_ADC_MAX ((UINT16)32768u)
const UINT16 iSheldTemp_10K_AFE[LENGTH_TBLTEMP_AFE_10K] = {
	// AD(kΩ*100)		(Temp+40)*10
	11611,
	100, //-30
	8935,
	150, //-25
	6943,
	200, //-20
	5442,
	250, //-15
	4300,
	300, //-10
	3422,
	350, //-5
	2751,
	400, // 0
	2214,
	450, // 5
	1801,
	500, // 10
	1470,
	550, // 15
	1209,
	600, // 20
	1000,
	650, // 25
	831,
	700, // 30
	694,
	750, // 35
	583,
	800, // 40
	492,
	850, // 45
	416,
	900, // 50
	355,
	950, // 55
	303,
	1000, // 60
	260,
	1050, // 65
	224,
	1100, // 70
	193,
	1150, // 75
	167,
	1200, // 80
	146,
	1250, // 85
	127,
	1300, // 90
	111,
	1350, // 95
	98,
	1400, // 100
	86,
	1450, // 105
};

static UINT32 AFE3520_TempCodeToNtcX100(UINT16 adc_code)
{
	if (adc_code >= AFE3520_TEMP_ADC_MAX)
	{
		return 65535u;
	}

	return ((UINT32)1000u * adc_code) / (AFE3520_TEMP_ADC_MAX - adc_code);
}

// 这个code是啥
// const UINT8 code CRC8Table[]=


static void afe_bus_init(void)
{
	GPIO_InitTypeDef gpio;

	RCC_APB2PeriphClockCmd(RCC_SCK | RCC_MOSI | RCC_MISO | SH_CS_GPIO_CLK, ENABLE);
	sh_cs_high();
	GPIO_SetBits(PORT_SCK, PIN_SCK);
	GPIO_SetBits(PORT_MOSI, PIN_MOSI);

	gpio.GPIO_Mode = GPIO_Mode_Out_PP;
	gpio.GPIO_Speed = GPIO_Speed_2MHz;

	gpio.GPIO_Pin = PIN_SCK;
	GPIO_Init(PORT_SCK, &gpio);

	gpio.GPIO_Pin = PIN_MOSI;
	GPIO_Init(PORT_MOSI, &gpio);

	gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
	gpio.GPIO_Pin = PIN_MISO;
	GPIO_Init(PORT_MISO, &gpio);
}


static inline void sck_high(void)
{
	GPIO_SetBits(GPIO_SCLK_SPI, PIN_SCLK_SPI);
}

static inline void sck_low(void)
{
	GPIO_ResetBits(GPIO_SCLK_SPI, PIN_SCLK_SPI);
}

static inline void mosi_high(void)
{
	GPIO_SetBits(GPIO_MOSI_SPI, PIN_MOSI_SPI);
}

static inline void mosi_low(void)
{
	GPIO_ResetBits(GPIO_MOSI_SPI, PIN_MOSI_SPI);
}

static inline uint8_t miso_read(void)
{
	return GPIO_ReadInputDataBit(GPIO_MISO_SPI, PIN_MISO_SPI) ? 1u : 0u;
}

void sh36735_spi_sw_init(void)
{
	sh_cs_high();
	sck_high();
	mosi_high();
}

uint8_t sh36735_spi_xfer(uint8_t tx)
{
	uint8_t i;
	uint8_t rx = 0;

	for (i = 0; i < 8u; ++i)
	{
		if ((tx & 0x80u) != 0u)
		{
			mosi_high();
		}
		else
		{
			mosi_low();
		}
		tx <<= 1;

		sck_low();
		sh_delay_us(1);

		sck_high();
		sh_delay_us(1);

		rx <<= 1;
		rx |= miso_read();
	}

	sck_high();
	return rx;
}


#ifndef SH_WRITE_CRC_INCLUDE_LEN
#define SH_WRITE_CRC_INCLUDE_LEN 0
#endif

#ifndef SH_SPI_RETRY_MAX
#define SH_SPI_RETRY_MAX 5u
#endif

#define SH_SPI_READ_IDLE_BYTE 0xFFu
#define SH_REG_WRITE_MIN      0x40u
#define SH_REG_WRITE_MAX      0x59u
#define SH_REG_READ_MIN       0x40u
#define SH_REG_READ_MAX       0x99u
#define SH_SPI_READ_MAX_LEN   ((uint8_t)(SH_REG_READ_MAX - SH_REG_READ_MIN + 1u))

static uint8_t sh36735_crc8_update(uint8_t crc, uint8_t data)
{
    int b;

    crc ^= data;
    for (b = 0; b < 8; b++) {
        if (crc & 0x80) {
            crc = (uint8_t)((crc << 1) ^ 0x07);
        } else {
            crc = (uint8_t)(crc << 1);
        }
    }

    return crc;
}

uint8_t sh36735_crc8(const uint8_t *buf, uint32_t len)
{
    uint8_t crc = 0x00;
    uint32_t i;

    for (i = 0; i < len; i++) {
        crc = sh36735_crc8_update(crc, buf[i]);
    }

    return crc;
}

static void sh_spi_begin_frame(void)
{
    sh_cs_high();
    sh_delay_us(1);
    sh_cs_low();
    sh_delay_us(1);
}

static void sh_spi_end_frame(void)
{
    sh_delay_us(1);
    sh_cs_high();
    sh_delay_us(1);
}


static uint8_t sh_crc8_write(uint8_t cmd, uint8_t reg, uint8_t val)
{
#if SH_WRITE_CRC_INCLUDE_LEN
    uint8_t tmp[4] = { cmd, reg, 0x01, val };
    return sh36735_crc8(tmp, 4);
#else
    uint8_t tmp[3] = { cmd, reg, val };
    return sh36735_crc8(tmp, 3);
#endif
}

static bool sh36735_write_addr_valid(uint8_t reg)
{
    return ((reg >= SH_REG_WRITE_MIN) && (reg <= SH_REG_WRITE_MAX));
}

static bool sh36735_read_range_valid(uint8_t reg, uint8_t n)
{
    uint16_t last_reg;

    if ((n == 0u) || (n > SH_SPI_READ_MAX_LEN)) {
        return false;
    }

    if ((reg < SH_REG_READ_MIN) || (reg > SH_REG_READ_MAX)) {
        return false;
    }

    last_reg = (uint16_t)reg + (uint16_t)n - 1u;
    return (last_reg <= SH_REG_READ_MAX);
}

static bool sh36735_write_reg_u8_once(uint8_t reg, uint8_t val)
{
    uint8_t crc = sh_crc8_write(SH_SPI_CMD_WRITE_REG, reg, val);
    uint8_t rx0;
    uint8_t rx1;
    uint8_t rx2;
    uint8_t rx3;
    uint8_t rx4;

    sh_spi_begin_frame();

    rx0 = sh36735_spi_xfer(SH_SPI_CMD_WRITE_REG);
    rx1 = sh36735_spi_xfer(reg);
    rx2 = sh36735_spi_xfer(val);
    rx3 = sh36735_spi_xfer(crc);
    rx4 = sh36735_spi_xfer(0x00);

    sh_spi_end_frame();

    return ((rx0 == SH_SPI_READ_IDLE_BYTE)
            && (rx1 == SH_SPI_CMD_WRITE_REG)
            && (rx2 == reg)
            && (rx3 == val)
            && (rx4 == SH_SPI_ACK_OK));
}

bool sh36735_write_reg_u8(uint8_t reg, uint8_t val)
{
    uint8_t retry;

    if (!sh36735_write_addr_valid(reg)) {
        return false;
    }

    for (retry = 0; retry < SH_SPI_RETRY_MAX; ++retry) {
        if (sh36735_write_reg_u8_once(reg, val)) {
            return true;
        }
        sh_delay_us(1000);
    }
    return false;
}

static bool sh36735_read_regs_once(uint8_t reg, uint8_t *buf, uint8_t n)
{
    uint8_t rx0;
    uint8_t rx1;
    uint8_t rx2;
    uint8_t rx3;
    uint8_t crc_rx;
    uint8_t crc;
    uint8_t data[SH_SPI_READ_MAX_LEN];
    uint8_t i;
    bool frame_ok;

    sh_spi_begin_frame();

    rx0 = sh36735_spi_xfer(SH_SPI_CMD_READ_REG);
    rx1 = sh36735_spi_xfer(reg);
    rx2 = sh36735_spi_xfer(n);
    rx3 = sh36735_spi_xfer(0x00);

    for (i = 0; i < n; i++) {
        data[i] = sh36735_spi_xfer(0x00);
    }

    crc_rx = sh36735_spi_xfer(0x00);

    sh_spi_end_frame();

    crc = 0x00;
    crc = sh36735_crc8_update(crc, rx0);
    crc = sh36735_crc8_update(crc, rx1);
    crc = sh36735_crc8_update(crc, rx2);
    crc = sh36735_crc8_update(crc, rx3);
    for (i = 0; i < n; i++) {
        crc = sh36735_crc8_update(crc, data[i]);
    }

    frame_ok = ((rx0 == SH_SPI_READ_IDLE_BYTE)
                && (rx1 == SH_SPI_CMD_READ_REG)
                && (rx2 == reg)
                && (rx3 == n)
                && (crc == crc_rx));

    if (frame_ok) {
        for (i = 0; i < n; i++) {
            buf[i] = data[i];
        }
    }

    return frame_ok;
}

bool sh36735_read_regs(uint8_t reg, uint8_t *buf, uint8_t n)
{
    uint8_t retry;

    if (!buf || !sh36735_read_range_valid(reg, n)) {
        return false;
    }

    for (retry = 0; retry < SH_SPI_RETRY_MAX; ++retry) {
        if (sh36735_read_regs_once(reg, buf, n)) {
            return true;
        }
        sh_delay_us(1000);
    }
    return false;
}

static bool sh36735_sw_reset_once(void)
{
    uint8_t tmp[3] = { SH_SPI_CMD_SW_RESET, 0xBB, 0xCC };
    uint8_t crc = sh36735_crc8(tmp, 3);
    uint8_t rx0;
    uint8_t rx1;
    uint8_t rx2;
    uint8_t rx3;
    uint8_t rx4;

    sh_spi_begin_frame();

    rx0 = sh36735_spi_xfer(SH_SPI_CMD_SW_RESET);
    rx1 = sh36735_spi_xfer(0xBB);
    rx2 = sh36735_spi_xfer(0xCC);
    rx3 = sh36735_spi_xfer(crc);
    rx4 = sh36735_spi_xfer(0x00);

    sh_spi_end_frame();

    return ((rx0 == SH_SPI_READ_IDLE_BYTE)
            && (rx1 == SH_SPI_CMD_SW_RESET)
            && (rx2 == 0xBB)
            && (rx3 == 0xCC)
            && (rx4 == SH_SPI_ACK_OK));
}

bool sh36735_sw_reset(void)
{
    uint8_t retry;

    for (retry = 0; retry < SH_SPI_RETRY_MAX; ++retry) {
        if (sh36735_sw_reset_once()) {
            return true;
        }
        sh_delay_us(1000);
    }
    return false;
}

static UINT8 AFE3520_WriteRegChecked(UINT8 reg, UINT8 val)
{
	return AFE3520_WriteRegMaskedChecked(reg, val, AFE3520_READBACK_MASK_ALL);
}

static UINT8 AFE3520_WriteRegMaskedChecked(UINT8 reg, UINT8 val, UINT8 mask)
{
	if (!sh36735_write_reg_u8(reg, val))
	{
		return 1;
	}

	return AFE3520_ReadbackRegChecked(reg, val, mask);
}

static UINT8 AFE3520_ReadbackRegChecked(UINT8 reg, UINT8 val, UINT8 mask)
{
	UINT8 readback = 0;

	if (!sh36735_read_regs(reg, &readback, 1))
	{
		return 1;
	}

	return ((readback & mask) == (val & mask)) ? 0 : 1;
}

/* Product's existing verified-at-startup register values. Keep the thresholds
 * unchanged until the board's sense resistance and protection requirements
 * have been validated. Low-temperature codes use the low 8 bits of the ratio. */
#define AFE_OV_MV 4250u
#define AFE_UV_MV 2650u
#define AFE_NTC_CODE(res_x1000) ((512u * (res_x1000)) / (10000u + (res_x1000)))

static UINT8 InitAFE3520_Registers(UINT8 chgmos, UINT8 dsgmos)
{
	static const struct { uint8_t reg; uint8_t value; } cfg[] = {
		{ AFE_SCONF5, 0x18 },
		{ AFE_SCONF3, 0 },
		{ AFE_SCONF6, AFE3520_SCONF6_PROTECT_EN },
		{ AFE_OVT_OVH, (AFE_OV_MV / 5u) >> 8 },
		{ AFE_OVL, (uint8_t)(AFE_OV_MV / 5u) },
		{ AFE_UVT_UVH, (AFE_UV_MV / 5u) >> 8 },
		{ AFE_UVL, (uint8_t)(AFE_UV_MV / 5u) },
		{ AFE_OCD2V_OCD2T, 3 },
		{ AFE_OCCV_OCCT, 7 },
		{ AFE_REG_OTC, (uint8_t)AFE_NTC_CODE(3550u) },
		{ AFE_REG_UTC, (uint8_t)AFE_NTC_CODE(27513u) },
		{ AFE_REG_OTD, (uint8_t)AFE_NTC_CODE(1935u) },
		{ AFE_REG_UTD, (uint8_t)AFE_NTC_CODE(116110u) }
	};
	UINT8 i;
	(void)chgmos;
	(void)dsgmos;
	GPIO_ResetBits(GPIO_M_CCC, PIN_M_CCC);
	AFE3520_SyncSeriesNum(SeriesNum);

	if (AFE3520_WriteRegChecked(AFE_SCONF1, 0u))
		goto fail;
	if (AFE3520_WriteRegMaskedChecked(AFE_SCONF2, 0x80u, AFE3520_SCONF2_CHECK_MASK))
		goto fail;
	if (AFE3520_WriteRegChecked(AFE_SCONF4, SeriesNum))
		goto fail;
	for (i = 0; i < sizeof(cfg) / sizeof(cfg[0]); ++i)
		if (AFE3520_WriteRegChecked(cfg[i].reg, cfg[i].value))
			goto fail;

	if (!sh36735_read_regs(AFE_SCONF1, s_config_expected, sizeof(s_config_expected)))
		goto fail;
	Registers_AFE1.sonf2.all = s_config_expected[1];
	Registers_AFE1.sonf4 = s_config_expected[3];
	System_ERROR_UserCallback(ERROR_REMOVE_SPI);
	return 0;
fail:
	System_ERROR_UserCallback(ERROR_SPI);
	return 1;
}

/* SCONF2/3/7 include live MOS, load-detect and other command bits. Compare
 * the static protection configuration, not the dynamic command/status bits. */
static bool afe_configuration_matches(const AFEDATA *snapshot)
{
	const uint8_t *reg = &snapshot->sonf1;
	uint8_t i;
	if (!s_afe_configured || reg[3] != s_config_expected[3] ||
	    reg[4] != s_config_expected[4] || reg[5] != s_config_expected[5])
		return false;
	for (i = AFE_OVT_OVH - AFE_SCONF1; i <= AFE_REG_UTD - AFE_SCONF1; ++i)
		if (reg[i] != s_config_expected[i])
			return false;
	return true;
}


bool afe_init(void)
{
    s_afe_configured = false;
    bms_invalidate_sample();
    afe_bus_init();
    sh36735_spi_sw_init();
    s_afe_configured = (InitAFE3520_Registers(0, 0) == 0u);
    return s_afe_configured;
}

UINT8 UpdateVoltageFromBqMaximo(void)
{
	UINT8 i, result = 0;
	UINT8 cell_count;
	UINT32 u32temp = 0;
	AFEDATA snapshot = Registers_AFE1;

	if (!sh36735_read_regs(0x40,  (uint8_t *)&snapshot.sonf1, (0x46 - 0x40 + 1)))
	{
		result |= AFE_UPDATE_ERR_SCONF;
	}
	if (!sh36735_read_regs(0x47,  (uint8_t *)&snapshot.OWV_ALARMH, (0x57 - 0x47 + 1)))
	{
		result |= AFE_UPDATE_ERR_THRESHOLD;
	}
	// sh36735_read_regs(0x5B, (uint8_t *)&Registers_AFE1.bstatus1, (0x5c - 0x5b + 1));
	if (!sh36735_read_regs(0x58,  (uint8_t *)&snapshot.flag1, (0x5C - 0x58 + 1)))
	{
		result |= AFE_UPDATE_ERR_STATUS;
	}
	else
	{
		/* Reading FLAG2 clears VADC/CADC flags in the AFE. Latch them here. */
		AFE1_LastFlag2ConversionFlags = snapshot.flag2.all & AFE_FLAG2_CONVERSION_MASK;
	}
#if 1
	// sh36735_read_regs(0x5D,  (uint8_t *)&snapshot.Temp1, (0x90 - 0x5D + 1));
	if (!sh36735_read_regs(0x5D, (uint8_t *)&snapshot.Temp1, (0x96 - 0x5D + 1)))
	{
		result |= AFE_UPDATE_ERR_ADC;
	}
#endif
	if (result != AFE_UPDATE_OK)
	{
		sys_time.crc_err = true;
		System_ERROR_UserCallback(ERROR_SPI);
		return result;
	}
	if (!afe_configuration_matches(&snapshot))
	{
		s_afe_configured = false;
		(void)afe_set_mos(false, false);
		System_ERROR_UserCallback(ERROR_SPI);
		return AFE_UPDATE_ERR_SCONF;
	}
	Registers_AFE1 = snapshot;
	sys_time.crc_err = false;
	System_ERROR_UserCallback(ERROR_REMOVE_SPI);
	// sh36735_read_regs(0x40, (uint8_t *)Registers_AFE1.sonf1, (0x99 - 0x40 + 1));
	SystemStatus.bits.b1Status_MOS_CHG = Registers_AFE1.bstatus1.bits.CHG_FET & GPIO_ReadOutputDataBit(GPIO_M_CCC, PIN_M_CCC);
	SystemStatus.bits.b1Status_MOS_DSG = Registers_AFE1.bstatus1.bits.DSG_FET;

	// if (MTPRead(MTP_TEMP1, sizeof(Registers_AFE1), (UINT8 *)&Registers_AFE1))
	{ // demo代码返回1为OK，
		cell_count = (SeriesNum > AFE3520_CELL_MAX) ? AFE3520_CELL_MAX : SeriesNum;
		for (i = 0; i < cell_count; i++)
		{
			SH367309_Read_AFE1.u16VCell[i] = ((UINT32)U16_SwapEndian(Registers_AFE1.Cell[i]) * 5 >> 5); ////Vcell*5/32
		}
		for (; i < AFE3520_CELL_MAX; i++)
		{
			SH367309_Read_AFE1.u16VCell[i] = 0;
		}

		u32temp = AFE3520_TempCodeToNtcX100(U16_SwapEndian(Registers_AFE1.Temp1));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[0] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);
		u32temp = AFE3520_TempCodeToNtcX100(U16_SwapEndian(Registers_AFE1.Temp2));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[1] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);
		u32temp = AFE3520_TempCodeToNtcX100(U16_SwapEndian(Registers_AFE1.Temp3));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[2] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);
		u32temp = AFE3520_TempCodeToNtcX100(U16_SwapEndian(Registers_AFE1.Temp4));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[3] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);

		u32temp = AFE3520_TempCodeToNtcX100(U16_SwapEndian(Registers_AFE1.TempI));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[4] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);

		// 电流要不要加滤波1s除以4，demo是这样的，现在先观察一下
		// SH367309_Read_AFE1.i16Current = (UINT16)((UINT32)U16_SwapEndian(Registers_AFE1.Cadc)*200/(21470*RSENSE));		//TODO
		SH367309_Read_AFE1.u16Current = U16_SwapEndian(Registers_AFE1.Cadc);
		// SH367309_Read_AFE1.vbatB = ((uint32_t)U16_SwapEndian(Registers_AFE1.VTOP) *5 >> 5 * 25);
		SH367309_Read_AFE1.vbatB = (((UINT32)U16_SwapEndian(Registers_AFE1.VTOP) * 125u) >> 5);  ////Vcell*5/32
		SH367309_Read_AFE1.vbatC = (((UINT32)U16_SwapEndian(Registers_AFE1.VCHGR) * 125u) >> 5); ////Vcell*5/32
	}

	//	else
	//	{
	//		result = 1;
	//	}
	return result;
}
static bool SH_AFE_IsFlag2Protect(AFE_ProtectType AFE_Protect)
{
	return (((UINT16)AFE_Protect & (UINT16)AFE_REG_FLAG2) != 0u);
}

static UINT8 SH_AFE_GetProtectMask(AFE_ProtectType AFE_Protect)
{
	return (UINT8)((UINT16)AFE_Protect & 0xFFu);
}

bool SH_AFE_ClearProtectFlag(AFE_ProtectType AFE_Protect)
{
#if 1
	bool is_flag2 = SH_AFE_IsFlag2Protect(AFE_Protect);
	uint8_t flag_mask = SH_AFE_GetProtectMask(AFE_Protect);
	uint8_t flag_reg = is_flag2 ? AFE_FLAG2 : AFE_FLAG1;
	uint8_t flag_value;
	uint8_t write_reg;
	uint8_t readback = 0;

	if (0u == flag_mask)
	{
		return false;
	}

	if (!sh36735_read_regs(AFE_SCONF2, &write_reg, 1) ||
	    !sh36735_write_reg_u8(AFE_SCONF2, (uint8_t)(write_reg | 0x80u)))
	{
		System_ERROR_UserCallback(ERROR_SPI);
		return false;
	}

	/* W0C: preserve all other protection bits, even if newly asserted. */
	flag_value = (uint8_t)~flag_mask;
	if (is_flag2)
		flag_value &= 0xFCu;
	if (!sh36735_write_reg_u8(flag_reg, flag_value))
	{
		System_ERROR_UserCallback(ERROR_SPI);
		return false;
	}

	if (!sh36735_read_regs(flag_reg, &readback, 1))
	{
		System_ERROR_UserCallback(ERROR_SPI);
		return false;
	}

	if (is_flag2)
	{
		Registers_AFE1.flag2.all = readback;
		AFE1_LastFlag2ConversionFlags |= (readback & AFE_FLAG2_CONVERSION_MASK);
	}
	else
	{
		Registers_AFE1.flag1.all = readback;
	}

	/* A still-active protection is not a transport error. */
	return ((readback & flag_mask) == 0u);
#endif
}

static bool afe_set_mos_mask(uint8_t mask, uint8_t requested)
{
    uint8_t value, readback;
    requested &= mask;
    if (requested && !afe_is_configured())
        return false;

    if ((mask & 0x01u) && !(requested & 0x01u))
        GPIO_ResetBits(GPIO_M_CCC, PIN_M_CCC);

    if (!sh36735_read_regs(AFE_SCONF2, &value, 1))
        goto fail;
    value = (uint8_t)((value & ~mask) | requested | 0x80u);
    if (!sh36735_write_reg_u8(AFE_SCONF2, value) ||
        !sh36735_read_regs(AFE_SCONF2, &readback, 1) ||
        ((readback ^ value) & 0x7Fu) != 0u)
        goto fail;

    Registers_AFE1.sonf2.all = readback;
    if ((mask & 0x01u) && (requested & 0x01u))
        GPIO_SetBits(GPIO_M_CCC, PIN_M_CCC);
    return true;
fail:
    System_ERROR_UserCallback(ERROR_SPI);
    return false;
}

bool afe_set_mos(bool chg, bool dsg)
{
    return afe_set_mos_mask(0x03u, (uint8_t)((chg ? 0x01u : 0u) | (dsg ? 0x02u : 0u)));
}

void SH367309_DriverMos_Ctrl(GPIO_Type type, UINT8 on)
{
    uint8_t mask;
    if (type != GPIO_CHG && type != GPIO_DSG)
        return;
    mask = (type == GPIO_CHG) ? 0x01u : 0x02u;
    (void)afe_set_mos_mask(mask, on ? mask : 0u);
}

bool afe_set_series(uint8_t series)
{
    uint8_t value, readback;
    if (series < AFE3520_CELL_SERIES_MIN || series > AFE3520_CELL_SERIES_MAX ||
        !afe_is_configured())
        return false;
    if (series == SeriesNum)
        return true;

    if (!afe_set_mos(false, false) || !afe_set_balance(0u) ||
        !sh36735_read_regs(AFE_SCONF4, &value, 1))
        return false;
    value = (uint8_t)((value & 0xE0u) | series);
    if (!sh36735_write_reg_u8(AFE_SCONF4, value) ||
        !sh36735_read_regs(AFE_SCONF4, &readback, 1) || value != readback)
    {
        s_afe_configured = false;
        System_ERROR_UserCallback(ERROR_SPI);
        return false;
    }
    Registers_AFE1.sonf4 = readback;
    s_config_expected[AFE_SCONF4 - AFE_SCONF1] = readback;
    AFE3520_SyncSeriesNum(series);
    bms_invalidate_sample();
    return true;
}
bool afe_set_balance(uint32_t mask)
{
    uint8_t actual[3];
    uint8_t h = (uint8_t)(mask >> 16);
    uint8_t m = (uint8_t)(mask >> 8);
    uint8_t l = (uint8_t)mask;
    bool ok;

    if ((mask & 0xFFF00000u) != 0u || (mask && !afe_is_configured()))
        return false;

    ok = sh36735_write_reg_u8(AFE_BALANCEH, h)
      && sh36735_write_reg_u8(AFE_BALANCEM, m)
      && sh36735_write_reg_u8(AFE_BALANCEL, l)
      && sh36735_read_regs(AFE_BALANCEH, actual, 3)
      && actual[0] == h && actual[1] == m && actual[2] == l;
    if (!ok)
    {
        /* Best effort to undo a partial mask. Never report success. */
        (void)sh36735_write_reg_u8(AFE_BALANCEH, 0);
        (void)sh36735_write_reg_u8(AFE_BALANCEM, 0);
        (void)sh36735_write_reg_u8(AFE_BALANCEL, 0);
        System_ERROR_UserCallback(ERROR_SPI);
    }
    return ok;
}
bool afe_set_load_detection(bool enable)
{
    uint8_t value, actual;
    if (enable)
    {
        if (!sh36735_read_regs(AFE_SCONF7, &value, 1))
            goto fail;
        value &= (uint8_t)~0x40u;
        if (!sh36735_write_reg_u8(AFE_SCONF7, value))
            goto fail;
    }
    if (!sh36735_read_regs(AFE_SCONF3, &value, 1))
        goto fail;
    Registers_AFE1.sonf3.all = value;
    Registers_AFE1.sonf3.bits.CRLD_EN = enable ? 2u : 0u;
    if (!sh36735_write_reg_u8(AFE_SCONF3, Registers_AFE1.sonf3.all) ||
        !sh36735_read_regs(AFE_SCONF3, &actual, 1))
        goto fail;
    Registers_AFE1.sonf3.all = actual;
    return Registers_AFE1.sonf3.bits.CRLD_EN == (enable ? 2u : 0u);
fail:
    System_ERROR_UserCallback(ERROR_SPI);
    return false;
}

bool afe_refresh_load_status(void)
{
    if (sh36735_read_regs(AFE_BSTATUS2, &Registers_AFE1.bstatus2.all, 1))
        return true;
    System_ERROR_UserCallback(ERROR_SPI);
    return false;
}

bool afe_sleep(void)
{
    bool balance_ok = (CellBalance_ForceOff() == 0u);
    bool mode_ok = sh36735_write_reg_u8(AFE_SCONF1, 0xAAu);
    if (!mode_ok)
        System_ERROR_UserCallback(ERROR_SPI);
    return balance_ok && mode_ok;
}

void AFE_Sleep(void)
{
    (void)afe_sleep();
}

void SH_AFE_GetProtectStatus(void)
{
	if (Registers_AFE1.flag1.bits.ov_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp = 1;
	}
	if (Registers_AFE1.flag1.bits.uv_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp = 1;
	}
	if (Registers_AFE1.flag1.bits.occ_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1IchgOcp = 1;
	}
	if (Registers_AFE1.flag1.bits.ocd1_flg || Registers_AFE1.flag1.bits.ocd2_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp = 1;
	}
	if (Registers_AFE1.flag1.bits.sc_flg)
	{
		System_ErrFlag.u8ErrFlag_CBC_DSG = 1;
	}

	if (Registers_AFE1.flag2.bits.otc_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgOtp = 1;
	}
	if (Registers_AFE1.flag2.bits.utc_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgUtp = 1;
	}
	if (Registers_AFE1.flag2.bits.otd_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgOtp = 1;
	}
	if (Registers_AFE1.flag2.bits.utd_flg)
	{
		g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgUtp = 1;
	}
}
