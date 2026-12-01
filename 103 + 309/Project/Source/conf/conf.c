// #include "conf.h"
#include "main.h"

Time_T sys_time = {
    .time_enter_rtc = 5,
    .power_on = false,
};

#define CONF_APB2_GPIO_CLOCKS (RCC_APB2Periph_GPIOA | \
                               RCC_APB2Periph_GPIOB | \
                               RCC_APB2Periph_GPIOC | \
                               RCC_APB2Periph_GPIOD | \
                               RCC_APB2Periph_GPIOE)
#define CONF_APB2_IO_CLOCKS (RCC_APB2Periph_AFIO | CONF_APB2_GPIO_CLOCKS)
#define CONF_APB2_WAKEUP_CLOCKS (RCC_APB2Periph_AFIO | \
                                 RCC_APB2Periph_GPIOA | \
                                 RCC_APB2Periph_GPIOB | \
                                 RCC_APB2Periph_GPIOC)
#define RTC_COMM_POWER_SETTLE_MS 10U
#define RTC_COMM_IDLE_STABLE_MS 3U

static GPIO_TypeDef * const s_gpio_ports[] = { GPIOA, GPIOB, GPIOC, GPIOD, GPIOE };
static const uint8_t s_gpio_port_sources[] = {
    GPIO_PortSourceGPIOA, GPIO_PortSourceGPIOB, GPIO_PortSourceGPIOC,
    GPIO_PortSourceGPIOD, GPIO_PortSourceGPIOE
};

static void Conf_InitGpioMode(GPIO_TypeDef *gpio, uint16_t pin,
                              GPIOMode_TypeDef mode, GPIOSpeed_TypeDef speed)
{
    GPIO_InitTypeDef config;

    config.GPIO_Pin = pin;
    config.GPIO_Mode = mode;
    config.GPIO_Speed = speed;
    GPIO_Init(gpio, &config);
}

void Board_EnableIrq(const BoardIrqConfig *config)
{
    NVIC_InitTypeDef nvic;

    nvic.NVIC_IRQChannel = config->channel;
    nvic.NVIC_IRQChannelPreemptionPriority = config->preemption_priority;
    nvic.NVIC_IRQChannelSubPriority = config->sub_priority;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
}

void Board_InitIoGroup(BoardIoGroup group)
{
    uint32_t i;

    RCC_APB2PeriphClockCmd(CONF_APB2_GPIO_CLOCKS, ENABLE);
    /* Preload ALL power latches before enabling any output in the group. */
    for (i = 0U; i < BOARD_IO_COUNT; ++i) {
        const BoardIoConfig *io = &g_board_io[i];
        if (io->init_group == group &&
            (io->initial_level == BOARD_LOW_BEFORE_MODE ||
             io->initial_level == BOARD_HIGH_BEFORE_MODE)) {
            GPIO_WriteBit(io->gpio, BOARD_IO_PIN(i),
                io->initial_level == BOARD_HIGH_BEFORE_MODE ? Bit_SET : Bit_RESET);
        }
    }
    for (i = 0U; i < BOARD_IO_COUNT; ++i) {
        const BoardIoConfig *io = &g_board_io[i];
        if (io->init_group == group) {
            Conf_InitGpioMode(io->gpio, BOARD_IO_PIN(i), io->mode, io->speed);
        }
    }
    /* AFE CTL and software I2C retain their existing mode-before-level order. */
    for (i = 0U; i < sizeof(s_gpio_ports) / sizeof(s_gpio_ports[0]); ++i) {
        uint32_t id;
        uint16_t high_pins = 0U;
        uint16_t low_pins = 0U;
        for (id = 0U; id < BOARD_IO_COUNT; ++id) {
            const BoardIoConfig *io = &g_board_io[id];
            if (io->init_group == group && io->gpio == s_gpio_ports[i]) {
                if (io->initial_level == BOARD_HIGH_AFTER_MODE) high_pins |= BOARD_IO_PIN(id);
                if (io->initial_level == BOARD_LOW_AFTER_MODE) low_pins |= BOARD_IO_PIN(id);
            }
        }
        if (high_pins != 0U) GPIO_SetBits(s_gpio_ports[i], high_pins);
        if (low_pins != 0U) GPIO_ResetBits(s_gpio_ports[i], low_pins);
    }
}

static uint32_t Conf_WakeupLine(BoardWakeupId id)
{
    return BOARD_IO_PIN(g_board_wakeup[id].io);
}

static void Conf_InitWakeupInputExti(const BoardWakeupConfig *config, FunctionalState enabled)
{
    const BoardIoConfig *io = &g_board_io[config->io];
    EXTI_InitTypeDef exti;
    uint32_t i;

    /* AFIO source is selected from the same port as the GPIO row. */
    for (i = 0U; i < sizeof(s_gpio_ports) / sizeof(s_gpio_ports[0]); ++i) {
        if (s_gpio_ports[i] == io->gpio) {
            Conf_InitGpioMode(io->gpio, BOARD_IO_PIN(config->io), io->mode, io->speed);
            GPIO_EXTILineConfig(s_gpio_port_sources[i], io->pin_source);
            exti.EXTI_Line = BOARD_IO_PIN(config->io);
            exti.EXTI_Mode = EXTI_Mode_Interrupt;
            exti.EXTI_Trigger = config->trigger;
            exti.EXTI_LineCmd = enabled;
            EXTI_Init(&exti);
            Board_EnableIrq(&config->irq);
            return;
        }
    }
}

static void LowPower_ConfigWakeupExti(uint32_t line, EXTITrigger_TypeDef trigger, FunctionalState cmd)
{
    EXTI_InitTypeDef exti;

    exti.EXTI_Line = line;
    exti.EXTI_Mode = EXTI_Mode_Interrupt;
    exti.EXTI_Trigger = trigger;
    exti.EXTI_LineCmd = cmd;
    EXTI_Init(&exti);
}

static void Conf_SetPortsAnalog(uint8_t keep_mask)
{
    uint32_t port;
    uint32_t i;

    for (port = 0U; port < sizeof(s_gpio_ports) / sizeof(s_gpio_ports[0]); ++port) {
        uint16_t pins = GPIO_Pin_All;
        for (i = 0U; i < BOARD_IO_COUNT; ++i) {
            if (g_board_io[i].gpio == s_gpio_ports[port] &&
                (g_board_io[i].stop_keep & keep_mask) != 0U) {
                pins &= (uint16_t)~BOARD_IO_PIN(i);
            }
        }
        if (pins != 0U) Conf_InitGpioMode(s_gpio_ports[port], pins, GPIO_Mode_AIN, GPIO_Speed_2MHz);
    }
}

static void Conf_PrepareStopEntry(void)
{
    Sci_StopForLowPower();
    Fault_PauseMeasurements();
    ADC_StopForLowPower();
}

void LowPower_ClearWakeupPending(void)
{
    EXTI_ClearITPendingBit(Conf_WakeupLine(BOARD_WAKE_CHARGER));
    EXTI_ClearITPendingBit(Conf_WakeupLine(BOARD_WAKE_SWITCH));
    EXTI_ClearITPendingBit(Conf_WakeupLine(BOARD_WAKE_CMNT));
    EXTI_ClearITPendingBit(EXTI_Line13);
    NVIC_ClearPendingIRQ(EXTI0_IRQn);
    NVIC_ClearPendingIRQ(EXTI3_IRQn);
    NVIC_ClearPendingIRQ(EXTI9_5_IRQn);
    NVIC_ClearPendingIRQ(EXTI15_10_IRQn);
}

static void Conf_MaskUartWakeup(void)
{
    uint32_t lines = BOARD_IO_PIN(BOARD_IO_UART1_RX) | BOARD_IO_PIN(BOARD_IO_UART2_RX);
    LowPower_ConfigWakeupExti(lines, EXTI_Trigger_Falling, DISABLE);
    EXTI_ClearITPendingBit(lines);
}

void LowPower_DisableWakeupExti(void)
{
    Conf_MaskUartWakeup();
    LowPower_ConfigWakeupExti(Conf_WakeupLine(BOARD_WAKE_CHARGER), EXTI_Trigger_Falling, DISABLE);
    LowPower_ConfigWakeupExti(Conf_WakeupLine(BOARD_WAKE_SWITCH), EXTI_Trigger_Falling, DISABLE);
    LowPower_ConfigWakeupExti(Conf_WakeupLine(BOARD_WAKE_CMNT), EXTI_Trigger_Rising, DISABLE);
    LowPower_ConfigWakeupExti(EXTI_Line13, EXTI_Trigger_Rising, DISABLE);
    LowPower_ConfigWakeupExti(EXTI_Line17, EXTI_Trigger_Rising, DISABLE);
    LowPower_ClearWakeupPending();
}

void InitIO_rtc(void)
{
    RCC_APB2PeriphClockCmd(CONF_APB2_IO_CLOCKS, ENABLE);
    Board_InitIoGroup(BOARD_INIT_RUN_SHARED);
    Board_InitIoGroup(BOARD_INIT_POWER);
    Board_InitIoGroup(BOARD_INIT_AFE_PRO);
}

void InitIO(void)
{
    RCC_APB2PeriphClockCmd(CONF_APB2_IO_CLOCKS, ENABLE);
    Board_InitIoGroup(BOARD_INIT_AFE_PRO);
    Board_InitIoGroup(BOARD_INIT_AFE_CONTROL);
    Board_InitIoGroup(BOARD_INIT_RUN_SHARED);
    Board_InitIoGroup(BOARD_INIT_POWER);
    Board_InitIoGroup(BOARD_INIT_DEBUG_LED);
}

void InitWakeUp_Base(void)
{
    RCC_APB2PeriphClockCmd(CONF_APB2_WAKEUP_CLOCKS, ENABLE);
    jtag_disableAndConfIO();
    Conf_InitWakeupInputExti(&g_board_wakeup[BOARD_WAKE_CHARGER], ENABLE);
    Conf_InitWakeupInputExti(&g_board_wakeup[BOARD_WAKE_SWITCH], ENABLE);
}

void InitWakeUp_RTCMode(void)
{
    InitWakeUp_Base();
    LowPower_ConfigWakeupExti(Conf_WakeupLine(BOARD_WAKE_SWITCH), EXTI_Trigger_Falling, ENABLE);
    Conf_InitWakeupInputExti(&g_board_wakeup[BOARD_WAKE_CMNT], DISABLE);
    /* PB12 pulses high for several milliseconds after the rails turn off. */
    __delay_ms(RTC_COMM_POWER_SETTLE_MS);
}

static void Conf_ArmRtcCommIfIdle(void)
{
    const BoardWakeupConfig *wake = &g_board_wakeup[BOARD_WAKE_CMNT];
    const uint16_t pin = BOARD_IO_PIN(wake->io);
    GPIO_TypeDef *gpio = BOARD_IO_GPIO(wake->io);
    uint8_t elapsed;

    if (EXTI->IMR & pin) return;
    /* A held or unstable line stays masked; the next RTC cycle can retry. */
    for (elapsed=0U; elapsed<RTC_COMM_IDLE_STABLE_MS; ++elapsed) {
        if (GPIO_ReadInputDataBit(gpio, pin)!=Bit_RESET) return;
        __delay_ms(1U);
    }
    if (GPIO_ReadInputDataBit(gpio, pin)!=Bit_RESET) return;
    EXTI_ClearITPendingBit(pin);
    LowPower_ConfigWakeupExti(pin, wake->trigger, ENABLE);
}

void InitWakeUp_DeepMode(void)
{
    InitWakeUp_Base();
}

void IOstatus_Base(void)
{
    RCC_APB2PeriphClockCmd(CONF_APB2_GPIO_CLOCKS, ENABLE);
    Conf_SetPortsAnalog(BOARD_KEEP_DEEP);
    Conf_PrepareStopEntry();
}

void IOstatus_RTCMode(void)
{
    RCC_APB2PeriphClockCmd(CONF_APB2_GPIO_CLOCKS, ENABLE);
    /* RX can fall while the unpowered transceiver discharges. */
    Conf_MaskUartWakeup();
    LowPower_ConfigWakeupExti(Conf_WakeupLine(BOARD_WAKE_CMNT), EXTI_Trigger_Rising, DISABLE);
    Conf_PrepareStopEntry();
    Conf_SetPortsAnalog(g_stLowPowerRtcStatus.mode == NORMAL_MODE ?
        BOARD_KEEP_NORMAL : BOARD_KEEP_HICCUP);
    /* Release the USART pins before cutting both RS485 supply controls. */
    GPIO_ResetBits(GPIO_M_STB, PIN_M_STB);
    GPIO_SetBits(GPIO_CMNT_EN, PIN_CMNT_EN);
    GPIO_SetBits(BOARD_IO_GPIO(BOARD_IO_PWSV_CTR), BOARD_IO_PIN(BOARD_IO_PWSV_CTR));
}

void IOstatus_DeepMode(void)
{
    const BoardIoConfig *cmnt = &g_board_io[BOARD_IO_CMNT_EN];

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    GPIO_SetBits(cmnt->gpio, PIN_CMNT_EN);
    Conf_InitGpioMode(cmnt->gpio, PIN_CMNT_EN, cmnt->mode, cmnt->speed);
    IOstatus_Base();
}

void Sys_StopMode(void)
{
    UINT32 primask = __get_PRIMASK();
    if (g_stLowPowerRtcStatus.mode==HICCUP_MODE && g_irq_t==NO_IRQ)
        Conf_ArmRtcCommIfIdle();
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    TIM_Cmd(TIM3, DISABLE);
    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, DISABLE);
    NVIC_ClearPendingIRQ(TIM3_IRQn);

    __disable_irq();
    /* A serviced wake skips WFI; a pending wake can still release WFI. */
    if (!g_stLowPowerRtcStatus.comm_wakeup && g_irq_t == NO_IRQ && !RTC_IsStopWakeup()) {
        PWR_EnterSTOPMode(PWR_Regulator_LowPower, PWR_STOPEntry_WFI);
    }

    cpu_frequency_conf();
    if (primask == 0U) __enable_irq();
}

void InitRunAfterStopWakeup(void)
{
    InitDelay();
    InitIO_rtc();

    ADC_StopForLowPower();

    USART_DeInit(USART1);
    USART_DeInit(USART2);

    InitTimer();
    InitUSART_CommonUpper();
    InitADC();

    /* Wakeup EXTI is configured only when entering STOP. Keeping it armed in
       run mode can leave stale pending bits for the next low-power cycle. */

    initAFE1_IIC();
}
