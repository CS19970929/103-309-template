#include "main.h"
#include <stdint.h>
#include <string.h>

#define SOC_TICK_MS 200U
#define SOC_MAMS_PER_AS10 100000L
#define SOC_DEFAULT_PERCENT 60U
#define SOC_TIME_CURRENT_MIN_MA 200L
#define SOC_TIME_UNKNOWN_MINUTES 0xFFFFU
#define SOC_TIME_MAX_MINUTES 0xFFFEU
#define SOC_CELL_MAX_MV 5000U
#define SOC_ENDPOINT_CURRENT_MA 100L
#define SOC_FULL_STEP_DIVISOR 500U  /* 1% per second at five samples per second. */
#define SOC_EMPTY_STEP_DIVISOR 5000U /* 1% per ten seconds. */
enum {
    SOC_FULL_IDLE,
    SOC_FULL_SEEN,
    SOC_FULL_CONFIRMED
};

/* Capacity uses 0.1 A*s; only this module owns the integrator and remainder. */
typedef struct {
    UINT32 full_as10;
    UINT32 now_as10;
    UINT32 cycle_x100;
    UINT32 passed_as10;
    int32_t remainder_mams;
    UINT8 full_state;
} SOC_STATE;
static SOC_STATE s_soc;
static void soc_publish_report(void);

void SOC_PauseCalibration(void)
{
    if (s_soc.full_state == SOC_FULL_SEEN)
        s_soc.full_state = SOC_FULL_IDLE;
}

void SOC_ResetVoltageCalibration(void)
{
    s_soc.full_state = SOC_FULL_IDLE;
}

void SOC_NotifyOverdischarge(void)
{
    /* Hardware protection is independent of this confirmed capacity anchor. */
    s_soc.now_as10 = 0U;
    s_soc.remainder_mams = 0;
    SOC_ResetVoltageCalibration();
    soc_publish_report();
}

static UINT8 soc_percent(void)
{
    if (s_soc.full_as10 == 0U) return 0U;
    return (UINT8)(((uint64_t)s_soc.now_as10 * 100U + s_soc.full_as10 / 2U) /
                   s_soc.full_as10);
}

static UINT16 soc_capacity_ah100(UINT32 capacity_as10)
{
    UINT32 value = (capacity_as10 + 180U) / 360U;
    return value > 0xFFFFU ? 0xFFFFU : (UINT16)value;
}

static void soc_publish_report(void)
{
    UINT32 cycles = s_soc.cycle_x100 / 100U;
    g_stCellInfoReport.SocElement.u16Soc = soc_percent();
    /* Keep the historical cycle-based SOH estimate separate from SOC capacity. */
    g_stCellInfoReport.SocElement.u16Soh = cycles / 100U >= 20U ?
        80U : (UINT16)(100U - cycles / 100U);
    g_stCellInfoReport.SocElement.u16CapacityNow = soc_capacity_ah100(s_soc.now_as10);
    g_stCellInfoReport.SocElement.u16CapacityFull = soc_capacity_ah100(s_soc.full_as10);
    g_stCellInfoReport.SocElement.u16CapacityFactory = soc_capacity_ah100(s_soc.full_as10);
    g_stCellInfoReport.SocElement.u16Cycle_times = cycles > 0xFFFFU ? 0xFFFFU : (UINT16)cycles;
}

UINT8 SOC_SaveSnapshot(void)
{
    STORAGE_FLASH_SOC_DATA data;
    if (!s_soc.full_as10) return 0U;
    data.remaining_as10=s_soc.now_as10;
    data.basis_as10=s_soc.full_as10;
    data.cycles_x100=s_soc.cycle_x100;
    data.discharged_remainder_as10=s_soc.passed_as10;
    return StorageFlash_SaveSocData(&data);
}

void InitData_SOC(void)
{
    STORAGE_FLASH_SOC_DATA data;
    memset(&s_soc,0,sizeof(s_soc));
    s_soc.full_as10=(UINT32)OtherElement.u16Soc_Ah*3600U;
#if defined(LIFEPO)
    s_soc.cycle_x100=300U;
#else
    s_soc.cycle_x100=100U;
#endif
    s_soc.now_as10=(UINT32)((uint64_t)s_soc.full_as10*SOC_DEFAULT_PERCENT/100U);
    if (s_soc.full_as10 && StorageFlash_LoadSocData(&data)) {
        s_soc.now_as10=(UINT32)((uint64_t)data.remaining_as10*s_soc.full_as10/data.basis_as10);
        s_soc.cycle_x100=data.cycles_x100;
        s_soc.passed_as10=(UINT32)(((uint64_t)data.discharged_remainder_as10*
            s_soc.full_as10/data.basis_as10) % (s_soc.full_as10/100U));
    }
    soc_publish_report();
}

UINT8 SOC_SetCycles(UINT16 whole_cycles)
{
    UINT32 previous_cycles=s_soc.cycle_x100, previous_passed=s_soc.passed_as10;
    if (!s_soc.full_as10) return 0U;
    s_soc.cycle_x100=(UINT32)whole_cycles*100U;
    s_soc.passed_as10=0U;
    if (!SOC_SaveSnapshot()) {
        s_soc.cycle_x100=previous_cycles;
        s_soc.passed_as10=previous_passed;
        return 0U;
    }
    soc_publish_report();
    return 1U;
}

UINT8 SOC_RequestSetOnce(UINT8 percent)
{
    SOC_STATE previous = s_soc;
    if (percent > 100U || s_soc.full_as10 == 0U) return 0U;
    /* An explicit host command is one of the two authorized SOC jumps.
     * Only acknowledge when the new precise capacity has been committed. */
    s_soc.now_as10 = (UINT32)((uint64_t)s_soc.full_as10 * percent / 100U);
    s_soc.remainder_mams = 0;
    SOC_ResetVoltageCalibration();
    if (!SOC_SaveSnapshot()) {
        s_soc = previous;
        return 0U;
    }
    soc_publish_report();
    return 1U;
}

void SOC_ApplyCapacity(void)
{
    UINT32 full = (UINT32)OtherElement.u16Soc_Ah * 3600U;
    if (full == 0U) return;
    if (s_soc.full_as10 != 0U) {
        s_soc.now_as10 = (UINT32)((uint64_t)s_soc.now_as10 * full / s_soc.full_as10);
        s_soc.passed_as10 = (UINT32)((uint64_t)s_soc.passed_as10 * full / s_soc.full_as10);
    } else {
        s_soc.now_as10 = (UINT32)((uint64_t)full * SOC_DEFAULT_PERCENT / 100U);
    }
    s_soc.full_as10 = full;
    s_soc.remainder_mams = 0;
    SOC_PauseCalibration();
    soc_publish_report();
}

static void soc_integrate_current(int32_t current_ma)
{
    int64_t total_mams = (int64_t)current_ma * SOC_TICK_MS + s_soc.remainder_mams;
    int32_t delta_as10 = (int32_t)(total_mams / SOC_MAMS_PER_AS10);
    int64_t capacity;
    s_soc.remainder_mams = (int32_t)(total_mams % SOC_MAMS_PER_AS10);
    if (delta_as10 == 0) return;
    if (delta_as10 < 0) {
        UINT32 unit = s_soc.full_as10 / 100U;
        UINT32 steps;
        s_soc.passed_as10 += (UINT32)(-(int64_t)delta_as10);
        steps = s_soc.passed_as10 / unit;
        s_soc.passed_as10 %= unit;
        s_soc.cycle_x100 = UINT32_MAX - s_soc.cycle_x100 < steps ?
            UINT32_MAX : s_soc.cycle_x100 + steps;
    }
    capacity = (int64_t)s_soc.now_as10 + delta_as10;
    if (capacity <= 0) {
        capacity = 0;
        s_soc.remainder_mams = 0;
    } else if (capacity >= s_soc.full_as10) {
        capacity = s_soc.full_as10;
        s_soc.remainder_mams = 0;
    }
    s_soc.now_as10 = (UINT32)capacity;
}

UINT8 SOC_HasPendingFull(void)
{
    return (UINT8)(s_soc.full_state == SOC_FULL_CONFIRMED);
}

void App_SOC(UINT8 sample_valid)
{
    INT32 current_ma;
    UINT32 step;
    UINT16 min_mv = g_stCellInfoReport.u16VCellMin;
    UINT16 max_mv = g_stCellInfoReport.u16VCellMax;

    if (!sample_valid || !s_soc.full_as10)
    {
        SOC_PauseCalibration();
        return;
    }
    current_ma = AfeCurrent_GetCurrent_mA();
    soc_integrate_current(current_ma);

    if (!min_mv || min_mv > max_mv || max_mv > SOC_CELL_MAX_MV)
        SOC_PauseCalibration();
    else if (g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp)
        SOC_ResetVoltageCalibration();
    else
    {
        if (current_ma <= -SOC_ENDPOINT_CURRENT_MA || min_mv <= OtherElement.u16Soc_V_0)
            SOC_ResetVoltageCalibration();
        else if (s_soc.full_state != SOC_FULL_CONFIRMED)
        {
            /* Both samples must reach SOC100. A valid charge on the first
             * sample is sufficient if the charger stops on the second. */
            if (max_mv < OtherElement.u16Soc_V_100)
                s_soc.full_state = SOC_FULL_IDLE;
            else if (s_soc.full_state == SOC_FULL_SEEN)
                s_soc.full_state = SOC_FULL_CONFIRMED;
            else if (current_ma >= SOC_ENDPOINT_CURRENT_MA)
                s_soc.full_state = SOC_FULL_SEEN;
        }

        if (s_soc.full_state == SOC_FULL_CONFIRMED)
        {
            step = (s_soc.full_as10 + SOC_FULL_STEP_DIVISOR - 1U) / SOC_FULL_STEP_DIVISOR;
            if (s_soc.full_as10 - s_soc.now_as10 <= step)
            {
                s_soc.now_as10 = s_soc.full_as10;
                s_soc.remainder_mams = 0;
                SOC_ResetVoltageCalibration();
            }
            else
                s_soc.now_as10 += step;
        }
        else if (current_ma <= -SOC_ENDPOINT_CURRENT_MA && min_mv <= OtherElement.u16Soc_V_0)
        {
            step = (s_soc.full_as10 + SOC_EMPTY_STEP_DIVISOR - 1U) / SOC_EMPTY_STEP_DIVISOR;
            if (s_soc.now_as10 <= step)
                s_soc.now_as10 = 0U;
            else
                s_soc.now_as10 -= step;
        }
    }
    soc_publish_report();
}

UINT16 SOC_GetRemainingMinutes(UINT8 charging)
{
    UINT32 capacity, minutes;
    int64_t current_ma;
    INT32 measured_ma=AfeCurrent_GetCurrent_mA();
    UINT16 full=g_stCellInfoReport.SocElement.u16CapacityFull;
    UINT16 now=g_stCellInfoReport.SocElement.u16CapacityNow;

    if (!AFE_RunSampleOk() || full==0U)
        return SOC_TIME_UNKNOWN_MINUTES;
    if (measured_ma>-SOC_TIME_CURRENT_MIN_MA && measured_ma<SOC_TIME_CURRENT_MIN_MA)
        return SOC_TIME_UNKNOWN_MINUTES;
    if (now>full) now=full;
    /* Use the same measured current as coulomb counting. */
    current_ma=(int64_t)measured_ma;
    if (charging) {
        if (measured_ma<SOC_TIME_CURRENT_MIN_MA) return 0U;
        capacity=(UINT32)(full-now);
    }
    else {
        if (measured_ma>-SOC_TIME_CURRENT_MIN_MA) return 0U;
        capacity=now;
        current_ma=-current_ma;
    }
    /* Capacity is Ah*100: one unit is 10 mAh, or 600 mA*min.
     * Round up a nonzero remainder; the largest numerator is 39,321,000. */
    minutes=(UINT32)(((int64_t)capacity*600+current_ma-1)/current_ma);
    /* Reserve 0xFFFF for unavailable estimates on the customer wire format. */
    return (UINT16)(minutes>SOC_TIME_MAX_MINUTES ? SOC_TIME_MAX_MINUTES : minutes);
}
