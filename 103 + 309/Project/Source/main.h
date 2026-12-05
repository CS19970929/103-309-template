#ifndef MAIN_H
#define MAIN_H

//#define USE_STDPERIPH_DRIVER	//没锟斤拷锟斤拷锟斤拷锟揭伙拷锟斤拷assert_param()锟斤拷锟斤拷锟侥达拷锟斤拷要锟节癸拷锟斤拷锟侥硷拷锟斤拷锟斤拷锟斤拷
#include <math.h>
#include "stm32f10x.h"
#include "stm32f10x_it.h"			//锟斤拷锟斤拷锟斤拷一些硬锟斤拷锟斤拷锟斤拷之锟斤拷锟斤拷卸希锟斤拷锟斤拷锟斤拷锟揭拷锟?
#include "string.h"

#include "DataDeal.h"				//锟斤拷锟斤拷Sci_Upper.h前锟斤拷锟斤拷锟?
#include "Sci_Upper.h"
#include "System_Init.h"
#include "System_Monitor.h"
#include "EEPROM.h"
#include "Fault.h"
#include "SOC.h"
#include "RTC.h"
#include "PubFunc.h"
//#include "Can_GW_SH.h"
#include "Can_HDX.h"
#include "I2C_AFE1.h"
#include "Flash.h"
#include "Cell_balance.h"
#include "SleepDeal.h"
#include "Heat_Cool.h"
#include "ProductionID.h"
#include "SH367309_Func.h"
#include "ChargerLoadFunc.h"
#include "SH367309_DataDeal.h"
#include "LogRecord.h"
#include "LedBar.h"

#include "IO_Control.h"
#include "ShortFunc.h"
#include "conf.h"
#include "rtc_sleep.h"

#include "elog.h"
#include "bsp_spi_bus.h"
#include "sh36735_port.h"
#include "sh36735_regs.h"
#include "sh36735_spi.h"
#include "SH36735_reg.h"


#define UPDNLMT16(Var,Max,Min)	{(Var)=((Var)>=(Max))?(Max):(Var);(Var)=((Var)<=(Min))?(Min):(Var);}
#define S2U(x)   (*((volatile UINT16*)(&(x))))
#define MCU_RESET()	NVIC_SystemReset()
#define CRC_KEY 	7
#define I2C_RW_W	0
#define I2C_RW_R	1

// typedef enum _IO_STATUS {
// OPEN = 1, CLOSE = 0
// }IO_STATUS;

typedef enum _BOOL {
FALSE = 0, TRUE
}BOOL;


//10ms时锟斤拷锟斤拷锟斤拷锟斤拷
#define DELAYB10MS_0MS       ((UINT16)0)            //0ms
#define DELAYB10MS_30MS      ((UINT16)3)            //30ms
#define DELAYB10MS_50MS      ((UINT16)5)            //50ms
#define DELAYB10MS_100MS     ((UINT16)10)           //100ms
#define DELAYB10MS_200MS     ((UINT16)20)           //200ms
#define DELAYB10MS_250MS     ((UINT16)25)           //250ms
#define DELAYB10MS_500MS     ((UINT16)50)           //500ms
#define DELAYB10MS_1S        ((UINT16)100)          //1s
#define DELAYB10MS_1S5       ((UINT16)150)          //1.5s
#define DELAYB10MS_2S        ((UINT16)200)          //2s
#define DELAYB10MS_2S5       ((UINT16)250)          //2.5s
#define DELAYB10MS_3S        ((UINT16)300)          //3s
#define DELAYB10MS_4S        ((UINT16)400)          // 4s
#define DELAYB10MS_5S        ((UINT16)500)          // 5s
#define DELAYB10MS_10S       ((UINT16)1000)         //10s
#define DELAYB10MS_30S       ((UINT16)3000)         //30s
#define DELAYB10MS_2MIN      ((UINT16)12000)         //30s


#define _IAP					//锟斤拷锟斤拷锟斤拷锟斤拷募锟斤拷锟街凤拷锟侥伙拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟絀AP锟斤拷project锟斤拷锟斤拷
//#define _SLEEP_WITH_CURRENT

//#define _DI_SWITCH_SYS_ONOFF	//DI锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷
//#define _DI_SWITCH_DSG_ONOFF	//DI锟斤拷锟斤拷锟斤拷锟斤拷锟斤拷锟狡放碉拷哟锟斤拷锟斤拷锟斤拷锟組OS


/*============Sci===========*/
//每锟斤拷锟斤拷锟斤拷只锟斤拷选一锟斤拷通讯
#define _COMMOM_UPPER_SCI1
//#define _CLIENT_SCI1
//#define _LCD_SCI1


#define _COMMOM_UPPER_SCI2
//#define _CLIENT_SCI2
//#define _LCD_SCI2


//锟斤拷锟斤拷姹久伙拷写锟斤拷锟?
//#define _COMMOM_UPPER_SCI3
//#define _CLIENT_SCI3
//#define _LCD_SCI3
/*============Sci===========*/

void InitSystemWakeUp(void);
bool afe_is_configured(void);


extern const unsigned char SeriesSelect_AFE1[16][16];
extern UINT8 SeriesNum;

#endif	/* MAIN_H */
