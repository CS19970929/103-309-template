#ifndef HEAT_COOL_H
#define HEAT_COOL_H

#include "conf.h"


union HEAT_COOL_FAULT_FLAG {
    UINT16 all;
    struct HEAT_COOL_Fault_Flag {
		UINT8 HeatErr_OpenCir     	:1;
		UINT8 HeatErr_OnTime_Max 	:1;
		UINT8 HeatErr_ShortCir     	:1;
		UINT8 HeatErr_Normal    	:1;
		UINT8 Rcv1					:4;
		
		UINT8 CoolErr_OpenCir     	:1;
		UINT8 CoolErr_OnTime_Max 	:1;
		UINT8 CoolErr_ShortCir     	:1;
		UINT8 CoolErr_Normal    	:1;
		UINT8 Rcv2					:4;
     }bits;	
};


struct HEAT_COOL_ELEMENT {
    UINT16 u16Heat_OpenTemp;  /* (T+40)*10 */
    UINT16 u16Heat_CloseTemp;
    UINT16 u16Heat_OpenCur;   /* A*10 */
    UINT16 u16Cool_OpenTemp;
    UINT16 u16Cool_CloseTemp;
};

#ifndef HEAT_OPEN_CURR
#define HEAT_OPEN_CURR 500U
#endif
#define HeatCoolElement_Default {400U,500U,HEAT_OPEN_CURR,1100U,1000U}

//extern enum HEAT_COOL_CTRL_STATUS HeatCtrl_Command;
//extern enum HEAT_COOL_CTRL_STATUS CoolCtrl_Command;
extern union HEAT_COOL_FAULT_FLAG Heat_Cool_FaultFlag;


void InitHeat_Cool(void);
void App_Heat_Cool_Ctrl(void);

#endif	/* HEAT_COOL_H */

