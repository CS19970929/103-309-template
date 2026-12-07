#include "main.h"
#include "SocEnhance.h"

static Soc s_soc;
static SocConfig s_config;
static uint32_t s_ms;

static SocConfig read_config(void)
{
    SocConfig c;
    c.cells = OtherElement.u16Sys_SeriesNum;
    c.nmc = (PROJECT_CFG_BAT_CHEMISTRY == 0);
    c.capacity_dah = OtherElement.u16Soc_Ah;
    c.full_mv = OtherElement.u16Soc_V_100;
    c.empty_mv = OtherElement.u16Soc_V_0;
    c.hw_ov_mv = AFE_Parameters_RS485_Struction.u16VcellOvp.curValue;
    c.hw_uv_mv = AFE_Parameters_RS485_Struction.u16VcellUvp.curValue;
    return c;
}

static uint16_t report_capacity(int64_t uas)
{
    uint64_t ah100 = ((uint64_t)uas + 18000000ULL) / 36000000ULL;
    return (ah100 > 65535U) ? 65535U : (uint16_t)ah100;
}

void SOC_PublishReportData(void)
{
    int64_t full = (int64_t)s_config.capacity_dah * 360000000LL;
    g_stCellInfoReport.SocElement.u16Soc = s_soc.initialized ? s_soc.state.percent : 50U;
    g_stCellInfoReport.SocElement.u16Soh = s_soc.initialized ? soc_soh(&s_soc, &s_config) : 100U;
    g_stCellInfoReport.SocElement.u16CapacityNow = report_capacity(s_soc.initialized ? s_soc.state.remaining_uas : full/2);
    g_stCellInfoReport.SocElement.u16CapacityFull = report_capacity(full);
    g_stCellInfoReport.SocElement.u16CapacityFactory = report_capacity(full);
    g_stCellInfoReport.SocElement.u16Cycle_times = s_soc.initialized ? soc_cycles(&s_soc, &s_config) : OtherElement.u16Soc_Cycle_times;
    OtherElement.u16Soc_Cycle_times=g_stCellInfoReport.SocElement.u16Cycle_times;
}

static uint8_t save_candidate(const Soc *candidate, const SocConfig *config)
{
    SocSnapshot snapshot = soc_snapshot(candidate, config);
    return StorageFlash_SaveSocData(&snapshot);
}

void InitData_SOC(void)
{
    SocSnapshot snapshot;
    memset(&s_soc, 0, sizeof(s_soc));
    s_config = read_config();
    s_ms = 0U;
    if (!StorageFlash_LoadSocData(&snapshot) || !soc_restore(&s_soc, &s_config, &snapshot))
        soc_set_cycles(&s_soc, &s_config, OtherElement.u16Soc_Cycle_times);
    SOC_PublishReportData();
}

void App_SOC(uint8_t valid)
{
    SocSample sample;
    SocTrips trips;
    uint8_t i;
    sample.sum_mv = 0U;
    sample.min_mv = g_stCellInfoReport.u16VCellMin;
    sample.max_mv = g_stCellInfoReport.u16VCellMax;
    for (i=0U; i<SeriesNum; ++i) sample.sum_mv += g_stCellInfoReport.u16VCell[i];
    /* SH367309 legacy signed current is positive on charge. */
    sample.ma = -AfeCurrent_GetCurrent_mA();
    trips.full_trip = g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp ||
                      g_stCellInfoReport.unMdlFault_Third.bits.b1BatOvp;
    trips.empty_trip = g_stCellInfoReport.unMdlFault_Third.bits.b1CellUvp ||
                       g_stCellInfoReport.unMdlFault_Third.bits.b1BatUvp;
    s_config.hw_ov_mv = AFE_Parameters_RS485_Struction.u16VcellOvp.curValue;
    s_config.hw_uv_mv = AFE_Parameters_RS485_Struction.u16VcellUvp.curValue;
    s_ms += BMS_SAMPLE_MS;
    soc_sample(&s_soc, &s_config, &sample, &trips, valid != 0U, s_ms);
    SOC_PublishReportData();
}

void SOC_RtcElapsed(uint32_t seconds)
{
    s_ms += seconds*1000U;
    soc_idle_chase(&s_soc, &s_config, s_ms);
    SOC_PublishReportData();
}

void SOC_ConfigChanged(void)
{
    SocConfig next = read_config();
    uint8_t save = 0U;
    if (next.capacity_dah != s_config.capacity_dah) {
        if (s_soc.initialized) soc_resize(&s_soc, s_config.capacity_dah, next.capacity_dah);
        else soc_set_cycles(&s_soc,&next,OtherElement.u16Soc_Cycle_times);
        save = 1U;
    }
    if (next.full_mv != s_config.full_mv || next.empty_mv != s_config.empty_mv) {
        soc_reset_endpoint(&s_soc);
        save = 1U;
    }
    s_config = next;
    if (save && s_soc.initialized) (void)save_candidate(&s_soc, &s_config);
    SOC_PublishReportData();
}

uint8_t SOC_RequestSetOnce(uint8_t percent)
{
    Soc candidate = s_soc;
    if (percent > 100U) return 0U;
    soc_manual(&candidate, &s_config, percent, s_ms);
    if (!save_candidate(&candidate, &s_config)) return 0U;
    s_soc = candidate;
    SOC_PublishReportData();
    return 1U;
}

uint8_t SOC_SetCycles(uint16_t cycles)
{
    Soc candidate=s_soc;
    if (!candidate.initialized) soc_manual(&candidate,&s_config,50U,s_ms);
    soc_set_cycles(&candidate,&s_config,cycles);
    if (!save_candidate(&candidate,&s_config)) return 0U;
    s_soc=candidate;
    SOC_PublishReportData();
    return 1U;
}

uint8_t SOC_SaveSnapshotBeforeSleep(void)
{
    return !s_soc.initialized || save_candidate(&s_soc, &s_config);
}
