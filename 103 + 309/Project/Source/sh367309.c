#include "main.h"

/* SH367309 bus, configuration, sampling and control. */
AFEDATA Registers_AFE1;
struct SH367309_Read SH367309_Read_AFE1;

#define LENGTH_TBLTEMP_AFE_10K ((UINT16)56)
static const UINT16 iSheldTemp_10K_AFE[LENGTH_TBLTEMP_AFE_10K] = {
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

// 这个code是啥
// const UINT8 code CRC8Table[]=
static const UINT8 CRC8Table[] = { // 120424-1			CRC Table
	0x00, 0x07, 0x0E, 0x09, 0x1C, 0x1B, 0x12, 0x15, 0x38, 0x3F, 0x36, 0x31, 0x24, 0x23, 0x2A, 0x2D,
	0x70, 0x77, 0x7E, 0x79, 0x6C, 0x6B, 0x62, 0x65, 0x48, 0x4F, 0x46, 0x41, 0x54, 0x53, 0x5A, 0x5D,
	0xE0, 0xE7, 0xEE, 0xE9, 0xFC, 0xFB, 0xF2, 0xF5, 0xD8, 0xDF, 0xD6, 0xD1, 0xC4, 0xC3, 0xCA, 0xCD,
	0x90, 0x97, 0x9E, 0x99, 0x8C, 0x8B, 0x82, 0x85, 0xA8, 0xAF, 0xA6, 0xA1, 0xB4, 0xB3, 0xBA, 0xBD,
	0xC7, 0xC0, 0xC9, 0xCE, 0xDB, 0xDC, 0xD5, 0xD2, 0xFF, 0xF8, 0xF1, 0xF6, 0xE3, 0xE4, 0xED, 0xEA,
	0xB7, 0xB0, 0xB9, 0xBE, 0xAB, 0xAC, 0xA5, 0xA2, 0x8F, 0x88, 0x81, 0x86, 0x93, 0x94, 0x9D, 0x9A,
	0x27, 0x20, 0x29, 0x2E, 0x3B, 0x3C, 0x35, 0x32, 0x1F, 0x18, 0x11, 0x16, 0x03, 0x04, 0x0D, 0x0A,
	0x57, 0x50, 0x59, 0x5E, 0x4B, 0x4C, 0x45, 0x42, 0x6F, 0x68, 0x61, 0x66, 0x73, 0x74, 0x7D, 0x7A,
	0x89, 0x8E, 0x87, 0x80, 0x95, 0x92, 0x9B, 0x9C, 0xB1, 0xB6, 0xBF, 0xB8, 0xAD, 0xAA, 0xA3, 0xA4,
	0xF9, 0xFE, 0xF7, 0xF0, 0xE5, 0xE2, 0xEB, 0xEC, 0xC1, 0xC6, 0xCF, 0xC8, 0xDD, 0xDA, 0xD3, 0xD4,
	0x69, 0x6E, 0x67, 0x60, 0x75, 0x72, 0x7B, 0x7C, 0x51, 0x56, 0x5F, 0x58, 0x4D, 0x4A, 0x43, 0x44,
	0x19, 0x1E, 0x17, 0x10, 0x05, 0x02, 0x0B, 0x0C, 0x21, 0x26, 0x2F, 0x28, 0x3D, 0x3A, 0x33, 0x34,
	0x4E, 0x49, 0x40, 0x47, 0x52, 0x55, 0x5C, 0x5B, 0x76, 0x71, 0x78, 0x7F, 0x6A, 0x6D, 0x64, 0x63,
	0x3E, 0x39, 0x30, 0x37, 0x22, 0x25, 0x2C, 0x2B, 0x06, 0x01, 0x08, 0x0F, 0x1A, 0x1D, 0x14, 0x13,
	0xAE, 0xA9, 0xA0, 0xA7, 0xB2, 0xB5, 0xBC, 0xBB, 0x96, 0x91, 0x98, 0x9F, 0x8A, 0x8D, 0x84, 0x83,
	0xDE, 0xD9, 0xD0, 0xD7, 0xC2, 0xC5, 0xCC, 0xCB, 0xE6, 0xE1, 0xE8, 0xEF, 0xFA, 0xFD, 0xF4, 0xF3};

/*******************************************************************************
Function: Delay4us()
Description:
Input:
Output:
Others:
*******************************************************************************/
static void Delay4us(void)
{
	/* 空循环延时会被 O2 删除，软件 I2C 必须使用真实的硬件定时。 */
	__delay_us(4U);
}

#ifdef _TWI_COM
/*******************************************************************************
Function: CRC8cal()
Description:  calculate CRC
Input: 	      *p--data to calculate
		  Length--data length
Output: crc8
********************************************************************************/
static UINT8 CRC8cal(UINT8 *p, UINT8 Length)
{ // look-up table calculte CRC
	UINT8 crc8 = 0;

	for (; Length > 0; Length--)
	{
		crc8 = CRC8Table[crc8 ^ *p];
		p++;
	}

	return (crc8);
}

static void TwiStart(void)
{
	TWI_DAT_HIGH;
	TWI_CLK_HIGH;
	TWI_DAT_OUT;
	TWI_CLK_OUT;
	TWI_DAT_LOW;
	Delay4us();
	TWI_CLK_LOW;
}

static void TwiReStart(void)
{
	TWI_DAT_HIGH;
	TWI_CLK_HIGH;
	Delay4us();
	TWI_DAT_LOW;
	Delay4us();
	TWI_CLK_LOW;
}

static void TwiStop(void)
{
	TWI_DAT_OUT;
	TWI_DAT_LOW;
	Delay4us();
	TWI_CLK_HIGH;
	Delay4us();
	TWI_DAT_HIGH;
	Delay4us();
	TWI_DAT_IN;
	TWI_CLK_IN;
}

/*******************************************************************************
Function:TwiChkClkRelease()
Description: check clk release
Input:
Output:
********************************************************************************/
static UINT8 TwiChkClkRelease(void)
{
	UINT16 TimeoutCnt = 1000; // If Clock is not released within 4ms, is considered overtime
	UINT8 result = 0;

	TWI_CLK_IN;

	while (TimeoutCnt--)
	{
		Feed_IWatchDog;
		Delay4us();
		if (TWI_RD_CLK)
		{
			result = 1;
			break;
		}
	}

	TWI_CLK_HIGH;
	TWI_CLK_OUT;

	return result;
}

/*******************************************************************************
Function: TwiSendData()
Description: i2c send data(one byte)
Input: 		Data: data to send
			ClkFlg: 1 means need to check clk release
Output:	RdData: the data received
********************************************************************************/
static UINT8 TwiSendData(UINT8 Data, UINT8 ClkFlg)
{
	UINT8 i;
	UINT8 result = 0;

	// 1. After sending the Start signal, there is no need to detect Clock is released, And sending the first bit
	if (Data & 0x80)
	{
		TWI_DAT_HIGH;
	}
	else
	{
		TWI_DAT_LOW;
	}

	if (ClkFlg == 1)
	{
		Delay4us();
		if (TwiChkClkRelease())
		{
			TWI_CLK_LOW;
		}
		else
		{
			return result;
		}
	}
	else
	{
		Delay4us();
		TWI_CLK_HIGH;
		Delay4us();
		TWI_CLK_LOW;
	}

	// 2. Send the remaining seven bit
	Data = Data << 1;
	for (i = 0; i < 7; i++)
	{
		if (Data & 0x80)
		{
			TWI_DAT_HIGH;
		}
		else
		{
			TWI_DAT_LOW;
		}
		Data = Data << 1;
		Delay4us();
		TWI_CLK_HIGH;
		Delay4us();
		TWI_CLK_LOW;
	}
	TWI_DAT_IN;
	Delay4us();

	for (i = 0; i < 10; i++)
	{
		if (TWI_RD_DAT == 0)
		{
			result = 1;
			break;
		}
	}
	TWI_CLK_HIGH;

	Delay4us();
	TWI_DAT_LOW;
	TWI_DAT_OUT;
	TWI_CLK_LOW;
	Delay4us();

	return result;
}

/*******************************************************************************
Function: TwiGetData()
Description: i2c get data(one byte)
Input: 		AckFlg: 0 means no need to send ack
Output:	RdData: the data received
********************************************************************************/
static UINT8 TwiGetData(UINT8 AckFlg)
{
	UINT8 i, RdData = 0;

	TWI_DAT_IN;
	Delay4us();

	for (i = 0; i < 8; i++)
	{
		TWI_CLK_HIGH;
		Delay4us();
		if (TWI_RD_DAT)
		{
			RdData |= (1 << (7 - i));
		}
		TWI_CLK_LOW;
		Delay4us();
	}

	TWI_DAT_OUT;
	if (AckFlg)
	{
		TWI_DAT_LOW;
	}
	else
	{
		TWI_DAT_HIGH;
	}
	TWI_CLK_HIGH;
	Delay4us();
	TWI_CLK_LOW;
	Delay4us();

	return RdData;
}

/*******************************************************************************
Function: TwiWrite()
Description:  write multi bytes
Input: SlaveID--Slave Address
		  WrAddr--register addr
		  Length--write data length
		  *WrBuf--data buffer
Output: result:1--OK
			   0--Error
********************************************************************************/
static UINT8 TwiWrite(UINT8 SlaveID, UINT16 WrAddr, UINT8 Length, UINT8 *WrBuf)
{
	UINT8 i;
	UINT8 TempBuf[4];
	UINT8 result = 0;

	TempBuf[0] = SlaveID;
	TempBuf[1] = (UINT8)WrAddr;
	TempBuf[2] = *WrBuf;
	TempBuf[3] = CRC8cal(TempBuf, 3);

	if (Length > 0)
	{
		TwiStart();

		if (!TwiSendData(SlaveID, 1))
		{ // Send Slave ID
			goto WrErr;
		}

		if (TwiSendData(WrAddr, 0))
		{ // Send Write Address(Low 8bit)
			result = 1;
			for (i = 0; i < Length; i++)
			{
				if (TwiSendData(*WrBuf, 0))
				{ // Send Write Data
					WrBuf++;
				}
				else
				{
					result = 0;
					break;
				}
			}
			if (!TwiSendData(TempBuf[3], 0))
			{ // write CRC
				result = 0;
			}
		}
	WrErr:
		TwiStop();
	}

	return result;
}

/*******************************************************************************
Function: TwiRead()
Description:  read multi bytes
Input: SlaveID--Slave Address
		  RdAddr--register addr
		  Length--read data length
		  *RdBuf--data buffer
Output: result:1--OK
			   0--Error
Others:
********************************************************************************/
static UINT8 TwiRead(UINT8 SlaveID, UINT16 RdAddr, UINT8 Length, UINT8 *RdBuf)
{
	UINT8 i;
	UINT8 result = 0;
	UINT8 TempBuf[46];
	UINT8 RdCrc = 0;

	TempBuf[0] = SlaveID;
	TempBuf[1] = (UINT8)RdAddr;
	TempBuf[2] = Length;
	TempBuf[3] = SlaveID | 0x01;

	if (Length > 0)
	{
		TwiStart();

		if (!TwiSendData(SlaveID, 1))
		{ // Send Slave ID
			goto RdErr;
		}

		if (!TwiSendData(RdAddr, 0))
		{ // Send Read Address(Low 8bit)
			goto RdErr;
		}

		if (!TwiSendData(Length, 0))
		{
			goto RdErr;
		}

		TwiReStart();

		if (TwiSendData(SlaveID | 0x1, 0))
		{ // Send Slave ID
			result = 1;
			for (i = 0; i < Length + 1; i++)
			{
				if (i == Length)
				{
					RdCrc = TwiGetData(0); // Get Data
				}
				else
				{
					TempBuf[4 + i] = TwiGetData(1); // Get Data
				}
			}

			if (RdCrc != CRC8cal(TempBuf, 4 + Length))
			{
				result = 0;
			}
			else
			{
				for (i = 0; i < Length; i++)
				{
					*RdBuf = TempBuf[4 + i];
					RdBuf++;
// 下面的问题在于，如果传进来的数值不是16位，是8位，又有问题。
// 还是外部自己写一个大小端转换函数自己看情况是否处理
				}
			}
		}

	RdErr:
		TwiStop();
	}

	return result;
}

#endif

// RAM类型寄存器，用这个函数写，大于0x40的类型
// Output: result:1--OK，0--Error
// 这个返回值就不改了，和目前体系相反，别的函数返回来就行
UINT8 MTPWrite(UINT8 WrAddr, UINT8 Length, UINT8 *WrBuf)
{
	UINT8 result = 0U;
	UINT8 i;
	Feed_IWatchDog;

	for (i = 0; i < Length; i++)
	{
		result = TwiWrite(AFE_ID, WrAddr, 1, WrBuf);
		if (!result)
		{
			Delay1ms(1);
			result = TwiWrite(AFE_ID, WrAddr, 1, WrBuf);
			if (!result)
			{
				break;
			}
		}
		WrAddr++;
		WrBuf++;
		Delay1ms(1);
	}

	if (!result)
	{
		System_ERROR_UserCallback(ERROR_AFE1);
	}

	return result;
}

// 0x00----0x19，写EEPROM寄存器用这个函数
// Output: result:1--OK，0--Error
// 这个返回值就不改了，和目前体系相反，别的函数返回来就行
UINT8 MTPWriteROM(UINT8 WrAddr, UINT8 Length, UINT8 *WrBuf)
{
	UINT8 result = 0U;
	UINT8 i;

	for (i = 0; i < Length; i++)
	{
		Feed_IWatchDog;
		result = TwiWrite(AFE_ID, WrAddr, 1, WrBuf);
		if (!result)
		{
			Delay1ms(40);
			result = TwiWrite(AFE_ID, WrAddr, 1, WrBuf);
			if (!result)
			{
				break;
			}
		}
		WrAddr++;
		WrBuf++;
		Delay1ms(40);
	}

	if (!result)
	{
		System_ERROR_UserCallback(ERROR_AFE1);
	}

	return result;
}

// Output: result:1--OK，0--Error
// 这个返回值就不改了，和目前体系相反，别的函数返回来就行
UINT8 MTPRead(UINT8 RdAddr, UINT8 Length, UINT8 *RdBuf)
{
	UINT8 result = 1;

	Feed_IWatchDog;

	/*
	if(System_ErrFlag.u8ErrFlag_Com_AFE1) {
		result = 0;
	}
	else {
		result = TwiRead(AFE_ID, RdAddr, Length, RdBuf);
		if(!result) {
			result = TwiRead(AFE_ID, RdAddr, Length, RdBuf);
		}
	}
	*/

	result = TwiRead(AFE_ID, RdAddr, Length, RdBuf);
	if (!result)
	{
		result = TwiRead(AFE_ID, RdAddr, Length, RdBuf);
	}

	if (!result)
	{
		System_ERROR_UserCallback(ERROR_AFE1);
	}
	return result;
}

// 0为sleep模式，1为idle模式
void InitAFE1_Sleep(UINT8 mode)
{
	GPIO_InitTypeDef GPIO_InitStructure;

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_8 | GPIO_Pin_9); // 输出高

	AFE_IsReady();
	// 因为已经初始化过了，休眠的时候调用，不需要再次初始化参数
	// 这玩意会复位模拟前端，导致MOS开关打开关闭反复
	// SH367309_UpdataAfeConfig();

	if (mode)
	{
		SH367309_Enable_AFE_Wdt_Cadc_Drivers();
	}
}

void initAFE1_IIC(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_2MHz;
	GPIO_Init(GPIOB, &GPIO_InitStructure);
	GPIO_SetBits(GPIOB, GPIO_Pin_8 | GPIO_Pin_9); // 输出高
}

/*******************************************************************************
Function:InitAFE()
Description:  check SH367309 is ready, and initialization MTP Buffer
Input:	NULL
Output: NULL
Others:
*******************************************************************************/
void InitAFE1(void)
{
	initAFE1_IIC();
	close_ctlc();

	AFE_Reset();
    AFE_PARAM_WRITE_Flag = 1;
    if (AFE_IsReady() || !SH367309_UpdataAfeConfig()) {
        SH367309_DriverMos_Ctrl(GPIO_CHG, 0U);
        SH367309_DriverMos_Ctrl(GPIO_DSG, 0U);
        open_ctlc();
        return;
    }

	/*
	 * Boot-zero calibration is self-gated by its status. It runs once after
	 * every MCU reset (including deep-sleep reset) and returns immediately on
	 * later AFE recovery/re-init within the same boot.
	 */
	AfeCurrent_StartupZeroCal();

	open_ctlc();
    /* Protection_Update opens the requested MOS after a valid sample. */
}

UINT8 AFE_ReadSample(void)
{
	UINT8 i, result = 0;
	UINT32 u32temp = 0;

	// if(sys_time.enbale_afe_err_test)
	// 	return 1;

	if (MTPRead(MTP_TEMP1, sizeof(Registers_AFE1), (UINT8 *)&Registers_AFE1))
	{ // demo代码返回1为OK，
        if (SeriesNum < 5U || SeriesNum > 16U || !SH367309_Reg_Store.TR_ResRef ||
            U16_SwapEndian(Registers_AFE1.Temp1) > 32768U ||
            U16_SwapEndian(Registers_AFE1.Temp2) > 32768U) return 1U;
		for (i = 0; i < SeriesNum; i++)
		{
			SH367309_Read_AFE1.u16VCell[i] = ((UINT32)U16_SwapEndian(Registers_AFE1.Cell[i]) * 5 >> 5); ////Vcell*5/32
		}

		u32temp = ((UINT32)SH367309_Reg_Store.TR_ResRef * U16_SwapEndian(Registers_AFE1.Temp1)) / (32769 - U16_SwapEndian(Registers_AFE1.Temp1));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[0] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);
		u32temp = ((UINT32)SH367309_Reg_Store.TR_ResRef * U16_SwapEndian(Registers_AFE1.Temp2)) / (32769 - U16_SwapEndian(Registers_AFE1.Temp2));
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[1] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);
		u32temp = U16_SwapEndian(Registers_AFE1.Temp3);
        if (u32temp > 32768U) u32temp = 32768U;
        u32temp = ((UINT32)SH367309_Reg_Store.TR_ResRef * u32temp) / (32769U - u32temp);
		UPDNLMT16(u32temp, 65535, 0);
		SH367309_Read_AFE1.u16TempBat[2] = GetEndValue(iSheldTemp_10K_AFE, (UINT16)LENGTH_TBLTEMP_AFE_10K, u32temp);

		// 电流要不要加滤波1s除以4，demo是这样的，现在先观察一下
		// SH367309_Read_AFE1.i16Current = (UINT16)((UINT32)U16_SwapEndian(Registers_AFE1.Cadc)*200/(21470*RSENSE));		//TODO
		SH367309_Read_AFE1.u16Current = U16_SwapEndian(Registers_AFE1.Cadc);
	}
	else
	{
		result = 1;
	}
	return result;
}

SH367309_REG_STORE SH367309_Reg_Store;


//-40到100的数值
static const UINT16 iSheldTemp_10K_NTC[141] = {20375, 19204, 18115, 17100, 16152, 15266, 14437, 13661, 12934, 12251,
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
static UINT8 ucMTPBuffer[26] = {
	BYTE_00H_SCONF1, BYTE_01H_SCONF2, BYTE_02H_OVT_LDRT_OVH, BYTE_03H_OVL, BYTE_04H_UVT_OVRH,
	BYTE_05H_OVRL, BYTE_06H_UV, BYTE_07H_UVR, BYTE_08H_BALV, BYTE_09H_PREV,
	BYTE_0AH_L0V, BYTE_0BH_PFV, BYTE_0CH_OCD1V_OCD1T, BYTE_0DH_OCD2V_OCD2T, BYTE_0EH_SCV_SCT,
	BYTE_0FH_OCCV_OCCT, BYTE_10H_MOST_OCRT_PFT, BYTE_11H_OTC, BYTE_12H_OTCR, BYTE_13H_UTC,
	BYTE_14H_UTCR, BYTE_15H_OTD, BYTE_16H_OTDR, BYTE_17H_UTD, BYTE_18H_UTDR,
	BYTE_19H_TR};

void AFE_Reset(void)
{
	UINT8 WrBuf[2];

	WrBuf[0] = 0xC0;
	WrBuf[1] = 0xA5;

	/*
	if(!System_ErrFlag.u8ErrFlag_Com_AFE1) {
		if(!MTPWrite(AFE_ID, 0xEA, 1, WrBuf)) {              //0xEA, 0xC0?A CRC
			MTPWrite(AFE_ID, 0xEA, 1, WrBuf);
		}
		//MTPWrite(0xEA, 1, WrBuf);
	}
	*/

	if (!MTPWrite(0xEA, 1, WrBuf))
	{ // 0xEA, 0xC0?A CRC
		MTPWrite(0xEA, 1, WrBuf);
	}
}

// 进入休眠模式
void AFE_Sleep(void)
{
	SH367309_Reg_Store.REG_MTP_CONF.bits.SLEEP = 1;
	MTPWrite(MTP_CONF, 1, &SH367309_Reg_Store.REG_MTP_CONF.all);
}

// 1，出问题，同时上报系统AFE错误
// 0，没问题
UINT8 AFE_IsReady(void)
{
	UINT8 TempCnt = 0, result = 0;
	UINT8 TempVar;

	while (1)
	{
		Feed_IWatchDog;

		TempVar = 0;
		if (MTPRead(MTP_BFLAG2, 1, &TempVar))
		{ // 读取BLFG2，查看VADC是否转换完成
			if ((TempVar & 0x10) == 0x10)
			{
				break;
			}
		}

		Delay1ms(20);
		if (++TempCnt >= 50)
		{
			// System_ERROR_UserCallback(ERROR_AFE1);
			result = 1;
			break;
		}
	}

	if (result == 0U)
	{
		System_ERROR_UserCallback(ERROR_REMOVE_AFE1);
	}
	return result;
}

/*******************************************************************************
Function:EnableAFEWdtCadc()
Description:使能CHG&DSG&PCHG输出，且使能WDT和CADC模块
Input:
Output:
Others:
*******************************************************************************/
void SH367309_Enable_AFE_Wdt_Cadc_Drivers(void)
{
	// ucMTP_CONF |= 0x04;						//开启看门狗，不开看门狗行不行
	// 结论，可以不开启。看门狗溢出，操作是
	// 1，关闭充放电MOS和预充MOS
	// 2，清除均衡
	// 两者对于目前使用情况意义不大，休眠带电不允许开，MCU控驱动没意义
	// 30x是需要开的，因为是自己的保护体系，这个309用的是他自己的体系，所以就算出问题
	// 看门狗不关，他自己的保护体系判断是否关MOS，风险也不大。
	SH367309_Reg_Store.REG_MTP_CONF.bits.CADCON = 1; // 开启CADC
	SH367309_Reg_Store.REG_MTP_CONF.bits.CHGMOS = 1; // 充电MOS由AFE硬件控制
	SH367309_Reg_Store.REG_MTP_CONF.bits.DSGMOS = 1; // 放电MOS由AFE硬件控制
	MTPWrite(MTP_CONF, 1, &SH367309_Reg_Store.REG_MTP_CONF.all);
}

UINT8 SH367309_SetMosState(UINT8 charge, UINT8 discharge)
{
    MTP_REG_CONF next = SH367309_Reg_Store.REG_MTP_CONF;
    next.bits.CADCON = 1U;
    next.bits.CHGMOS = charge != 0U;
    next.bits.DSGMOS = discharge != 0U;
    if (next.all == SH367309_Reg_Store.REG_MTP_CONF.all) return 1U;
    if (!MTPWrite(MTP_CONF, 1U, &next.all)) return 0U;
    SH367309_Reg_Store.REG_MTP_CONF = next;
    return 1U;
}

void SH367309_DriverMos_Ctrl(GPIO_Type Type, UINT8 OnOFF)
{
    MTP_REG_CONF next = SH367309_Reg_Store.REG_MTP_CONF;
    switch (Type) {
    case GPIO_PreCHG: next.bits.PCHMOS = OnOFF != 0U; break;
    case GPIO_CHG: next.bits.CHGMOS = OnOFF != 0U; break;
    case GPIO_DSG: next.bits.DSGMOS = OnOFF != 0U; break;
    default: return;
    }
    if (MTPWrite(MTP_CONF, 1U, &next.all))
        SH367309_Reg_Store.REG_MTP_CONF = next;
}

static void SH367309_RecordFaultOnActive(UINT8 *latched, UINT8 active, enum FaultFlag fault)
{
	if (active)
	{
		if (*latched == 0U)
		{
			FaultWarnRecord2(fault);
			*latched = 1U;
		}
	}
	else
	{
		*latched = 0U;
	}
}

static void Fault_ChangeToMCU(void)
{
	static UINT8 su8_CellOvp_Flag = 0;
	static UINT8 su8_CellUvp_Flag = 0;
	static UINT8 su8_IdischgOcp1_Flag = 0;
	static UINT8 su8_IchgOcp_Flag = 0;
	static UINT8 su8_CellChgUtp_Flag = 0;
	static UINT8 su8_CellChgOtp_Flag = 0;
	static UINT8 su8_CellDsgUtp_Flag = 0;
	static UINT8 su8_CellDsgOtp_Flag = 0;

	g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp = SH367309_Reg_Store.REG_BSTATUS1.bits.OV;
	g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp = SH367309_Reg_Store.REG_BSTATUS1.bits.UV;
	g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp = SH367309_Reg_Store.REG_BSTATUS1.bits.OCD1 || SH367309_Reg_Store.REG_BSTATUS1.bits.OCD2;
	g_stCellInfoReport.unMdlFault_Third.bits.b1IchgOcp = SH367309_Reg_Store.REG_BSTATUS1.bits.OCC;
	g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgUtp = SH367309_Reg_Store.REG_BSTATUS2.bits.UTC;
	g_stCellInfoReport.unMdlFault_Third.bits.b1CellChgOtp = SH367309_Reg_Store.REG_BSTATUS2.bits.OTC;
	g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgUtp = SH367309_Reg_Store.REG_BSTATUS2.bits.UTD;
	g_stCellInfoReport.unMdlFault_Third.bits.b1CellDischgOtp = SH367309_Reg_Store.REG_BSTATUS2.bits.OTD;
	if (SH367309_Reg_Store.REG_BSTATUS1.bits.SC)
		System_ErrFlag.u8ErrFlag_CBC_DSG = 1;
	else
		System_ErrFlag.u8ErrFlag_CBC_DSG = 0;

	SH367309_RecordFaultOnActive(&su8_CellOvp_Flag, SH367309_Reg_Store.REG_BSTATUS1.bits.OV, CellOvp_Third);
	switch (su8_CellUvp_Flag)
	{
	case 0:
		if (SH367309_Reg_Store.REG_BSTATUS1.bits.UV)
		{
			FaultWarnRecord2(CellUvp_Third);
			su8_CellUvp_Flag = 1;
		}
		break;
	case 1:
		if (!SH367309_Reg_Store.REG_BSTATUS1.bits.UV)
		{
			su8_CellUvp_Flag = 0;
		}
		break;
	default:
		break;
	}

	SH367309_RecordFaultOnActive(&su8_IdischgOcp1_Flag,
								 SH367309_Reg_Store.REG_BSTATUS1.bits.OCD1 || SH367309_Reg_Store.REG_BSTATUS1.bits.OCD2,
								 IdischgOcp_Third);

	// switch (su8_IdischgOcp2_Flag)
	// {
	// case 0:
	// 	if (g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp)
	// 	{
	// 		FaultWarnRecord2(IdischgOcp_Third);
	// 		su8_IdischgOcp2_Flag = 1;
	// 	}
	// 	break;
	// case 1:
	// 	if (!g_stCellInfoReport.unMdlFault_Third.bits.b1IdischgOcp)
	// 	{
	// 		su8_IdischgOcp2_Flag = 0;
	// 	}
	// 	break;
	// default:
	// 	break;
	// }
	SH367309_RecordFaultOnActive(&su8_IchgOcp_Flag, SH367309_Reg_Store.REG_BSTATUS1.bits.OCC, IchgOcp_Third);
	SH367309_RecordFaultOnActive(&su8_CellChgUtp_Flag, SH367309_Reg_Store.REG_BSTATUS2.bits.UTC, CellChgUTp_Third);
	SH367309_RecordFaultOnActive(&su8_CellChgOtp_Flag, SH367309_Reg_Store.REG_BSTATUS2.bits.OTC, CellChgOTp_Third);
	SH367309_RecordFaultOnActive(&su8_CellDsgUtp_Flag, SH367309_Reg_Store.REG_BSTATUS2.bits.UTD, CellDsgUTp_Third);
	SH367309_RecordFaultOnActive(&su8_CellDsgOtp_Flag, SH367309_Reg_Store.REG_BSTATUS2.bits.OTD, CellDsgOTp_Third);
}

UINT8 App_SH367309_Monitor(void)
{
    UINT8 regs[6];
    if (!MTPRead(MTP_CONF, sizeof(regs), regs)) return 0U;
    SH367309_Reg_Store.REG_MTP_CONF.all = regs[0];
    SH367309_Reg_Store.u8_MTP_BALANCEH = regs[1];
    SH367309_Reg_Store.u8_MTP_BALANCEL = regs[2];
    SH367309_Reg_Store.REG_BSTATUS1.all = regs[3];
    SH367309_Reg_Store.REG_BSTATUS2.all = regs[4];
    SH367309_Reg_Store.REG_BSTATUS3.all = regs[5];
    g_stCellInfoReport.u16BalanceFlag1 = regs[2];
    g_stCellInfoReport.u16BalanceFlag2 = regs[1];
    SystemRuntime_SetMosStatus(SH367309_Reg_Store.REG_BSTATUS3.bits.CHG_FET,
                               SH367309_Reg_Store.REG_BSTATUS3.bits.DSG_FET);
    Fault_ChangeToMCU();
    /* EEPR_WR is AFE status, not an MCU Flash write failure. */
    if (SH367309_Reg_Store.REG_BSTATUS1.bits.PF)
        System_ERROR_UserCallback(ERROR_SPI);
    if (SH367309_Reg_Store.REG_BSTATUS1.bits.WDT)
        System_ERROR_UserCallback(ERROR_UPPER);
    if (SH367309_Reg_Store.REG_BSTATUS3.bits.L0V)
        System_ERROR_UserCallback(ERROR_CLIENT);
    return 1U;
}

int AFE_PARAM_WRITE_Flag = 1;

static const UINT16 s_sh_afe_ocd1v_occv[16] = {20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 160, 180, 200};
static const UINT16 g_u16ShAfeScvTable[16] = {50, 80, 110, 140, 170, 200, 230, 260, 290, 320, 350, 400, 500, 600, 800, 1000};
static const UINT16 s_sh_afe_ovt_uvt[16] = {100, 200, 300, 400, 600, 800, 1000, 2000, 3000, 4000, 6000, 8000, 10000, 20000, 30000, 40000};
static const UINT16 g_u16ShAfeSctTable[16] = {0, 64, 128, 192, 256, 320, 384, 448, 512, 576, 640, 704, 768, 832, 896, 960};
static const UINT16 s_sh_afe_ocd1t[16] = {50, 100, 200, 400, 600, 800, 1000, 2000, 4000, 6000, 8000, 10000, 15000, 20000, 30000, 40000};
static const UINT16 s_sh_afe_occt_ocd2t[16] = {10, 20, 40, 60, 80, 100, 200, 400, 600, 800, 1000, 2000, 4000, 8000, 10000, 20000};

static AFE_ROM_PARAMETERS_TypeDef AFE_ROM_PARAMETERS_Struction = {0};
AFE_Parameters_RS485_Typedef AFE_Parameters_RS485_Struction = AFE_PARAMETERS_RS485_STRUCTION_DEFAULT;



static int Choose_Right_Value(UINT16 cur_Value, const UINT16 *AFE_list)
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

static bool Refresh_Parameters(void)
{
	int i = 0;
	int temp = 0;
	UINT8 TR = 0;
	UINT16 AFE_TEMPERATURE[8] = {0};

	if (MTPRead(0x19, 1, &TR))
	{
		SH367309_Reg_Store.TR_ResRef = 680 + 5 * (TR & 0x7F);
		ucMTPBuffer[25] = TR & 0x7F;
		memcpy((UINT8 *)&AFE_ROM_PARAMETERS_Struction, ucMTPBuffer, 26);
	} else return false;

	g_u32CS_Res_AFE = ((UINT32)OtherElement.u16Sys_CS_Res_Num * 1000) / OtherElement.u16Sys_CS_Res;

	AFE_ROM_PARAMETERS_Struction.m00H_01H.CN = SeriesNum;
	AFE_ROM_PARAMETERS_Struction.m00H_01H.CTLC = 3;
	// todo 待测试均衡
	AFE_ROM_PARAMETERS_Struction.m00H_01H.BAL = 0;
	// temp = (OtherElement.u16Balance_OpenVoltage + 10) / 20;
#ifdef TERNARYLI
	temp = (4180 + 10) / 20;
	if (temp > 0xFF)
	{
		temp = 0xFF;
	}
#elif (defined(LIFEPO))
	temp = (3500 + 10) / 20;
	if (temp > 0xFF)
	{
		temp = 0xFF;
	}
#endif

	AFE_ROM_PARAMETERS_Struction.m08H_09H.BALV = (UINT8)temp;

	AFE_ROM_PARAMETERS_Struction.m02H_03H.OVH = ((AFE_Parameters_RS485_Struction.u16VcellOvp.curValue / 5) >> 8) & 0x3;
	AFE_ROM_PARAMETERS_Struction.m02H_03H.OVL = (AFE_Parameters_RS485_Struction.u16VcellOvp.curValue / 5) & 0x00FF;
	temp = AFE_Parameters_RS485_Struction.u16VcellOvp_Filter.curValue * 10;
	AFE_ROM_PARAMETERS_Struction.m02H_03H.OVT = Choose_Right_Value(temp, s_sh_afe_ovt_uvt);
	AFE_ROM_PARAMETERS_Struction.m04H_05H.OVRH = ((AFE_Parameters_RS485_Struction.u16VcellOvp_Rcv.curValue / 5) >> 8) & 0x3;
	AFE_ROM_PARAMETERS_Struction.m04H_05H.OVRL = (AFE_Parameters_RS485_Struction.u16VcellOvp_Rcv.curValue / 5) & 0x00FF;

	temp = AFE_Parameters_RS485_Struction.u16VcellUvp_Filter.curValue * 10;
	AFE_ROM_PARAMETERS_Struction.m04H_05H.UVT = Choose_Right_Value(temp, s_sh_afe_ovt_uvt);
	AFE_ROM_PARAMETERS_Struction.m06H_07H.UV = (AFE_Parameters_RS485_Struction.u16VcellUvp.curValue / 20) & 0x00FF;
	AFE_ROM_PARAMETERS_Struction.m06H_07H.UVR = (AFE_Parameters_RS485_Struction.u16VcellUvp_Rcv.curValue / 20) & 0x00FF;

	temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Second.curValue * 100 / g_u32CS_Res_AFE;
	AFE_ROM_PARAMETERS_Struction.m0CH_0DH.OCD1V = Choose_Right_Value(temp, s_sh_afe_ocd1v_occv);
	temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Filter_Second.curValue * 10;
	AFE_ROM_PARAMETERS_Struction.m0CH_0DH.OCD1T = Choose_Right_Value(temp, s_sh_afe_ocd1t);

	// temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Second.curValue * 100 / g_u32CS_Res_AFE;
	// AFE_ROM_PARAMETERS_Struction.m0CH_0DH.OCD2V = Choose_Right_Value(temp, s_sh_afe_ocd2v);
	// temp = AFE_Parameters_RS485_Struction.u16IdsgOcp_Filter_Second.curValue * 10;
	// AFE_ROM_PARAMETERS_Struction.m0CH_0DH.OCD2T = Choose_Right_Value(temp, s_sh_afe_occt_ocd2t);

	temp = AFE_Parameters_RS485_Struction.u16IchgOcp_Second.curValue * 100 / g_u32CS_Res_AFE;
	AFE_ROM_PARAMETERS_Struction.m0EH_0FH.OCCV = Choose_Right_Value(temp, s_sh_afe_ocd1v_occv);
	temp = AFE_Parameters_RS485_Struction.u16IchgOcp_Filter_Second.curValue * 10;
	AFE_ROM_PARAMETERS_Struction.m0EH_0FH.OCCT = Choose_Right_Value(temp, s_sh_afe_occt_ocd2t);

	// InitShortCur();
	temp = AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue;
	AFE_ROM_PARAMETERS_Struction.m0EH_0FH.SCT = Choose_Right_Value(temp, g_u16ShAfeSctTable);
	temp = AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue * 1000 / g_u32CS_Res_AFE; // 当前对应多少mv
	AFE_ROM_PARAMETERS_Struction.m0EH_0FH.SCV = Choose_Right_Value(temp, g_u16ShAfeScvTable);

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
		*(((UINT8 *)&AFE_ROM_PARAMETERS_Struction.m11H_19H) + i) = (UINT8)(((UINT32)temp << 9) / ((UINT32)SH367309_Reg_Store.TR_ResRef + temp));
	}
    return true;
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
	UINT16 i;
	AFE_Value_Typedef *param = &AFE_Parameters_RS485_Struction.u16VcellOvp;
	AFE_CopyCurValues(values);
	for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i)
		if (values[i]<param[i].minValue || values[i]>param[i].maxValue) return 0U;
	return StorageFlash_SaveAfeData(values, AFE_PARAMETES_TOTAL_LENGTH);
}

bool SH367309_UpdataAfeConfig(void)
{
    UINT8 current[25], verify[25], i;
    UINT8 *desired = (UINT8 *)&AFE_ROM_PARAMETERS_Struction;
    bool ok = true;
    if (!AFE_PARAM_WRITE_Flag) return true;
    if (!Refresh_Parameters() || !MTPRead(0x00, sizeof(current), current))
        return false;
    if (memcmp(current, desired, sizeof(current)) != 0) {
        /* AFE parameter update may reset the chip; do not open MOS here. */
        SH367309_DriverMos_Ctrl(GPIO_CHG, 0U);
        SH367309_DriverMos_Ctrl(GPIO_DSG, 0U);
        MCUO_AFE_VPRO = 1;
        Delay1ms(20);
        for (i = 0U; i < sizeof(current); ++i) {
            Feed_IWatchDog;
            if (current[i] != desired[i] && !MTPWriteROM(i, 1U, desired + i)) {
                ok = false;
                break;
            }
        }
        MCUO_AFE_VPRO = 0;
        Delay1ms(1);
        if (!ok || !MTPRead(0x00, sizeof(verify), verify) ||
            memcmp(verify, desired, sizeof(verify)) != 0) return false;
        AFE_Reset();
        Delay1ms(5);
        if (AFE_IsReady()) return false;
    }
    if (!MTPRead(MTP_CONF, 1U, &SH367309_Reg_Store.REG_MTP_CONF.all))
        return false;
    if (!SH367309_SetMosState(0U, 0U)) return false;
    AFE_PARAM_WRITE_Flag = 0;
    return true;
}

UINT8 Sci_WrRegs_0x10_AFE_Parameters(UINT16 u16Channel, struct RS485MSG *s)
{
	UINT16 u16WrRegNum;
	UINT16 u16SciRegStartAddr;
	int i = 0;
	UINT16 offset = 0;
	UINT16 *P = (UINT16 *)&AFE_Parameters_RS485_Struction;
	UINT16 snapshot[AFE_PARAMETES_TOTAL_LENGTH];
	(void)u16Channel;

	u16SciRegStartAddr = s->u16Buffer[3] + (s->u16Buffer[2] << 8);
	u16WrRegNum = s->u16Buffer[5] + (s->u16Buffer[4] << 8);

	if ((u16SciRegStartAddr >= RS485_CMD_ADDR_AFE_ROM_PARAMETERS_START) && (u16SciRegStartAddr <= RS485_CMD_ADDR_AFE_ROM_PARAMETERS_END) && (u16SciRegStartAddr + u16WrRegNum - 1 <= RS485_CMD_ADDR_AFE_ROM_PARAMETERS_END))
	{
		offset = u16SciRegStartAddr - RS485_CMD_ADDR_AFE_ROM_PARAMETERS_START;
		AFE_CopyCurValues(snapshot);

		Feed_IWatchDog;
		for (i = 0; i < u16WrRegNum; i++)
		{
			*(P + (i + offset) * 4) = s->u16Buffer[8 + i * 2] + (s->u16Buffer[7 + i * 2] << 8);
		}
		Feed_IWatchDog;

		if (!AFE_SaveCurValuesToFlash())
		{
			AFE_RestoreCurValues(snapshot);
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
			return 1;
		}

		AFE_PARAM_WRITE_Flag = 1;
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

static void AFE_LoadDefaultValues(void)
{
    UINT16 i;
    AFE_Value_Typedef *param=&AFE_Parameters_RS485_Struction.u16VcellOvp;
    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i) param[i].curValue=param[i].defaultValue;
}

UINT8 EEPROM_ResetData_AFE_ParametersToDefault(void)
{
    UINT16 old[AFE_PARAMETES_TOTAL_LENGTH];
    AFE_CopyCurValues(old);
    AFE_LoadDefaultValues();
    if (!AFE_SaveCurValuesToFlash()) {
        AFE_RestoreCurValues(old);
        return 0U;
    }
    AFE_PARAM_WRITE_Flag=1;
    return 1U;
}

void ReadEEPROM_AFE_Parameters(void)
{
    UINT16 i, values[AFE_PARAMETES_TOTAL_LENGTH];
    UINT8 valid=StorageFlash_LoadAfeData(values,AFE_PARAMETES_TOTAL_LENGTH);
    AFE_Value_Typedef *param=&AFE_Parameters_RS485_Struction.u16VcellOvp;
    if (valid) {
        for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i)
            if (values[i]<param[i].minValue || values[i]>param[i].maxValue) { valid=0U; break; }
    }
    if (valid) AFE_RestoreCurValues(values);
    else {
        AFE_LoadDefaultValues();
        if (!AFE_SaveCurValuesToFlash()) System_ERROR_UserCallback(ERROR_EEPROM_STORE);
    }
    AFE_PARAM_WRITE_Flag=1;
}
