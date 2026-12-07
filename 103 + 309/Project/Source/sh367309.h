#ifndef SH367309_H
#define SH367309_H
#include "conf.h"
struct RS485MSG;

//#define AFE_ID				0x34
#define AFE_ID				0x34


//Define MTP register addr
#define MTP_OTC             0x11
#define MTP_OTCR            0x12
#define MTP_UTC             0x13
#define MTP_UTCR            0x14
#define MTP_OTD             0x15
#define MTP_OTDR            0x16
#define MTP_UTD             0x17
#define MTP_UTDR            0x18
#define MTP_TR              0x19

#define MTP_CONF			0x40
#define MTP_BALANCEH		0x41
#define MTP_BALANCEL		0x42
#define MTP_BSTATUS1		0x43
#define MTP_BSTATUS2		0x44
#define MTP_BSTATUS3		0x45
#define MTP_TEMP1			0x46
#define MTP_TEMP2			0x48
#define MTP_TEMP3			0x4A
#define MTP_CUR				0x4C
#define MTP_CELL1			0x4E
#define MTP_CELL2			0x50
#define MTP_CELL3			0x52
#define MTP_CELL4			0x54
#define MTP_CELL5			0x56
#define MTP_CELL6			0x58
#define MTP_CELL7			0x5A
#define MTP_CELL8			0x5C
#define MTP_CELL9			0x5E
#define MTP_CELL10			0x60
#define MTP_CELL11			0x62
#define MTP_CELL12			0x64
#define MTP_CELL13			0x66
#define MTP_CELL14			0x68
#define MTP_CELL15			0x6A
#define MTP_CELL16			0x6C
#define MTP_ADC2			0x6E
#define MTP_BFLAG1			0x70
#define MTP_BFLAG2			0x71
#define MTP_RSTSTAT			0x72

typedef struct _AFEDATA_{
	UINT16 Temp1;		//����֮��V*100
	UINT16 Temp2;
	UINT16 Temp3;
	INT16 Cur1;			//ʵʱ����ֵ����Vadc
	UINT16 Cell[16];
	INT16 Cadc;			//����׼�Ŀ��ؼƣ������
}AFEDATA;


struct SH367309_Read {			/* AD Read	*/
	UINT16		u16VCell[16];   // mv
	UINT16		u16TempBat[3];					
	UINT32		u32VBat;       	// mv
	UINT16      u16Current;     // mA
};


#define _TWI_COM

#if 1
#define TWI_CLK_OUT		{GPIOB->CRH&=0xFFFFFFF0;GPIOB->CRH|=(UINT32)3<<(0<<2);}
#define TWI_CLK_IN      {GPIOB->CRH&=0xFFFFFFF0;GPIOB->CRH|=(UINT32)8<<(0<<2);}
#define TWI_CLK_HIGH	(PBout(8) = 1)
#define TWI_CLK_LOW	    (PBout(8) = 0)

#define TWI_DAT_OUT		{GPIOB->CRH&=0xFFFFFF0F;GPIOB->CRH|=(UINT32)3<<(1<<2);}
#define TWI_DAT_IN      {GPIOB->CRH&=0xFFFFFF0F;GPIOB->CRH|=(UINT32)8<<(1<<2);}
#define TWI_DAT_HIGH	(PBout(9) = 1)
#define TWI_DAT_LOW	    (PBout(9) = 0)

//#define TWI_RD_CLK		(uint16_t)(GPIOB->IDR&GPIO_Pin_8)  //����SDA 
//#define TWI_RD_DAT		(uint16_t)(GPIOB->IDR&GPIO_Pin_9)  //����SDA 
//#define TWI_RD_CLK		(PBin(8))  //����SDA
//#define TWI_RD_DAT		(PBin(9))  //����SDA
#define TWI_RD_CLK		(PBin(8))  //����SDA
#define TWI_RD_DAT		(PBin(9))  //����SDA
#endif




extern struct SH367309_Read SH367309_Read_AFE1;
extern AFEDATA Registers_AFE1;


UINT8 MTPWrite(UINT8 WrAddr, UINT8 Length, UINT8 *WrBuf);
UINT8 MTPRead(UINT8 RdAddr, UINT8 Length, UINT8 *RdBuf);
UINT8 MTPWriteROM(UINT8 WrAddr, UINT8 Length, UINT8 *WrBuf);
void InitAFE1_Sleep(UINT8 mode);
void InitAFE1(void);
UINT8 AFE_ReadSample(void);

void initAFE1_IIC(void);

#ifdef TERNARYLI
#define VAL_CELL_OVP			((UINT16)4205)	//��λmV	
#define VAL_CELL_OVP_REC		((UINT16)4010)	//��λmV�����䱣���ָ�
#define VAL_CELL_UVP			((UINT16)2800)	//��λmV	
#define VAL_CELL_UVP_REC		((UINT16)2900)	//��λmV����ѹ�����ָ�
#define VAL_BAL_OPEN			((UINT16)5000)	//��λmV�����⿪����ѹ

#elif (defined(LIFEPO))
#define VAL_CELL_OVP			((UINT16)3750)	//��λmV	
#define VAL_CELL_OVP_REC		((UINT16)3650)	//��λmV�����䱣���ָ�
#define VAL_CELL_UVP			((UINT16)2500)	//��λmV	
#define VAL_CELL_UVP_REC		((UINT16)2600)	//��λmV����ѹ�����ָ�
#define VAL_BAL_OPEN			((UINT16)5000)	//��λmV�����⿪����ѹ

#endif

/*
���϶�
�����±���------->70
�����±����ָ�--->65
�����±���------->-5
�����±����ָ�--->0
�ŵ���±���------->70
�ŵ���±����ָ�--->65
�ŵ���±���------->-5
�ŵ���±����ָ�--->0
//��Ϊû��TR��ֵ�������Ȼ���Ϊ(X + 40)
//Ҫ����±�������һ��ҪС��25���϶ȣ���Ȼ����������.
//����ֻ��8λ�洢���ݣ���-256�������������25���϶ȣ��������Ḻ��(Rt/(Rs+Rr)-0.5)
*/
#define VAL_CHG_OTP				((UINT8)110)
#define VAL_CHG_OTP_RCV			((UINT8)105)
#define VAL_CHG_UTP				((UINT8)35)
#define VAL_CHG_UTP_RCV			((UINT8)40)
#define VAL_DSG_OTP				((UINT8)110)
#define VAL_DSG_OTP_RCV			((UINT8)105)
#define VAL_DSG_UTP				((UINT8)35)
#define VAL_DSG_UTP_RCV			((UINT8)40)


#define BIT_ENPCH	(0<<7)		//0:��ֹԤ��繦�ܣ�1������Ԥ�书��
#define BIT_ENMOS	(1<<6)		//0:��ֹ���MOS�ָ���1:�������MOS�ָ�����λ��
								//�������/�¶ȱ���(�¶�ʵ�ʹ�2��)�رճ��MOS�������⵽�ŵ�״̬���������MOS
								//������ɣ�MOSӦ�û�û��ô�ȡ�
#define BIT_OCPM	(0<<5)		//0:������ֻ�رճ��MOS���ŵ����ֻ�طŵ�MOS��1��ͬʱ��
#define BIT_BAL		(1<<4)		//0��ƽ�⹦�����ڲ�SH367309���ƣ�1:���ⲿMCU��
#define BIT0_3_CN	(0)			//5-15����Ӧ���������Ϊ16��
#define BYTE_00H_SCONF1			BIT_ENPCH|BIT_ENMOS|BIT_OCPM|BIT_BAL|BIT0_3_CN

#define BIT_E0VB	(0<<7)		//0���رա�1������---����ֹ��ѹ��о��硱����
#define BIT_UV_OP	(0<<5)		//0������ֻ�رշŵ�MOS��1�����Źرճ�ŵ�MOS
#define BIT_DIS_PF	(1<<4)		//0��������1����ֹ---���ι���籣����ͬʱҲ�Ƕ��߼�⹦��(����ˣ���ô����һ����)
								//�����־λΪ0��������������⣬���¶ϵ��ϵ����׳���ȫ����ѹΪ10000mV���ң����Խ�ֹ��(������PF���Ż����VSS��ƽ)
#define BIT2_3_CTLC	(0<<2)		//MOS���ڲ��߼����ƣ�CTL������Ч�����忴�����
								//2������Ϊ���Ʒŵ�MOS��Ԥ�Ź���
#define BIT_OCRA	(0<<1)		//0����������1������---������������ʱ�ָ������ܣ�Ҳ����ζ��ֻ�ܸ����ͷŲ��ܽ�����������������Զ��ָ�
#define BIT_EUVR	(0)			//0�����ű���״̬�ͷ��븺���ͷ��޹أ���ζ�Ÿ����ͷ�ֻ�͵��������й���
								//���ű��������븺���ͷŲ��ܽ����
								//�ȸ�Ϊ0���ԣ�����Ļ�1��������س��ܣ�P+��Զ��⵽һ���ߵ�ƽ�������Ƴ�û����⵽
								//�Ļ�0������û����
#define BYTE_01H_SCONF2			BIT_E0VB|BIT_UV_OP|BIT_DIS_PF|BIT2_3_CTLC|BIT_OCRA|BIT_EUVR


//���µ�ѹ�Ĵ�СҪ��
//PFV->OV->OVR->UVR->UV->Vpd->PREV->L0V
#define BIT4_7_OVT				(6<<4)		//0110������籣����ʱ1s
#define BIT2_3_LDRT				(11<<2)		//11�������ͷ���ʱ2000ms������Ͷ�·�����ͷ���ʱ�й�ϵ
#define BIT0_1_OVH				(UINT8)((VAL_CELL_OVP/5)>>8)			//���䱣��ǰ2λ
#define BYTE_02H_OVT_LDRT_OVH	BIT4_7_OVT|BIT2_3_LDRT|BIT0_1_OVH

#define BIT0_7_OVL				(UINT8)((VAL_CELL_OVP/5)&0x00FF)		//���䱣����8λ
#define BYTE_03H_OVL			BIT0_7_OVL

#define BIT4_7_UVT				(6<<4)									//0110�����ű�����ʱ1s
#define BIT0_1_OVR				(UINT8)((VAL_CELL_OVP_REC/5)>>8)		//���䱣���ָ�ǰ2λ
#define BYTE_04H_UVT_OVRH		BIT4_7_UVT|BIT0_1_OVR

#define BIT0_7_OVR				(UINT8)((VAL_CELL_OVP_REC/5)&0x00FF)	//���䱣���ָ���8λ
#define BYTE_05H_OVRL			BIT0_7_OVR

#define BIT0_7_UV				(UINT8)((VAL_CELL_UVP/20)&0x00FF)		//��ѹ����
#define BYTE_06H_UV				BIT0_7_UV

#define BIT0_7_UVR				(UINT8)((VAL_CELL_UVP_REC/20)&0x00FF)	//��ѹ�����ָ�
#define BYTE_07H_UVR			BIT0_7_UVR

#define BIT0_7_BALV 			(UINT8)((VAL_BAL_OPEN/20)&0x00FF)		//���⿪����ѹ
#define BYTE_08H_BALV			BIT0_7_BALV

#define BIT0_7_PREV				(UINT8)((2000/20)&0x00FF)				//Ԥ���ѹ
#define BYTE_09H_PREV			BIT0_7_PREV

#define BIT0_7_L0V				(UINT8)(1000/20)				//�͵�ѹ��ֹ����ѹ
#define BYTE_0AH_L0V			BIT0_7_L0V

#define BIT0_7_PFV				(UINT8)(5000/20)				//���ι���籣����ѹ���üĴ������Ŵ�һЩ���������
#define BYTE_0BH_PFV			BIT0_7_PFV



#define BIT4_7_OCD1V			(0<<4)		//1000���ŵ��������1������ѹ=100mV��0000Ϊ20mV
#define BIT0_3_OCD1T			(6)			//0110���ŵ����1������ʱ1s
#define BYTE_0CH_OCD1V_OCD1T	BIT4_7_OCD1V|BIT0_3_OCD1T

#define BIT4_7_OCD2V			(15<<4)		//1000���ŵ��������1������ѹ=120mV��0000Ϊ30mV��Ū�����
#define BIT0_3_OCD2T			(6)			//0110���ŵ����1������ʱ200ms
#define BYTE_0DH_OCD2V_OCD2T	BIT4_7_OCD2V|BIT0_3_OCD2T

#define BIT4_7_SCV				(0<<4)		//1000����·������ѹ=290mV,0010Ϊ110mV
#define BIT0_3_SCT				(1)			//0001����·������ʱ64us
#define BYTE_0EH_SCV_SCT		BIT4_7_SCV|BIT0_3_SCT

#define BIT4_7_OCCV				(0<<4)		//1000��������������ѹ=100mV,0000Ϊ20mV
#define BIT0_3_OCCT				(10)		//1010��������������ʱ1s
#define BYTE_0FH_OCCV_OCCT		BIT4_7_OCCV|BIT0_3_OCCT

#define BIT6_7_CHS				(0<<6)		//��ŵ�״̬����ѹ=200uV������BSTATUS3��CHGING��DSGINGλ����λ�Ľ���
#define BIT4_5_MOST				(0<<4)		//��ŵ�MOSFET������ʱ=64us
#define BIT2_3_OCRT				(2<<2)		//��ŵ�����Զ��ظ���ʱ=32s
#define BIT0_1_PFT				(0)			//���ι��䱣����ʱ=9s
#define BYTE_10H_MOST_OCRT_PFT	BIT6_7_CHS|BIT4_5_MOST|BIT2_3_OCRT|BIT0_1_PFT


/*
���϶�
�����±���------->
�����±����ָ�--->
�����±���------->
�����±����ָ�--->
�ŵ���±���------->
�ŵ���±����ָ�--->
�ŵ���±���------->
�ŵ���±����ָ�--->
//��Ϊû��TR��ֵ�������Ȼ���Ϊ(X + 40)
*/
#define BYTE_11H_OTC			VAL_CHG_OTP
#define BYTE_12H_OTCR			VAL_CHG_OTP_RCV
#define BYTE_13H_UTC			VAL_CHG_UTP
#define BYTE_14H_UTCR			VAL_CHG_UTP_RCV
#define BYTE_15H_OTD			VAL_DSG_OTP
#define BYTE_16H_OTDR			VAL_DSG_OTP_RCV
#define BYTE_17H_UTD			VAL_DSG_UTP
#define BYTE_18H_UTDR			VAL_DSG_UTP_RCV

#define BYTE_19H_TR				10			//�ڲ�Ĭ��Ӧ����10k����ʵ���Ƕ��ٶ�������ɣ������ֵ��Ч

typedef union __MTP_REG_BSTATUS1 {
    UINT8 all;
    struct _MTP_REG_BSTATUS1 {
		UINT8 OV     			:1;		//���ڹ�ѹ
		UINT8 UV     			:1;		//���ڵ�ѹ
		UINT8 OCD1      		:1;		//�ŵ����1����״̬
		UINT8 OCD2      		:1;		//�ŵ����2����״̬
		
		UINT8 OCC     			:1;		//����������״̬
		UINT8 SC  				:1;		//��·����״̬
		UINT8 PF  				:1;		//���ι���籣��״̬λ
		UINT8 WDT  				:1;		//���Ź����λ
     }bits;
}MTP_REG_BSTATUS1;


typedef union __MTP_REG_BSTATUS2 {
    UINT8 all;
    struct _MTP_REG_BSTATUS2 {
		UINT8 UTC  				:1;		//�����±���״̬λ
		UINT8 OTC  				:1;		//�����±���״̬λ
		UINT8 UTD      			:1;		//�ŵ���±���״̬λ
		UINT8 OTD   			:1;		//�ŵ���±���״̬λ
		
		UINT8 Rcv				:4;		//����λ
		//UINT8 Rcv2				:8;		//����λ
     }bits;
}MTP_REG_BSTATUS2;


typedef union __MTP_REG_BSTATUS3 {
    UINT8 all;
    struct _MTP_REG_BSTATUS3 {
		UINT8 DSG_FET     		:1;		//�ŵ��״̬
		UINT8 CHG_FET     		:1;		//����״̬
		UINT8 PCHG_FET      	:1;		//Ԥ���״̬
		UINT8 L0V      			:1;		//�͵�ѹ��ֹ���״̬λ
		
		UINT8 EEPR_WR     		:1;		//EEPROMд����״̬λ
		UINT8 RCV  				:1;		//����λ
		UINT8 DSGING  			:1;		//�ŵ�״̬
		UINT8 CHGING  			:1;		//���״̬
     }bits;
}MTP_REG_BSTATUS3;


typedef union __MTP_REG_CONF {
    UINT8 all;
    struct _MTP_REG_CONF {
		UINT8 IDLE     		:1;		//�ŵ��״̬
		UINT8 SLEEP     	:1;		//����״̬
		UINT8 ENWDT      	:1;		//Ԥ���״̬
		UINT8 CADCON      	:1;		//�͵�ѹ��ֹ���״̬λ
		
		UINT8 CHGMOS     	:1;		//EEPROMд����״̬λ
		UINT8 DSGMOS  		:1;		//����λ
		UINT8 PCHMOS  		:1;		//�ŵ�״̬
		UINT8 OCRC  		:1;		//���״̬
     }bits;
}MTP_REG_CONF;


typedef struct _AFE_REG_STORE {
	UINT8 u8_MTP_SCONF2;				//01H
	UINT8 u8_MTP_SCV_SCT;				//0EH
	
	MTP_REG_CONF REG_MTP_CONF;			//40H
	UINT8 u8_MTP_BALANCEH;				//41H
	UINT8 u8_MTP_BALANCEL;				//42H
	MTP_REG_BSTATUS1 REG_BSTATUS1;		//43H
	MTP_REG_BSTATUS2 REG_BSTATUS2;		//44H
	MTP_REG_BSTATUS3 REG_BSTATUS3;		//45H
	UINT8 TR;					//71H
	UINT16 TR_ResRef;			//680 + 5*TR����λ��k��*100
}SH367309_REG_STORE;


typedef enum _FAULT_AFE_TO_MCU {
	CellOvp,
	CellUvp,
	IdischgOcp1,
	IdischgOcp2,
	IchgOcp,
	CellChgUTp,
	CellChgOTp,
	CellDsgUTp,
	CellDsgOTp,
}FAULT_AFE_TO_MCU;


extern SH367309_REG_STORE SH367309_Reg_Store;



UINT8 AFE_IsReady(void);
void AFE_Reset(void);

void AFE_Sleep(void);

void SH367309_DriverMos_Ctrl(GPIO_Type Type, UINT8 OnOFF);
bool SH367309_UpdataAfeConfig(void);
void SH367309_Enable_AFE_Wdt_Cadc_Drivers(void);


UINT8 App_SH367309_Monitor(void);
UINT16 AFE_HardwareFaults(void);
UINT8 SH367309_SetMosState(UINT8 charge, UINT8 discharge);

#define RS485_CMD_ADDR_AFE_ROM_PARAMETERS_START 0x2400  
#define RS485_CMD_ADDR_AFE_ROM_PARAMETERS_END 	0x2417
#define AFE_PARAMETES_TOTAL_LENGTH  			24    //单位，寄存器


#define RS485_ADDR_RW_AFE_PARAMETER  0x2400

#ifdef LIFEPO
#define AFE_COV           (3750)
#define AFE_COV_recover   (3500)
#define AFE_COV_filter     100

#define AFE_CUV           (2500)
#define AFE_CUV_recover     (2800)
#define AFE_CUV_filter     (100)
#else
#define AFE_COV           (4225)
#define AFE_COV_recover   (4150)
#define AFE_COV_filter     100

#define AFE_CUV           (2700)
#define AFE_CUV_recover     (3000)
#define AFE_CUV_filter     (100)
#endif // LIFEPO

#define AFE_OTC           ((50 + 40) * 10)
#define AFE_OTC_recover     ((45 + 40) * 10)
#define AFE_OTC_filter      100

#define AFE_UTC           ((0 + 40) * 10)
#define AFE_UTC_recover     ((3 + 40) * 10)
#define AFE_UTC_filter      100

#define AFE_OTD           ((70 + 40) * 10)
#define AFE_OTD_recover     ((60 + 40) * 10)
#define AFE_OTD_filter      100

#define AFE_UTD         ((-20 + 40) * 10)
#define AFE_UTD_recover     ((-10 + 40) * 10)
#define AFE_UTD_filter      100


#define AFE_OCC1_filter  	(10)
#define AFE_OCC2_filter  	(10)

#define AFE_ODC1_filter  	(100)
#define AFE_ODC2_filter  	(50)


/*curValue*/  /*defaultValue*/ /*maxValue*/ /*minValue*/
#define AFE_PARAMETERS_RS485_STRUCTION_DEFAULT  {\
	/*单节过压*/			AFE_COV,			AFE_COV,			5000,	1000,\
	/*单节过压恢复*/		AFE_COV_recover,	AFE_COV_recover,	5000,	1000,\
	/*单节过压延时*/		AFE_COV_filter,		AFE_COV_filter,		50000,	1,\
	/*单节低压*/			AFE_CUV,			AFE_CUV,			5000,	1000,\
	/*单节低压恢复*/		AFE_CUV_recover,	AFE_CUV_recover,	5000,	1000,\
	/*单节低压延时*/		AFE_CUV_filter,		AFE_CUV_filter,		50000,	1,\
	/*一级充电过流*/		AFE_OCC1,			AFE_OCC1,			50000,	10,\
	/*一级充电过流延时*/	AFE_OCC1_filter,	AFE_OCC1_filter,	50000,	1,\
	/*二级充电过流*/		AFE_OCC2,			AFE_OCC2,			50000,	10,\
	/*二级充电过流延时*/	AFE_OCC2_filter,	AFE_OCC2_filter,	50000,	1,\
	/*一级放电过流*/		AFE_ODC1,			AFE_ODC1,			50000,	10,\
	/*一级放电过流延时*/    AFE_ODC1_filter,	AFE_ODC1_filter,	50000,	1,\
	/*二级放电过流*/		AFE_ODC2,	        AFE_ODC2,			50000,	10,\
	/*二级放电过流延时*/    AFE_ODC2_filter,	AFE_ODC2_filter,	50000,	1,\
	/*充电高温*/			AFE_OTC,	       AFE_OTC,				2000,	400,\
	/*充电高温恢复*/		AFE_OTC_recover,	AFE_OTC_recover,	50000,	1,\
	/*充电低温*/			AFE_UTC,	       AFE_UTC,				800,	0,\
	/*充电低温恢复*/		AFE_UTC_recover,	AFE_UTC_recover,	50000,	1,\
	/*放电高温*/			AFE_OTD,	       AFE_OTD,				2000,	400,\
	/*放电高温恢复*/		AFE_OTD_recover,	AFE_OTD_recover,	50000,	1,\
	/*放电低温*/			AFE_UTD,	       AFE_UTD,				800,	0,\
	/*放电低温恢复*/		AFE_UTD_recover,	AFE_UTD_recover,	50000,	1,\
	/*短路电流*/			CBC_Cur_DSG,	   CBC_Cur_DSG ,	65000,	0,\
	/*短路延时*/			CBC_DelayT,	      CBC_DelayT,		65000,	0,\
}


//typedef  unsigned char UINT8;
//typedef  unsigned short UINT16;

/******************************* AFE寄存器结构体 *****************************/
typedef struct {
	UINT8 CN 		:4;  		//5-15，对应串数，别的为16串
	UINT8 BAL 		:1;			//0：平衡功能由内部SH367309控制，1:由外部MCU控
	UINT8 OCPM 		:1;			//0:充电过流只关闭充电MOS，放电过流只关放电MOS。1则同时关
	UINT8 ENMOS 	:1;			/*0:禁止充电MOS恢复控制位，1:启动充电MOS恢复控制位。
												(当过充电/温度保护(温度实际关2个)关闭充电MOS后，如果检测到放电状态，则开启充电MOS) */									
	UINT8 ENPCH 	:1;			//0:禁止预充电功能，1：启动预充功能
	
	UINT8 EUVR 		:1;			//0：过放保护状态释放与负载释放无关，意味着负载释放只和电流保护有关了
	UINT8 OCRA 		:1;			/*0：不允许。1：允许---“电流保护定时恢复”功能，
												也即意味着只能负载释放才能解除电流保护，不能自动恢复 */
	UINT8 CTLC 		:2;			//
	UINT8 DIS_PF 	:1;			//
	UINT8 UV_OP 	:1;			//
	UINT8 Reserve 	:1;			//
	UINT8 E0VB 		:1;			//
	
}BYTE_00H_01H_TypeDef;


typedef struct {
	UINT8 OVH 		:2;  		//过充保护前2位
	UINT8 LDRT 		:2;			//11，负载释放延时2000ms，这个和短路保护释放延时有关系
	UINT8 OVT		:4;			//过充电保护延时
	UINT8 OVL;					//过充保护后8位
}BYTE_02H_03H_TypeDef;


typedef struct {
	UINT8 OVRH 		:2;  		//过充保护恢复前2位
	UINT8 Reserve 	:2;		
	UINT8 UVT		:4;			//低压保护延时
	UINT8 OVRL;					//过充保护恢复后8位
}BYTE_04H_05H_TypeDef;

typedef struct {
	UINT8 UV;					//低压保护
	UINT8 UVR;					//低压保护恢复
}BYTE_06H_07H_TypeDef;


typedef struct {
	UINT8 BALV;					//均衡开启电压
	UINT8 PREV;					//预充电压
}BYTE_08H_09H_TypeDef;

typedef struct {
	UINT8 L0V;				//低电压禁止充电电压
	UINT8 PFV;				//二次过充电保护电压设置寄存器，放大一些，不用这个
}BYTE_0AH_0BH_TypeDef;


typedef struct {
	UINT8 OCD1T		:4;			//放电过流1保护延时
	UINT8 OCD1V		:4;			//放电过流保护1保护电压
	UINT8 OCD2T		:4;			//放电过流2保护延时
	UINT8 OCD2V		:4;			//放电过流保护2保护电压
}BYTE_0CH_0DH_TypeDef;

typedef struct {
	UINT8 SCT		:4;			//短路保护延时
	UINT8 SCV		:4;			//短路保护电压
	UINT8 OCCT		:4;			//充电过流保护延时
	UINT8 OCCV		:4;			//充电过流保护电压
}BYTE_0EH_0FH_TypeDef;

typedef struct {
	UINT8 PFT		:2;			//短路保护延时
	UINT8 OCRT		:2;			//短路保护电压
	UINT8 MOST		:2;			//充电过流保护延时
	UINT8 CHS		:2;			//充电过流保护电压
}BYTE_10H_TypeDef;

typedef struct {
	UINT8 OTC;					//充电高温保护
	UINT8 OTCR;					//充电高温保护恢复
	UINT8 UTC;					//充电低温保护
	UINT8 UTCR;					//充电低温保护恢复
	UINT8 OTD;					//放电高温保护
	UINT8 OTDR;					//放电高温保护恢复
	UINT8 UTD;					//放电低温保护
	UINT8 UTDR;					//放电低温保护恢复
	UINT8 TR;
}BYTE_11H_19H_TypeDef;


typedef	struct {
	BYTE_00H_01H_TypeDef 	m00H_01H;
	BYTE_02H_03H_TypeDef	m02H_03H;
	BYTE_04H_05H_TypeDef	m04H_05H;
	BYTE_06H_07H_TypeDef 	m06H_07H;
	BYTE_08H_09H_TypeDef 	m08H_09H;
	BYTE_0AH_0BH_TypeDef 	m0AH_0BH;
	BYTE_0CH_0DH_TypeDef	m0CH_0DH;
	BYTE_0EH_0FH_TypeDef 	m0EH_0FH;
	BYTE_10H_TypeDef 			m10H;
	BYTE_11H_19H_TypeDef	m11H_19H;
}AFE_ROM_PARAMETERS_TypeDef;



/******************************* AFE保护参数结构体 *****************************/
typedef struct {
	UINT16 curValue;			//当前值
	UINT16 defaultValue;		//默认值
	UINT16 maxValue;			//最大值
	UINT16 minValue;			//最小值
}AFE_Value_Typedef;

typedef struct{
	AFE_Value_Typedef	u16VcellOvp;  		//单节过压 mv
	AFE_Value_Typedef	u16VcellOvp_Rcv;	//过压恢复 mv
	AFE_Value_Typedef	u16VcellOvp_Filter;	//过压延时 10ms
	
	AFE_Value_Typedef	u16VcellUvp;		//单节低压
	AFE_Value_Typedef	u16VcellUvp_Rcv;
	AFE_Value_Typedef	u16VcellUvp_Filter;
	
	AFE_Value_Typedef	u16IchgOcp_First;	//一级充电过流 A*10
	AFE_Value_Typedef	u16IchgOcp_Filter_First;
	
	AFE_Value_Typedef	u16IchgOcp_Second;	//二级充电过流
	AFE_Value_Typedef	u16IchgOcp_Filter_Second;
	
	AFE_Value_Typedef	u16IdsgOcp_First;	//一级放电过流
	AFE_Value_Typedef	u16IdsgOcp_Filter_First;
	
	AFE_Value_Typedef	u16IdsgOcp_Second;	//二级放电过流
	AFE_Value_Typedef	u16IdsgOcp_Filter_Second;
	
	AFE_Value_Typedef	u16TChgOTp;			//充电高温 (℃*10+400)
	AFE_Value_Typedef	u16TChgOTp_Rcv;
	AFE_Value_Typedef	u16TchgUTp;			//充电低温
	AFE_Value_Typedef	u16TchgUTp_Rcv;
	AFE_Value_Typedef	u16TdischgOTp;		//放电高温
	AFE_Value_Typedef	u16TdischgOTp_Rcv;
	AFE_Value_Typedef	u16TdischgUTp;		//放电低温
	AFE_Value_Typedef	u16TdischgUTp_Rcv;
	AFE_Value_Typedef 	u16CBC_Cur_DSG;
	AFE_Value_Typedef 	u16CBC_DelayT;
}AFE_Parameters_RS485_Typedef; 


extern AFE_Parameters_RS485_Typedef AFE_Parameters_RS485_Struction ;


void Sci_ACK_0x03_RW_AFE_Parameters(struct RS485MSG *s,UINT8 t_u8BuffTemp[]);
UINT8 Sci_WrRegs_0x10_AFE_Parameters(UINT16 u16Channel,struct RS485MSG *s);
void Sci_WrReg_0x06_Reset_AFE_Parameters(struct RS485MSG *s);

UINT8 EEPROM_ResetData_AFE_ParametersToDefault(void);
void AFE_GetConfig(UINT16 *values);
void AFE_ApplyConfig(const UINT16 *values);
void AFE_LoadDefaults(void);
UINT8 AFE_ConfigValuesValid(const UINT16 *values);


extern int AFE_PARAM_WRITE_Flag;
void AFE_RequestConfig(void);
UINT8 AFE_SetBalance(UINT16 mask);
#endif
