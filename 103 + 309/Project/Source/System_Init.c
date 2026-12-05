#include "main.h"

volatile union SYS_TIME g_st_SysTimeFlag;
static volatile uint32_t system_ms;
struct CBC_ELEMENT CBC_Element;

UINT8 g_u81msCnt = 0;
UINT8 g_u810msClockCnt = 0;
UINT8 g_u81msClockCnt = 0;

UINT8 gu8_200msCnt = 0;
UINT8 gu8_200msAccClock_Flag = 0;
UINT8 gu8_200msAccClock_Flag2 = 0;
UINT8 gu8_1000msAccClock_Flag = 0;

static UINT8 fac_us = 0; // us延时倍乘数
static UINT16 fac_ms = 0;

// 使用LSI
void Init_IWDG(void)
{
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE); // 使能PWR外设时钟，待机模式，RTC，看门狗
	IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);		// 打开独立看门狗寄存器操作权限
#ifndef __FUNC_RTC__
	IWDG_SetPrescaler(IWDG_Prescaler_64); // 预分频系数
	IWDG_SetReload(800);				  // 设置重载计数值，k = Xms / (1 / (40KHz/64)) = X/64*40; 4096最高
#else
	IWDG_SetPrescaler(IWDG_Prescaler_256); // 预分频系数
	IWDG_SetReload(0x0FFF);				   // 设置重载计数值，k = Xms / (1 / (40KHz/64)) = X/64*40; 4096最高
										   // 800——1.28s，80——128ms
#endif															// 设置重载计数值，k = Xms / (1 / (40KHz/64)) = X/64*40; 4096最高
																// 800——1.28s，80——128ms
	IWDG_ReloadCounter();										// 喂狗
	IWDG_Enable();												// 使能IWDG
	DBGMCU->CR |= ((uint32_t)0x00000100); /* Debug IWDG Stop */ // STlink使用
	DBGMCU->CR |= ((uint32_t)0x00000200);						/* Debug WWDG Stop */
}

// 关于NVIC_PriorityGroupConfig这个函数
// https://blog.csdn.net/zhuminzeng/article/details/8880138
// 第0组：所有4位用于指定响应优先级
// 第1组：最高1位用于指定抢占式优先级，最低3位用于指定响应优先级
void InitNVIC(void)
{
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1); // 中断嵌套设计
}

// 非PCLK1(最大36MHz)，所以为72MHz
void InitTimer(void)
{
	RCC_ClocksTypeDef clocks;
	uint32_t timer_clock;
	TIM_TimeBaseInitTypeDef TIM_TimeBaseStructure;
	NVIC_InitTypeDef NVIC_InitStructure;

	RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE); // 时钟3使能

	// 定时器TIM3初始化
	RCC_GetClocksFreq(&clocks);
	timer_clock = clocks.PCLK1_Frequency;
	if (clocks.PCLK1_Frequency != clocks.HCLK_Frequency)
		timer_clock *= 2u;
	TIM_TimeBaseStructure.TIM_Prescaler = (uint16_t)(timer_clock / 1000000u - 1u);
	TIM_TimeBaseStructure.TIM_Period = 999u;
	TIM_TimeBaseStructure.TIM_ClockDivision = TIM_CKD_DIV1;		// 设置时钟分割:TDTS = Tck_tim——时钟分频
	TIM_TimeBaseStructure.TIM_CounterMode = TIM_CounterMode_Up; // TIM向上计数模式
																// 我看了，向下计数是从自动装载值递减至0，向上计数是从0增加至装载值，也就是说在中断时间上没什么区别
	TIM_TimeBaseInit(TIM3, &TIM_TimeBaseStructure); // 根据指定的参数初始化TIMx的时间基数单位
	TIM_ClearITPendingBit(TIM3, TIM_IT_Update);		// 清除更新中断请求位，据说这个能防止打开中断瞬间立刻进入中断函数
	TIM_ITConfig(TIM3, TIM_IT_Update, ENABLE);		// 使能指定的TIM3中断,允许更新中断

	/*	TIM3 中断嵌套设计*/
	NVIC_InitStructure.NVIC_IRQChannel = TIM3_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0; // 先占优先级0级
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 3;		  // 从优先级3级
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);

	TIM_Cmd(TIM3, ENABLE); // 使能TIMx
}

/*
HCLK即SYSCLK分频得来（在此未分频），即HCLK==SystemCoreClock
SysTick时钟是HCLK8分频，即SysTick时钟频率==HCLK/8==SystemCoreClock/8
*/
void InitDelay(void)
{
	SysTick->CTRL &= ~(1 << 2);			// 1=内核时钟(FCLK)       0=外部时钟源(STCLK)
	fac_us = SystemCoreClock / 8000000; // SysTick时钟是SYSCLK 8分频，即SysTick时钟频率=SYSCLK/8，1us要计的个数为还得/1MHz
	fac_ms = (INT16)fac_us * 1000;		// 每个ms需要的systick时钟数
}

void __delay_us(UINT32 nus)
{
	UINT32 temp;
	SysTick->LOAD = nus * fac_us;			  // 时间加载
	SysTick->VAL = 0x00;					  // 清空计数器
	SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk; // 开始倒数
	do
	{
		temp = SysTick->CTRL;
	} while ((temp & 0x01) && !(temp & (1 << 16))); // 等待时间到达
	SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk; // 关闭计数器
	SysTick->VAL = 0X00;					   // 清空计数器
}

// 注意nms的范围
// SysTick->LOAD为24位寄存器,所以,最大延时为:
// nms<=2^24*8*1000/SYSCLK = 2^24/fac_ms
// SYSCLK单位为Hz,nms单位为ms
// 对72M条件下,nms<=1864
// 48M为nms<=2^24/6000 = 2796
// 意思就是2^24次计数对应时间长度(基于HCLK/8   )
void __delay_ms(UINT16 nms)
{
	UINT32 temp;
	SysTick->LOAD = (UINT32)nms * fac_ms;	  // 时间加载(SysTick->LOAD为24bit)
	SysTick->VAL = 0x00;					  // 清空计数器
	SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk; // 开始倒数
	do
	{
		temp = SysTick->CTRL;
		Feed_IWatchDog;
	} while ((temp & 0x01) && !(temp & (1 << 16))); // 等待时间到达
	SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk; // 关闭计数器
	SysTick->VAL = 0X00;					   // 清空计数器
}

static UINT8 period_due(uint32_t now, uint32_t *last, uint32_t period)
{
    uint32_t elapsed = now - *last;
    if (elapsed < period)
        return 0;
    *last = now - elapsed % period;
    return 1;
}

void App_SysTime(void)
{
    static uint32_t t1, t10, t50, t100, t200, t1000;
    uint32_t now = system_ms;
    UINT8 p10 = period_due(now, &t10, 10u);
    UINT8 p200 = period_due(now, &t200, 200u);
    UINT8 p1000 = period_due(now, &t1000, 1000u);

    g_st_SysTimeFlag.all = 0;
    g_st_SysTimeFlag.bits.b1Sys1msFlag = period_due(now, &t1, 1u);
    g_st_SysTimeFlag.bits.b1Sys10msFlag1 = p10;
    g_st_SysTimeFlag.bits.b1Sys10msFlag2 = p10;
    g_st_SysTimeFlag.bits.b1Sys10msFlag3 = p10;
    g_st_SysTimeFlag.bits.b1Sys10msFlag4 = p10;
    g_st_SysTimeFlag.bits.b1Sys10msFlag5 = p10;
    g_st_SysTimeFlag.bits.b1Sys50msFlag = period_due(now, &t50, 50u);
    g_st_SysTimeFlag.bits.b1Sys100msFlag = period_due(now, &t100, 100u);
    g_st_SysTimeFlag.bits.b1Sys200msFlag1 = p200;
    g_st_SysTimeFlag.bits.b1Sys200msFlag2 = p200;
    g_st_SysTimeFlag.bits.b1Sys200msFlag3 = p200;
    g_st_SysTimeFlag.bits.b1Sys200msFlag4 = p200;
    g_st_SysTimeFlag.bits.b1Sys200msFlag5 = p200;
    g_st_SysTimeFlag.bits.b1Sys1000msFlag1 = p1000;
    g_st_SysTimeFlag.bits.b1Sys1000msFlag2 = p1000;
    g_st_SysTimeFlag.bits.b1Sys1000msFlag3 = p1000;
    if (p200)
        gu8_200msAccClock_Flag = gu8_200msAccClock_Flag2 = 1;
    if (p1000)
        gu8_1000msAccClock_Flag = 1;
}

void IWDG_Feed(void)
{
	IWDG_ReloadCounter();
}

// 定时器3中断服务程序
void TIM3_IRQHandler(void)
{
    if (TIM_GetITStatus(TIM3, TIM_IT_Update) != RESET)
    {
        TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
        ++system_ms;
    }
}
