/* Real communication EXTI handlers and USART restart, no hardware I/O. */
static UINT32 exti_pending;
static UINT8 wake_events;
#define RESET 0
#define EXTI_Line3 (1U<<3)
#define EXTI_Line5 (1U<<5)
#define EXTI_Line6 (1U<<6)
#define EXTI_Line7 (1U<<7)
#define EXTI_Line9 (1U<<9)
#define EXTI_Line12 (1U<<12)
#define EXTI_Line13 (1U<<13)
static int EXTI_GetITStatus(UINT32 line)
{
    return (exti_pending & line & (EXTI_Line9 | EXTI_Line12)) != 0U;
}
static void EXTI_ClearITPendingBit(UINT32 line) { exti_pending &= ~line; }
void Power_RecordWake(UINT8 event) { wake_events |= event; }
/* REAL_WAKE_IRQS */

static void test_wake_paths(void)
{
    int i, mode, before, activity;
    UINT8 b[251], bad[8];
    clock_step=0U;
    for (mode=1;mode<=3;++mode)
    {
        assert(StorageFlash_SetBaudMode((UINT16)mode));
        InitUSART_CommonUpper();
        receive(&s_port1,0x01U); /* First bytes can be lost around STOP. */
        Sci_StopForLowPower();
        before=writes;
        activity=comm_activity;

        wake_events=0U;
        exti_pending=EXTI_Line3|EXTI_Line7;
        EXTI3_IRQHandler(); EXTI9_5_IRQHandler();
        assert(!wake_events && !exti_pending);
        exti_pending=EXTI_Line12|EXTI_Line9;
        EXTI15_10_IRQHandler(); EXTI9_5_IRQHandler();
        assert(wake_events==(POWER_WAKE_RS485|POWER_WAKE_KEY));
        assert(!exti_pending && writes==before && comm_activity==activity);

        InitUSART_CommonUpper(); App_CommonUpper();
        assert(writes==before && !s_port1.tx_length && !s_port2.tx_length);
        for (i=0;i<2;++i)
        {
            struct SCI_PORT *port=i ? &s_port2 : &s_port1;
            clock_us+=1000000U;
            request(port,data1_request,7); App_CommonUpper(); assert(transmit(port,b)==43);
            modbus_request(bad,1,6,0x1102,7); bad[7]^=1U;
            request(port,bad,8); clock_us+=Sci_FrameGapUs(port)+SCI_CLOCK_STEP_US;
            App_CommonUpper(); assert(writes==before && !port->tx_length);
            quiet(port);
        }
    }
    puts("PASS STOP edges: PB12 and key both latch; PA3/PB7 are masked; partial frames discarded across each baud mode");
}
