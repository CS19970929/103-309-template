#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
#define BKP_DR1 4U
#define BKP_DR2 8U
#define BKP_DR10 40U
#define RTC_BKP_DATA 0xA5A5U
#define RCC_BDCR_LSEON 1U
#define RCC_BDCR_LSERDY 2U
#define RCC_BDCR_RTCEN (1U<<15)
#define RCC_BDCR_RTCSEL (3U<<8)
#define RCC_BDCR_RTCSEL_LSE (1U<<8)
#define RCC_BDCR_RTCSEL_LSI (2U<<8)
#define RCC_RTCCLKSource_LSI RCC_BDCR_RTCSEL_LSI
#define RCC_LSE_OFF 0U
#define ENABLE 1U
#define TIME_ZOOM 28800U
struct RTC_ELEMENT { int year,month,day,hour,minute,second; };
static struct { UINT32 BDCR; } rcc;
#define RCC (&rcc)
static UINT16 backup[11];
static UINT32 counter, prescaler;
static UINT8 lsi_ok, sync_ok=1U, write_ok=1U;
static unsigned resets, alarms, seconds_disabled, alarms_disabled;
static void RTC_EnableBackupAccess(void) {}
static UINT8 RTC_EnableLsiOscillator(void) { return lsi_ok; }
static UINT8 RTC_WaitForSynchroSafe(void) { return sync_ok; }
static UINT8 RTC_WaitForLastTaskSafe(void) { return write_ok; }
static UINT32 RTC_GetCounter(void) { return counter; }
static void RTC_SetCounter(UINT32 value) { counter=value; }
static void RTC_SetPrescaler(UINT32 value) { prescaler=value; }
static UINT32 Seccond_Cal(struct RTC_ELEMENT *time) { assert(time->year==2018); return 50000U; }
static UINT16 BKP_ReadBackupRegister(UINT16 reg) { return backup[reg/4U]; }
static void BKP_WriteBackupRegister(UINT16 reg,UINT16 value) { backup[reg/4U]=value; }
static void BKP_DeInit(void) {
    ++resets;
    RCC->BDCR=counter=prescaler=0U;
    memset(backup,0,sizeof(backup));
}
static void RCC_LSEConfig(int mode) { assert(mode==RCC_LSE_OFF); RCC->BDCR &= ~3U; }
static void RCC_RTCCLKConfig(UINT32 source) { RCC->BDCR |= source; }
static void RCC_RTCCLKCmd(int enabled) { assert(enabled); RCC->BDCR |= RCC_BDCR_RTCEN; }
static UINT8 RTC_DisableSecondInterrupt(void) { ++seconds_disabled; return 1U; }
static UINT8 RTC_DisableAlarmInterrupt(void) { ++alarms_disabled; return 1U; }
static void RTC_AlarmConfig(void) { ++alarms; }
#define EXTI_Line17 (1U<<17)
#define RTCAlarm_IRQn 41U
#define RTC_IT_ALR 2U
#define RESET 0U
static struct { UINT32 IMR; } exti;
#define EXTI (&exti)
static volatile UINT8 s_rtc_wake;
static UINT8 exti_pending, nvic_pending, alarm_enabled;
static UINT32 alarm;
static void EXTI_ClearITPendingBit(UINT32 line) { assert(line==EXTI_Line17); exti_pending=0U; }
static void NVIC_ClearPendingIRQ(UINT32 irq) { assert(irq==RTCAlarm_IRQn); nvic_pending=0U; }
static UINT8 EXTI_GetITStatus(UINT32 line) { return (UINT8)((EXTI->IMR&line) && exti_pending); }
static void RTC_SetAlarm(UINT32 value) { assert(sync_ok); alarm=value; }
static void RTC_ITConfig(UINT16 irq, UINT8 enabled) { assert(irq==RTC_IT_ALR); alarm_enabled=enabled; }
/* RTC_INIT_SOURCE */
/* RTC_ALARM_SOURCE */

int main(void)
{
    unsigned reg;
    for (reg=1U; reg<=10U; ++reg) backup[reg]=(UINT16)(0x1000U+reg);
    backup[1]=RTC_BKP_DATA;
    RCC->BDCR=RCC_BDCR_RTCEN|RCC_BDCR_RTCSEL_LSE|RCC_BDCR_LSEON|RCC_BDCR_LSERDY;
    counter=123456U;
    assert(!Init_RTC() && !resets && counter==123456U);
    lsi_ok=1U;
    assert(Init_RTC() && resets==1U && counter==123456U && prescaler==39999U);
    assert(RCC->BDCR==(RCC_BDCR_RTCEN|RCC_BDCR_RTCSEL_LSI));
    for (reg=2U; reg<=10U; ++reg) assert(backup[reg]==0x1000U+reg);
    RCC->BDCR |= RCC_BDCR_LSEON|RCC_BDCR_LSERDY;
    ++counter;
    assert(Init_RTC() && resets==1U && counter==123457U && !(RCC->BDCR & 3U));
    BKP_DeInit();
    backup[4]=0x5346U;
    assert(Init_RTC() && resets==2U && backup[4]==0x5346U);
    assert(counter==50000U-TIME_ZOOM && prescaler==39999U && backup[1]==RTC_BKP_DATA);
    assert(alarms==3U && seconds_disabled==3U && alarms_disabled==3U);
    puts("PASS RTC clock: LSE migration preserves time/DR2-DR10, LSI reuse disables LSE, LSI failure keeps backup domain");
    counter=UINT32_MAX-1U;
    assert(RTC_ArmStopWakeup(3U) && alarm==1U && alarm_enabled &&
           (EXTI->IMR & EXTI_Line17) && !RTC_IsStopWakeup());
    EXTI->IMR|=1U<<12;
    exti_pending=nvic_pending=1U;
    RTCAlarm_IRQHandler();
    assert(RTC_IsStopWakeup() && !exti_pending);
    assert(RTC_DisableStopWakeup() && EXTI->IMR==(1U<<12) &&
           !RTC_IsStopWakeup() && !nvic_pending);
    sync_ok=0U; assert(!RTC_ArmStopWakeup(3U) && EXTI->IMR==(1U<<12));
    sync_ok=1U; write_ok=0U;
    assert(!RTC_ArmStopWakeup(3U) && EXTI->IMR==(1U<<12));
    puts("PASS RTC alarm: wrap, EXTI17 IRQ/clear, unrelated EXTI retained, synchronization/write failure avoids STOP");
    return 0;
}
