#ifndef BMS_CONFIG_H
#define BMS_CONFIG_H

#include <stdint.h>

/* Flash representation. Protocol windows have independent lengths and offsets. */
typedef struct {
    UINT16 ov_mv, ov_release_mv, ov_delay_10ms;
    UINT16 uv_mv, uv_release_mv, uv_delay_10ms;
    UINT16 sw_chg_oc_deci_a, afe_chg_oc_deci_a, afe_chg_oc_delay_10ms;
    UINT16 sw_dsg_oc_deci_a, afe_dsg_oc_deci_a, afe_dsg_oc_delay_10ms;
    UINT16 chg_hot_offset_dc, chg_hot_release_offset_dc;
    UINT16 chg_cold_offset_dc, chg_cold_release_offset_dc;
    UINT16 dsg_hot_offset_dc, dsg_hot_release_offset_dc;
    UINT16 dsg_cold_offset_dc, dsg_cold_release_offset_dc;
    UINT16 short_dsg_deci_a, short_delay_input;
} AFE_STORAGE_TARGET;

#define CONFIG_SERIAL_PRESENT 1U
#define CONFIG_SERIAL_LENGTH 32U
#define BATTERY_NUMBER_LENGTH 11U
typedef struct {
    AFE_STORAGE_TARGET afe;
    UINT16 mos_hot_offset_dc, mos_hot_release_offset_dc, mos_hot_trip_10ms;
    UINT16 idle_deep_min, low_sleep_mv, low_sleep_min;
    UINT16 capacity_deci_ah, soc_full_mv, soc_low_mv;
    UINT16 series_count, shunt_mohm, parallel_shunt_count;
    UINT16 heat_on_offset_dc, heat_off_offset_dc, heat_min_deci_a;
    UINT16 cool_on_offset_dc, cool_off_offset_dc;
    UINT16 chg_k_q10;
    int16_t chg_b_q10_a;
    UINT16 dsg_k_q10;
    int16_t dsg_b_q10_a;
    UINT8 serial[CONFIG_SERIAL_LENGTH];
    UINT8 battery_number[BATTERY_NUMBER_LENGTH];
    UINT8 identity_flags;
    UINT16 baud_mode;
} CONFIG_DATA;

void Config_BuildDefaults(CONFIG_DATA *config);
UINT8 Config_IsValid(const CONFIG_DATA *config);
void Config_Apply(const CONFIG_DATA *config);
void Config_CaptureParameters(CONFIG_DATA *config);
void Config_PackAfe(CONFIG_DATA *config, const UINT16 *words);

#endif
