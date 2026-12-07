#include "main.h"
#include "rtc_sleep_afe_port.h"

void Fault_ChangeToMCU(void);
void DataLoad_CellVolt(void);
void DataLoad_CellVoltMaxMinFind(void);
void DataLoad_Temperature(void);
void DataLoad_TemperatureMaxMinFind(void);
void DataLoad_Current(void);

UINT8 RtcSleep_AfePortUpdateRtcData(void)
{
    if (AFE_ReadSample()) return 0U;
    DataLoad_CellVolt();
    DataLoad_CellVoltMaxMinFind();
    DataLoad_Temperature();
    DataLoad_TemperatureMaxMinFind();
    DataLoad_Current();
    return 1U;
}

UINT8 RtcSleep_AfePortHasCurrentWake(enum irqWakeup *source)
{
    INT32 ma = AfeCurrent_GetCurrent_mA();
    UINT8 active = ma >= CURRENT_DEADBAND_MA || ma <= -(INT32)CURRENT_DEADBAND_MA;
    if (source) *source = active ? current_wake : NO_IRQ;
    return active;
}

UINT8 RtcSleep_AfePortHasAfeWake(enum irqWakeup *source)
{
    UINT8 active = 1U;
    if (App_SH367309_Monitor()) {
        active = g_stCellInfoReport.unMdlFault_Third.all != 0U ||
                 g_stCellInfoReport.unMdlFault_Second.all != 0U ||
                 SH367309_Reg_Store.REG_BSTATUS1.bits.SC;
    }
    if (source) *source = active ? error_wake : NO_IRQ;
    return active;
}
