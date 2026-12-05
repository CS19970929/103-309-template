#include "IODrivers.h"

/* This product uses separate charge/discharge MOS, without precharge.
 * The caller runs the policy at the 200 ms sampling period.
 */
#define OCP_LOCK_EVENTS 3u
#define OCP_NORMAL_RESET_TICKS (120000u / 200u)

DriverElement Driver_Element;
DriverElement Driver_Element_last;

typedef struct
{
    uint16_t normal_ticks;
    uint8_t events;
    bool active;
} ocp_history_t;

static bool ocp_lock(ocp_history_t *history, bool fault)
{
    if (fault)
    {
        history->normal_ticks = 0;
        if (!history->active)
        {
            history->active = true;
            if (++history->events >= OCP_LOCK_EVENTS)
            {
                history->events = 0;
                return true;
            }
        }
    }
    else
    {
        history->active = false;
        if (history->events && ++history->normal_ticks >= OCP_NORMAL_RESET_TICKS)
        {
            history->normal_ticks = 0;
            history->events = 0;
        }
    }
    return false;
}

void Drivers_Ctrl(UINT8 enabled)
{
    static ocp_history_t chg_history, dsg_history;
    Fault_Flag fault = Driver_Element.Fault_Flag;
    bool common_block, chg_block, dsg_block;

    if (ocp_lock(&chg_history, fault.bits.b1IchgOcp != 0u))
    {
        Driver_Element.DriverForceExt.bits.b2_Force_MOS_CHG = FORCE_CLOSE_MODE;
        Driver_Element.MosRelay_Status.bits.b1_FuncOFF_Ocp_Ichg = 1u;
    }
    if (ocp_lock(&dsg_history, fault.bits.b1IdischgOcp != 0u))
    {
        Driver_Element.DriverForceExt.bits.b2_Force_MOS_DSG = FORCE_CLOSE_MODE;
        Driver_Element.MosRelay_Status.bits.b1_FuncOFF_Ocp_Idsg = 1u;
    }
    if (fault.bits.b1VcellDeltaBig)
        Driver_Element.MosRelay_Status.bits.b1_FuncOFF_Vdelta = 1u;

    common_block = !enabled || fault.bits.b1TempDeltaBig ||
        fault.bits.b1TmosOtp || fault.bits.b1VcellDeltaBig ||
        Driver_Element.DriverForceExt.bits.b2_DriverOFF_Flag == FORCE_CLOSE_MODE;
    chg_block = common_block || fault.bits.b1CellOvp || fault.bits.b1BatOvp ||
        fault.bits.b1PackOvp || fault.bits.b1IchgOcp ||
        fault.bits.b1CellChgOtp || fault.bits.b1CellChgUtp ||
        Driver_Element.DriverForceExt.bits.b2_Force_MOS_CHG == FORCE_CLOSE_MODE;
    dsg_block = common_block || fault.bits.b1CellUvp || fault.bits.b1BatUvp ||
        fault.bits.b1PackUvp || fault.bits.b1IdischgOcp ||
        fault.bits.b1CellDischgOtp || fault.bits.b1CellDischgUtp ||
        Driver_Element.DriverForceExt.bits.b2_Force_MOS_DSG == FORCE_CLOSE_MODE;

    /* An external open request must never override an active protection. */
    Driver_Element.MosRelay_Status.bits.b1Status_MOS_CHG =
        chg_block ? CLOSE_MODE : OPEN_MODE;
    Driver_Element.MosRelay_Status.bits.b1Status_MOS_DSG =
        dsg_block ? CLOSE_MODE : OPEN_MODE;
}

void InitDrivers_GPIO(GPIO_TypeDef *port, UINT16 pin, GPIO_Type type)
{
    (void)port;
    (void)pin;
    (void)type;
    Driver_Element.DriverForceExt.all = 0;
}
