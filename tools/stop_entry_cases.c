/* Exercise the real entry around serviced and pending EXTI events. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t UINT32;

#define RCC_APB1Periph_PWR 1
#define RCC_APB1Periph_TIM3 2
#define TIM3 3
#define TIM_IT_Update 1
#define TIM3_IRQn 4
#define ENABLE 1
#define DISABLE 0
#define PWR_Regulator_LowPower 1
#define PWR_STOPEntry_WFI 1

static int irq_masked, inject_edge, wake_pending, rtc_wake, stop_calls, barriers;
static void RCC_APB1PeriphClockCmd(int peripheral,int state) {}
static void TIM_Cmd(int timer,int state) {}
static void TIM_ClearITPendingBit(int timer,int flags) {}
static void NVIC_ClearPendingIRQ(int irq) {
    assert(irq==TIM3_IRQn);
    if (inject_edge) wake_pending=1;
}
static int Power_WakePending(void) { return wake_pending; }
static int RTC_IsStopWakeup(void) { return rtc_wake; }
static UINT32 __get_PRIMASK(void) { return (UINT32)irq_masked; }
static void __disable_irq(void) { irq_masked=1; }
static void __enable_irq(void) { irq_masked=0; }
static void __DSB(void) { assert(irq_masked); ++barriers; }
static void PWR_EnterSTOPMode(int regulator,int entry) {
    assert(irq_masked && !wake_pending && barriers==1);
    ++stop_calls;
}
/* STOP_ENTRY_SOURCE */
int main(void) {
    int before_entry, during_prepare;
    for (before_entry=0;before_entry<=1;++before_entry) {
        for (during_prepare=0;during_prepare<=1;++during_prepare) {
            wake_pending=before_entry;
            inject_edge=during_prepare;
            irq_masked=stop_calls=barriers=0;
            Sys_StopMode();
            assert(stop_calls==!(before_entry || during_prepare) && barriers==stop_calls);
            assert(!irq_masked && wake_pending==(before_entry || during_prepare));
        }
    }
    wake_pending=inject_edge=stop_calls=barriers=0;
    rtc_wake=irq_masked=1;
    Sys_StopMode();
    assert(!stop_calls && !barriers && irq_masked);
    puts("PASS STOP entry: early and late wake flags skip WFI; PRIMASK and default HSI path preserved");
    return 0;
}
