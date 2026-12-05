#include "main.h"

SYSINFO_T sysinfo;

static bool store_failed;

UINT32 u32E2P_Pro_VolCur_WriteFlag = 0;
UINT32 u32E2P_Pro_Temp_WriteFlag = 0;
UINT32 u32E2P_Pro_Other_WriteFlag = 0;
UINT32 u32E2P_RTC_Element_WriteFlag = 0;
UINT32 u32E2P_OtherElement1_WriteFlag = 0;
UINT32 u32E2P_HeatCool_WriteFlag = 0;

UINT8 u8E2P_SocTable_WriteFlag = 0;
UINT8 u8E2P_CopperLoss_WriteFlag = 0;
UINT8 u8E2P_KB_WriteFlag = 0;

UINT8 u8E2P_KB_WritePos = 0;

void InitData_E2prom(void);

// 产生IIC起始信号
void IIC_Start_SEE(void)
{
	SDA_OUT_SEE(); // sda线输出
	IIC_SDA_SEE = 1;
	IIC_SCL_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SDA_SEE = 0; // START:when CLK is high,DATA change form high to low
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 0; // 钳住I2C总线，准备发送或接收数据
}

// 产生IIC停止信号
void IIC_Stop_SEE(void)
{
	SDA_OUT_SEE(); // sda线输出
	IIC_SCL_SEE = 0;
	IIC_SDA_SEE = 0; // STOP:when CLK is high DATA change form low to high
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SDA_SEE = 1; // 发送I2C总线结束信号
	__delay_us(DELAY_US_IIC_EEPROM);
}

// 等待应答信号到来
// 返回值：1，接收应答失败
//         0，接收应答成功
UINT8 IIC_Wait_Ack_SEE(void)
{
	UINT8 ucErrTime = 0;
	SDA_IN_SEE(); // SDA设置为输入
	// IIC_SDA_SEE=1;__delay_us(4);
	IIC_SCL_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	while (READ_SDA_SEE)
	{
		ucErrTime++;
		if (ucErrTime > 250)
		{
			IIC_Stop_SEE();
			return 1;
		}
	}
	IIC_SCL_SEE = 0; // 时钟输出0
	__delay_us(DELAY_US_IIC_EEPROM);
	return 0;
}

// 产生ACK应答
void IIC_Ack_SEE(void)
{
	IIC_SCL_SEE = 0;
	SDA_OUT_SEE();
	IIC_SDA_SEE = 0;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 0;
}

// 不产生ACK应答
void IIC_NAck_SEE(void)
{
	IIC_SCL_SEE = 0;
	SDA_OUT_SEE();
	IIC_SDA_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 1;
	__delay_us(DELAY_US_IIC_EEPROM);
	IIC_SCL_SEE = 0;
}

// IIC发送一个字节
// 返回从机有无应答
// 1，有应答
// 0，无应答
void IIC_Send_Byte_SEE(UINT8 txd)
{
	UINT8 t;
	SDA_OUT_SEE();
	IIC_SCL_SEE = 0; // 拉低时钟开始数据传输
	for (t = 0; t < 8; t++)
	{
		// IIC_SDA=(txd&0x80)>>7;
		if ((txd & 0x80) >> 7)
			IIC_SDA_SEE = 1;
		else
			IIC_SDA_SEE = 0;
		txd <<= 1;
		__delay_us(DELAY_US_IIC_EEPROM); // 对TEA5767这三个延时都是必须的
		IIC_SCL_SEE = 1;
		__delay_us(DELAY_US_IIC_EEPROM);
		IIC_SCL_SEE = 0;
		__delay_us(DELAY_US_IIC_EEPROM);
	}
}

// 读1个字节，ack=1时，发送ACK，ack=0，发送nACK
UINT8 IIC_Read_Byte_SEE(unsigned char ack)
{
	unsigned char i, receive = 0;
	SDA_IN_SEE(); // SDA设置为输入
	for (i = 0; i < 8; i++)
	{
		IIC_SCL_SEE = 0;
		__delay_us(DELAY_US_IIC_EEPROM);
		IIC_SCL_SEE = 1;
		receive <<= 1;
		if (READ_SDA_SEE)
			receive++;
		__delay_us(DELAY_US_IIC_EEPROM);
	}
	if (!ack)
		IIC_NAck_SEE(); // 发送nACK
	else
		IIC_Ack_SEE(); // 发送ACK
	return receive;
}

// 以下想法失败
UINT8 ReadEEPROM_Byte2(UINT16 addr, UINT8 *data)
{
	IIC_Start_SEE();
	IIC_Send_Byte_SEE(sEEAddress | I2C_RW_W); // 发送写命令
	if (1 == IIC_Wait_Ack_SEE())
	{
		return 1; // 但是返回值的问题，只能在这里加了
	}

#ifndef AT24C02
	IIC_Send_Byte_SEE(addr >> 8); // 发送高地址
	if (1 == IIC_Wait_Ack_SEE())
	{
		return 1;
	}
#endif

	IIC_Send_Byte_SEE(addr % 256); // 发送低地址
	if (1 == IIC_Wait_Ack_SEE())
	{
		return 1;
	}

	IIC_Start_SEE();
	IIC_Send_Byte_SEE(sEEAddress | I2C_RW_R); // 进入接收模式
	if (1 == IIC_Wait_Ack_SEE())
	{
		return 1;
	}

	*data = IIC_Read_Byte_SEE(0);
	IIC_Stop_SEE(); // 产生一个停止条件
	return 0;
}

// 后续维护人员禁止使用这个函数
UINT8 WriteEEPROM_Byte(UINT16 addr, UINT8 val)
{
	Feed_IWatchDog;
	MCUO_E2PR_WP = 0;

	IIC_Start_SEE();
	IIC_Send_Byte_SEE(sEEAddress | I2C_RW_W); // 发送写命令
	if (1 == IIC_Wait_Ack_SEE())
	{
		goto fail;
	}

#ifndef AT24C02
	IIC_Send_Byte_SEE(addr >> 8); // 发送高地址
	if (1 == IIC_Wait_Ack_SEE())
	{
		goto fail;
	}

#endif

	IIC_Send_Byte_SEE(addr % 256); // 发送低地址
	if (1 == IIC_Wait_Ack_SEE())
	{
		goto fail;
	}
	IIC_Send_Byte_SEE(val); // 发送字节
	if (1 == IIC_Wait_Ack_SEE())
	{
		goto fail;
	}
	IIC_Stop_SEE(); // 产生一个停止条件
	__delay_ms(5);	// EEPROM特性，需要5ms保证写完

	MCUO_E2PR_WP = 1;
	Feed_IWatchDog;
	return 0;
fail:
	IIC_Stop_SEE();
	MCUO_E2PR_WP = 1;
	Feed_IWatchDog;
	return 1;
}

UINT8 ReadEEPROM_Byte(UINT16 addr)
{
	UINT8 data = 0xFF;
	Feed_IWatchDog;
	if (ReadEEPROM_Byte2(addr, &data))
	{
		store_failed = true;
		System_ERROR_UserCallback(ERROR_EEPROM_COM);
	}
	return data;
}

static bool read_word_checked(UINT16 addr, UINT16 *value)
{
	UINT8 lo, hi;
	Feed_IWatchDog;
	if (ReadEEPROM_Byte2(addr, &lo) || ReadEEPROM_Byte2(addr + 1, &hi))
	{
		store_failed = true;
		System_ERROR_UserCallback(ERROR_EEPROM_COM);
		return false;
	}
	*value = (UINT16)lo | ((UINT16)hi << 8);
	return true;
}

UINT16 ReadEEPROM_Word_NoZone(UINT16 addr)
{
	UINT16 value = 0xFFFF;
	(void)read_word_checked(addr, &value);
	return value;
}

// 主要调这个，加了几句话
UINT8 WriteEEPROM_Word_NoZone(UINT16 addr, UINT16 data)
{
	UINT16 value;
	UINT8 attempt;
	for (attempt = 0; attempt < 2; ++attempt)
	{
		if (!read_word_checked(addr, &value))
			continue;
		if (value == data)
			return 0;
		if (WriteEEPROM_Byte(addr, (UINT8)data) ||
		    WriteEEPROM_Byte(addr + 1, (UINT8)(data >> 8)))
			continue;
		if (read_word_checked(addr, &value) && value == data)
			return 0;
	}
	store_failed = true;
	System_ERROR_UserCallback(ERROR_EEPROM_COM);
	return 1;
}

/*
=================以下进入第二层应用阶段=================
*/
static void load_words(UINT16 count, const UINT16 *addr, UINT16 *dst,
                       const UINT16 *min, const UINT16 *max)
{
	UINT16 i, value;
	for (i = 0; i < count; ++i)
	{
		if (!read_word_checked(addr[i], &value))
			continue;
		if (value >= min[i] && value <= max[i])
			dst[i] = value;
		else
			System_ERROR_UserCallback(ERROR_EEPROM_STORE);
	}
}

void ReadEEPROM_ByteData_StartUp(void)
{
	UINT16 i, value;
	INT16 offset;
	const struct PRT_E2ROM_PARAS pmin = E2P_PROTECT_MIN_PRT;
	const struct PRT_E2ROM_PARAS pmax = E2P_PROTECT_MAX_PRT;
	const struct PRT_E2ROM_PARAS paddr = E2P_ADDR_E2POS_PROTECT;
	const struct OTHER_ELEMENT omin = OtherElement_min;
	const struct OTHER_ELEMENT omax = OtherElement_max;
	const struct OTHER_ELEMENT oaddr = E2P_ADDR_E2POS_OTHER_ELEMENT1;
	const struct HEAT_COOL_ELEMENT hmin = HeatCoolElement_Min;
	const struct HEAT_COOL_ELEMENT hmax = HeatCoolElement_Max;
	const struct HEAT_COOL_ELEMENT haddr = E2P_ADDR_E2POS_HEAT_COOL;

	load_words(E2P_PARA_NUM_PROTECT, &paddr.u16VcellOvp_First,
	           &PRT_E2ROMParas.u16VcellOvp_First, &pmin.u16VcellOvp_First, &pmax.u16VcellOvp_First);
	load_words(E2P_PARA_NUM_OTHER_ELEMENT1, &oaddr.u16Balance_OpenVoltage,
	           &OtherElement.u16Balance_OpenVoltage, &omin.u16Balance_OpenVoltage, &omax.u16Balance_OpenVoltage);
	load_words(E2P_PARA_NUM_HEAT_COOL, &haddr.u16Heat_OpenTemp,
	           &Heat_Cool_Element.u16Heat_OpenTemp, &hmin.u16Heat_OpenTemp, &hmax.u16Heat_OpenTemp);

	for (i = 0; i < E2P_PARA_NUM_CALIB_K; ++i)
	{
		if (read_word_checked(E2P_ADDR_START_CALIB_K + 2u * i, &value))
		{
			if (value >= SYSKMIN && value <= SYSKMAX)
				g_u16CalibCoefK[i] = value;
			else
				System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		}
		if (read_word_checked(E2P_ADDR_START_CALIB_B + 2u * i, &value))
		{
			offset = (INT16)value;
			if (offset >= SYSBMIN && offset <= SYSBMAX)
				g_i16CalibCoefB[i] = offset;
			else
				System_ERROR_UserCallback(ERROR_EEPROM_STORE);
		}
	}
	ReadEEPROM_EventRecord_Parameters();
}

// Sci命令的数据
void EEPROM_ResetData_AllToDefault(void)
{
	const struct PRT_E2ROM_PARAS PrtE2PARAS_Default = E2P_PROTECT_DEFAULT_PRT;
	const struct OTHER_ELEMENT OtherElement_Default = OtherElement_default;
	const struct HEAT_COOL_ELEMENT HeatCoolEle_Default = HeatCoolElement_Default;
	UINT8 i;

	for (i = 0; i < KB_NUM; ++i)
	{
		g_u16CalibCoefK[i] = SYSKDEFAULT;
		g_i16CalibCoefB[i] = SYSBDEFAULT;
	}
	u8E2P_KB_WriteFlag = KB_NUM;
	u8E2P_KB_WritePos = 0;

	// Protect
	for (i = 0; i < E2P_PARA_NUM_PROTECT; ++i)
	{
		*(&PRT_E2ROMParas.u16VcellOvp_First + i) = *(&PrtE2PARAS_Default.u16VcellOvp_First + i);
	}
	u32E2P_Pro_VolCur_WriteFlag = E2P_PARA_ALL_VOLCUR_PROTECT;
	u32E2P_Pro_Temp_WriteFlag = E2P_PARA_ALL_TEM_PROTECT;
	u32E2P_Pro_Other_WriteFlag = E2P_PARA_ALL_OTHER_PROTECT;

	// Other_CanAdd_element
	for (i = 0; i < E2P_PARA_NUM_OTHER_ELEMENT1; ++i)
	{
		*(&OtherElement.u16Balance_OpenVoltage + i) = *(&OtherElement_Default.u16Balance_OpenVoltage + i);
	}
	u32E2P_OtherElement1_WriteFlag = E2P_PARA_ALL_OTHER_ELEMENT1;

	// HeatCool_element
	for (i = 0; i < E2P_PARA_NUM_HEAT_COOL; ++i)
	{
		*(&Heat_Cool_Element.u16Heat_OpenTemp + i) = *(&HeatCoolEle_Default.u16Heat_OpenTemp + i);
	}
	u32E2P_HeatCool_WriteFlag = E2P_PARA_ALL_HEAT_COOL_ELE;
}

// 历史保护记录reset
void EEPROM_ResetData_OtherToDefault(void)
{
	EEPROM_ResetData_AFE_ParametersToDefault();
	EEPROM_ResetData_EventRecord_ToDefault();

	SystemMonitorResetData_EEPROM(); // 系统功能选取标志位存储
}

// Sci命令表中，因为STM8的缘故，决定全部从通讯中移出来写
static void write_pending(UINT32 *flags, UINT8 count,
                          const UINT16 *addr, const UINT16 *data)
{
	UINT8 i;
	for (i = 0; i < count; ++i)
	{
		UINT32 mask = (UINT32)1u << i;
		if (*flags & mask)
		{
			if (!WriteEEPROM_Word_NoZone(addr[i], data[i]))
				*flags &= ~mask;
			return;
		}
	}
}

static bool params_pending(void)
{
	return u8E2P_KB_WriteFlag || u32E2P_Pro_VolCur_WriteFlag ||
	       u32E2P_Pro_Temp_WriteFlag || u32E2P_Pro_Other_WriteFlag ||
	       u32E2P_OtherElement1_WriteFlag || u32E2P_HeatCool_WriteFlag;
}

static void clear_param_pending(void)
{
	u8E2P_KB_WriteFlag = 0;
	u32E2P_Pro_VolCur_WriteFlag = 0;
	u32E2P_Pro_Temp_WriteFlag = 0;
	u32E2P_Pro_Other_WriteFlag = 0;
	u32E2P_OtherElement1_WriteFlag = 0;
	u32E2P_HeatCool_WriteFlag = 0;
}

void WriteEEPROM_ByteData_Circle(void)
{
	const struct PRT_E2ROM_PARAS pa = E2P_ADDR_E2POS_PROTECT;
	const struct OTHER_ELEMENT oa = E2P_ADDR_E2POS_OTHER_ELEMENT1;
	const struct HEAT_COOL_ELEMENT ha = E2P_ADDR_E2POS_HEAT_COOL;
	UINT8 i;

	if (u8E2P_KB_WriteFlag)
	{
		i = u8E2P_KB_WritePos;
		if (i >= KB_NUM)
		{
			u8E2P_KB_WriteFlag = 0;
			System_ERROR_UserCallback(ERROR_EEPROM_STORE);
			return;
		}
		if (!WriteEEPROM_Word_NoZone(E2P_ADDR_START_CALIB_K + 2u * i, g_u16CalibCoefK[i]) &&
		    !WriteEEPROM_Word_NoZone(E2P_ADDR_START_CALIB_B + 2u * i, (UINT16)g_i16CalibCoefB[i]))
		{
			++u8E2P_KB_WritePos;
			--u8E2P_KB_WriteFlag;
		}
	}
	else if (u32E2P_Pro_VolCur_WriteFlag)
		write_pending(&u32E2P_Pro_VolCur_WriteFlag, E2P_PARA_NUM_VOLCUR_PROTECT,
		              &pa.u16VcellOvp_First, &PRT_E2ROMParas.u16VcellOvp_First);
	else if (u32E2P_Pro_Temp_WriteFlag)
		write_pending(&u32E2P_Pro_Temp_WriteFlag, E2P_PARA_NUM_TEMP_PROTECT,
		              &pa.u16TChgOTp_First, &PRT_E2ROMParas.u16TChgOTp_First);
	else if (u32E2P_Pro_Other_WriteFlag)
		write_pending(&u32E2P_Pro_Other_WriteFlag, E2P_PARA_NUM_OTHER_PROTECT,
		              &pa.u16VdeltaOvp_First, &PRT_E2ROMParas.u16VdeltaOvp_First);
	else if (u32E2P_OtherElement1_WriteFlag)
		write_pending(&u32E2P_OtherElement1_WriteFlag, E2P_PARA_NUM_OTHER_ELEMENT1,
		              &oa.u16Balance_OpenVoltage, &OtherElement.u16Balance_OpenVoltage);
	else if (u32E2P_HeatCool_WriteFlag)
		write_pending(&u32E2P_HeatCool_WriteFlag, E2P_PARA_NUM_HEAT_COOL,
		              &ha.u16Heat_OpenTemp, &Heat_Cool_Element.u16Heat_OpenTemp);
	else if (gu8_Reset_EventRecord)
	{
		i = 100u - gu8_Reset_EventRecord;
		if (!WriteEEPROM_Word_NoZone(E2P_ADDR_START_EVENT_RECORD + 2u * i, 0) &&
		    (gu8_Reset_EventRecord != 1u || !WriteEEPROM_Word_NoZone(E2P_ADDR_E2POS_EVENT_POINT, 0)))
			--gu8_Reset_EventRecord;
	}
}

void InitE2PROM_i2c(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	// PB3_I2C_SCL_eeprom，PB5_I2C_SDA_eeprom
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
	// GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);	//PB3为JTAG口

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10 | GPIO_Pin_11;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_10 | GPIO_Pin_11); // 输出高

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_13;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_13); // 输出高
}

void InitE2PROM(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	// PB3_I2C_SCL_eeprom，PB5_I2C_SDA_eeprom
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
	// GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);	//PB3为JTAG口

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10 | GPIO_Pin_11;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_10 | GPIO_Pin_11); // 输出高

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_13;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_13); // 输出高

	__delay_ms(100);

	InitData_E2prom();
}

void InitData_E2prom(void)
{
	UINT16 marker;
	UINT16 attempts;
	store_failed = false;
	EEPROM_ResetData_AllToDefault();
	if (!read_word_checked(EEPROM_ADDR_PASS, &marker))
	{
		clear_param_pending();
		AFE3520_UpdateSenseResScaleSafe();
		return;
	}
	if (marker == EEPROM_VALUE_BEGIN_FLAG)
	{
		clear_param_pending();
		ReadEEPROM_ByteData_StartUp();
		AFE3520_UpdateSenseResScaleSafe();
		return;
	}

	/* Keep the old product/version marker policy, but never reset-loop on I/O failure. */
	for (attempts = 0; attempts < 256u && params_pending() && !store_failed; ++attempts)
		WriteEEPROM_ByteData_Circle();

	if (!params_pending() && !store_failed)
	{
		EEPROM_ResetData_OtherToDefault();
		WriteProID_Default();
		soc_factory_param_init_first();
		if (!store_failed && !WriteEEPROM_Word_NoZone(EEPROM_ADDR_PASS, EEPROM_VALUE_BEGIN_FLAG))
			MCU_RESET();
	}
	clear_param_pending();
	System_ERROR_UserCallback(ERROR_EEPROM_STORE);
	AFE3520_UpdateSenseResScaleSafe();
}

void App_E2promDeal(void)
{
	if (g_st_SysTimeFlag.bits.b1Sys100msFlag && (params_pending() || gu8_Reset_EventRecord))
		WriteEEPROM_ByteData_Circle();
}
