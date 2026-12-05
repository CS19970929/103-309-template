#ifndef AFE_H
#define AFE_H
#include <stdbool.h>
#include <stdint.h>
#include "conf.h"

#define AFE_FLAG2_CADC_FLG          ((UINT8)0x01u)
#define AFE_FLAG2_VADC_FLG          ((UINT8)0x02u)
#define AFE_FLAG2_CONVERSION_MASK   ((UINT8)(AFE_FLAG2_CADC_FLG | AFE_FLAG2_VADC_FLG))

typedef union __MTP_REG_sconf2 {
    UINT8 all;
    struct _MTP_REG_sconf2 {
		UINT8 CHGMOS     			:1;		//单节过压
		UINT8 DSGMOS     			:1;		//单节低压
		UINT8 PDSGMOS      		:1;		//放电过流1保护状态
		UINT8 PDSG_CTL      		:1;		//放电过流2保护状态
		
		UINT8 PUMP_EN     			:1;		//充电过流保护状态
		UINT8 PD_CTL  				:1;		//短路保护状态
		UINT8 PD_EN  				:1;		//二次过充电保护状态位
		UINT8 LTCLR  				:1;		//看门狗溢出位
     }bits;
}sconf2;

typedef union __MTP_REG_sconf3 {
    UINT8 all;
    struct _MTP_REG_sconf3 {
		UINT8 OWD_TRG     			:1;		//单节过压
		UINT8 OWD_EN     			:1;		//单节低压
		UINT8 CRLD_EN      			:2;		//放电过流1保护状态
		
		UINT8 LD_WK     			:2;		//充电过流保护状态
		UINT8 GRK_WK  				:1;		//短路保护状态
		UINT8 RES  					:1;		//看门狗溢出位
     }bits;
}sconf3;

// typedef union __MTP_REG_sconf4 {
//     UINT8 all;
//     struct _MTP_REG_sconf4 {
// 		UINT8 OWD_TRG     			:1;		//单节过压
// 		UINT8 OWD_EN     			:1;		//单节低压
// 		UINT8 CRLD_EN      			:2;		//放电过流1保护状态
		
// 		UINT8 LD_WK     			:2;		//充电过流保护状态
// 		UINT8 GRK_WK  				:1;		//短路保护状态
// 		UINT8 RES  					:1;		//看门狗溢出位
//      }bits;
// }sconf4;

//todo mos强制开启要不要？？？分口
// typedef union __MTP_REG_sconf3 {
//     UINT8 all;
//     struct _MTP_REG_sconf3 {
// 		UINT8 OWD_TRG     			:1;		//单节过压
// 		UINT8 OWD_EN     			:1;		//单节低压
// 		UINT8 CRLD_EN      			:2;		//放电过流1保护状态
		
// 		UINT8 LD_WK     			:2;		//充电过流保护状态
// 		UINT8 GRK_WK  				:1;		//短路保护状态
// 		UINT8 RES  					:1;		//看门狗溢出位
//      }bits;
// }sconf5;

typedef union __MTP_REG_sconf6 {
    UINT8 all;
    struct _MTP_REG_sconf6 {
		UINT8 ov_en     			:1;		//单节过压
		UINT8 uv_en     			:1;		//单节低压
		UINT8 ocd_en      			:1;		//放电过流1保护状态
		UINT8 sc_en      			:1;		//放电过流1保护状态
		
		UINT8 ts1_en     			:1;		//充电过流保护状态
		UINT8 ts2_en   				:1;		//短路保护状态
		UINT8 ts3_en   				:1;		//短路保护状态
		UINT8 ts4_en   				:1;		//短路保护状态
     }bits;
}sconf6;

typedef union __MTP_REG_flag1 {
    UINT8 all;
    struct _MTP_REG_flag1 {
		UINT8 ov_flg     			:1;		//单节过压
		UINT8 uv_flg     			:1;		//单节过压
		UINT8 ocd1_flg     			:1;		//单节低压
		UINT8 ocd2_flg      			:1;		//放电过流1保护状态

		UINT8 sc_flg      			:1;		//放电过流1保护状态
		UINT8 occ_flg     			:1;		//充电过流保护状态
		UINT8 wk_flg   				:1;		//短路保护状态
		UINT8 rst1_flg   				:1;		//短路保护状态
     }bits;
}reg_flag1;

typedef union __MTP_REG_flag2 {
    UINT8 all;
    struct _MTP_REG_flag2 {
		UINT8 cadc_flg     			:1;		//单节过压
		UINT8 vadc_flg     			:1;		//单节过压
		UINT8 wdt_flg     			:1;		//单节低压
		UINT8 rst2_flg      			:1;		//放电过流1保护状态

		UINT8 utc_flg      			:1;		//放电过流1保护状态
		UINT8 otc_flg     			:1;		//充电过流保护状态
		UINT8 utd_flg   				:1;		//短路保护状态
		UINT8 otd_flg   				:1;		//短路保护状态
     }bits;
}reg_flag2;

typedef union __MTP_REG_bstatus1 {
    UINT8 all;
    struct _MTP_REG_bstatus1 {
		UINT8 CHG_FET     			:1;		//单节过压
		UINT8 DSG_FET     			:1;		//单节过压
		UINT8 PDSG_FET     			:1;		//单节低压
		UINT8 res      				:1;		//放电过流1保护状态

		UINT8 HCHG_FET      			:1;		//放电过流1保护状态
		UINT8 HDSG_FET     			:1;		//充电过流保护状态
		UINT8 E2P_ERR   				:1;		//短路保护状态
		UINT8 res2   				:1;		//短路保护状态
     }bits;
}reg_bstatus1;

typedef union __MTP_REG_bstatus2 {
    UINT8 all;
    struct _MTP_REG_bstatus2 {
		UINT8 LOADOFF     			:1;		//单节过压
		UINT8 LOADON     			:1;		//单节过压
		UINT8 RES     			:1;		//单节低压
		UINT8 BAL      				:1;		//放电过流1保护状态

		UINT8 IDLE      			:1;		//放电过流1保护状态
		UINT8 SLEEP     			:1;		//充电过流保护状态
		UINT8 DSGING   				:1;		//短路保护状态
		UINT8 CHGING   				:1;		//短路保护状态
     }bits;
}reg_bstatus2;






typedef struct _AFEDATA_{
	uint8_t sonf1;
	sconf2 sonf2;
	sconf3 sonf3;
	uint8_t sonf4;
	uint8_t sonf5;
	uint8_t sonf6;
	uint8_t sonf7;
	uint8_t OWV_ALARMH;
	uint8_t ALARML;
	uint8_t OVT_OVH;
	uint8_t OVL;
	uint8_t UVT_UVH;
	uint8_t UVL;
	uint8_t OCD1V_OCD1T;
	uint8_t OCD2V_OCD2T;
	uint8_t SCV_SCT;
	uint8_t OCCV_OCCT;
	uint8_t OTC;
	uint8_t OTD;
	uint8_t UTC;
	uint8_t UTD;
	uint8_t BALANCEH;
	uint8_t BALANCEM;
	uint8_t BALANCEL;
	// uint8_t res[17];

	reg_flag1 flag1;
	reg_flag2 flag2;
	uint8_t flag3;
	reg_bstatus1 bstatus1;
	reg_bstatus2 bstatus2;

	UINT16 Temp1;		//����֮��V*100
	UINT16 Temp2;
	UINT16 Temp3;
	UINT16 Temp4;
	UINT16 TempI;

	INT16 Cur1;			//ʵʱ����ֵ����Vadc
	UINT16 Cell[20];
	INT16 Cadc;			//����׼�Ŀ��ؼƣ������
	uint16_t VTOP;			//����׼�Ŀ��ؼƣ������
	uint16_t VCHGR;			//����׼�Ŀ��ؼƣ������
	uint8_t owdh;			//����׼�Ŀ��ؼƣ������
	uint8_t odwm;			//����׼�Ŀ��ؼƣ������
	uint8_t owdl;			//����׼�Ŀ��ؼƣ������
}AFEDATA;


struct SH367309_Read {			/* AD Read	*/
	UINT16		u16VCell[20];   // mv
	UINT16		u16TempBat[5];					
	UINT32		vbatB;       	// mv
	UINT32		vbatC;       	// mv
	UINT16      u16Current;     // mA
};



#define is_AFE_COV (Registers_AFE1.flag1.bits.ov_flg)
#define is_AFE_CUV (Registers_AFE1.flag1.bits.uv_flg)
#define is_AFE_OCC (Registers_AFE1.flag1.bits.occ_flg)
#define is_AFE_ODC (Registers_AFE1.flag1.bits.ocd1_flg | Registers_AFE1.flag1.bits.ocd2_flg)
#define is_AFE_OTC (Registers_AFE1.flag2.bits.otc_flg)
#define is_AFE_UTC (Registers_AFE1.flag2.bits.utc_flg)
#define is_AFE_OTD (Registers_AFE1.flag2.bits.otd_flg)
#define is_AFE_UTD (Registers_AFE1.flag2.bits.utd_flg)
#define IS_AFE_SC (Registers_AFE1.flag1.bits.sc_flg)




#define AFE_REG_FLAG1		0x0000
#define AFE_REG_FLAG2		0x1000

typedef enum						// AFE��������
{
	AFE_FLAG_OV				= 0x01|AFE_REG_FLAG1,
	AFE_FLAG_UV				= 0x02|AFE_REG_FLAG1,
	AFE_FLAG_OCD1			= 0x04|AFE_REG_FLAG1,
	AFE_FLAG_OCD2			= 0x08|AFE_REG_FLAG1,
	AFE_FLAG_SC				= 0x10|AFE_REG_FLAG1,
	AFE_FLAG_OCC			= 0x20|AFE_REG_FLAG1,
	AFE_FLAG_UTC			= 0x10|AFE_REG_FLAG2,
	AFE_FLAG_OTC			= 0x20|AFE_REG_FLAG2,
	AFE_FLAG_UTD			= 0x40|AFE_REG_FLAG2,
	AFE_FLAG_OTD			= 0x80|AFE_REG_FLAG2,
}AFE_ProtectType;
extern struct SH367309_Read SH367309_Read_AFE1;
extern AFEDATA Registers_AFE1;
extern UINT8 AFE1_LastFlag2ConversionFlags;
#define AFE_UPDATE_OK              ((UINT8)0x00)
#define AFE_UPDATE_ERR_SCONF       ((UINT8)0x01)
#define AFE_UPDATE_ERR_THRESHOLD   ((UINT8)0x02)
#define AFE_UPDATE_ERR_STATUS      ((UINT8)0x04)
#define AFE_UPDATE_ERR_ADC         ((UINT8)0x08)

UINT8 UpdateVoltageFromBqMaximo(void);
void SH_AFE_GetProtectStatus(void);
bool SH_AFE_ClearProtectFlag(AFE_ProtectType protect);
void SH367309_DriverMos_Ctrl(GPIO_Type type, UINT8 on);
void AFE_Sleep(void);


bool afe_init(void);
bool afe_is_configured(void);
bool afe_set_mos(bool chg, bool dsg);
bool afe_set_series(uint8_t series);
bool afe_set_balance(uint32_t mask);
bool afe_set_load_detection(bool enable);
bool afe_refresh_load_status(void);
bool afe_sleep(void);

#endif
