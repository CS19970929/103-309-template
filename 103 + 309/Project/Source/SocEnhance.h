#pragma once
#include <stdint.h>
#include <stdbool.h>
#define BMS_SAMPLE_MS 200U
#define CURRENT_DEADBAND_MA 200
#define SOC_TABLE_SIZE 42
enum SOC_TABLE_SELECT { SOC_TABLE_LIFEPO=1, SOC_TABLE_TERNARYLI=2 };
extern const uint16_t SOC_Table_LiFePO[SOC_TABLE_SIZE];
extern const uint16_t SocTable_TernaryLi[SOC_TABLE_SIZE];
typedef struct {
    uint16_t cells, nmc, capacity_dah, full_mv, empty_mv, hw_ov_mv, hw_uv_mv;
} SocConfig;
typedef struct {
    uint16_t min_mv, max_mv;
    uint32_t sum_mv;
    int32_t ma;
} SocSample;
typedef struct { bool full_trip, empty_trip; } SocTrips;
typedef struct {
    int64_t remaining_uas;
    uint8_t percent;
} SocState;
typedef struct {
    int64_t remaining_uas;
    uint64_t discharged_uas;
    uint16_t capacity_dah;
    uint8_t percent, endpoint;
    uint32_t reserved;
} SocSnapshot;

typedef struct {
    SocState state;
    uint64_t discharged_uas;
    bool initialized, uv_active, was_charging;
    uint8_t endpoint, pending_endpoint, early_direction, chase_direction, suspect_trips;
    uint32_t edge_ms, display_ms, early_ms;
} Soc;

SocSnapshot soc_snapshot(const Soc *soc,const SocConfig *c);
bool soc_restore(Soc *soc,const SocConfig *c,const SocSnapshot *snapshot);
void soc_resize(Soc *soc,unsigned previous_capacity,unsigned capacity);
uint16_t soc_cycles(const Soc *soc,const SocConfig *c);
uint16_t soc_soh(const Soc *soc,const SocConfig *c);
void soc_set_cycles(Soc *soc,const SocConfig *c,unsigned cycles);
bool soc_ocv_valid(const SocSample *s);
unsigned soc_estimate(const SocConfig *c,const SocSample *s);
unsigned soc_percent(const Soc *soc,const SocConfig *c);
void soc_reset_endpoint(Soc *soc);
void soc_idle_chase(Soc *soc, const SocConfig *c, uint32_t ms);
void soc_manual(Soc *soc, const SocConfig *c, unsigned percent, uint32_t ms);
void soc_sample(Soc *soc, const SocConfig *c, const SocSample *s, const SocTrips *output,
                bool valid, uint32_t ms);

/* C073 adapter; no hardware dependencies in the SOC core. */
void SOC_PublishReportData(void);
uint8_t SOC_SaveSnapshotBeforeSleep(void);
uint8_t SOC_ResetStoredSnapshotToDefault(void);
uint8_t SOC_RequestSetOnce(uint8_t percent);
void SOC_ConfigChanged(void);
void SOC_RtcElapsed(uint32_t seconds);
