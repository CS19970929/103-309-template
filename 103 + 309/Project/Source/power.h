#ifndef BMS_POWER_H
#define BMS_POWER_H
#include <stdint.h>
enum irqWakeup
{
  uart1_irq = 1,
  uart2_irq,
  uart3_irq,
  PA0_irq,
  bms_keyirq,
  soc_key,
  CHG_IRQ,
  current_wake,
  chg_dsg_close,
  error_wake,
  cuv_wake,
  cov_wake,
  rs485_irq,
  NO_IRQ
};

typedef enum { BMS_RUN=0, BMS_RTC, BMS_STOP } BmsPowerMode;
typedef struct {
    BmsPowerMode mode;
    uint16_t idle_seconds;
    uint32_t low_seconds, block, rtc_seconds, rtc_cycles;
} PowerStatus;

extern volatile enum irqWakeup g_irq_t;
extern volatile PowerStatus g_power;
void Power_Boot(void);
void Power_Process(void);
void Power_RequestStop(void);
void Power_RecordComm(void);
uint8_t Power_WokeFromStop(void);
#endif
