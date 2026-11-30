#ifndef BMS_POWER_H
#define BMS_POWER_H

typedef enum { BMS_RUN, BMS_RTC, BMS_STOP } BMS_MODE;
enum { POWER_WAKE_CHARGER = 1U, POWER_WAKE_KEY = 2U, POWER_WAKE_RS485 = 4U };

BMS_MODE Power_Mode(void);
UINT8 Power_MosBlocked(void);
void Power_InitRtc(void);
UINT16 BootFlag_Read(void);
void Power_WaitForStopWake(UINT16 flag);
void Power_Run(UINT8 core_initialized);
void Power_RecordActivity(void);
void Power_RecordWake(UINT8 event);
UINT8 Power_WakePending(void);
void Power_RequestStop(void);
void Power_ObserveUv(UINT8 status_valid, UINT8 sample_valid);

#endif
