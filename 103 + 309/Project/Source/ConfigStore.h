#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H
#include <stdint.h>
#include "ProtectionLimits.h"

/* Fixed Modbus register windows; persistent config is independent of them. */
#define E2P_PARA_NUM_PROTECT 65U
#define E2P_PARA_NUM_OTHER_ELEMENT1 32U
#define E2P_PARA_NUM_RTC 12U
#define BMS_AFE_PARAM_COUNT 24U

typedef struct {
    uint32_t refresh_id;
    ProtectionLimit protect[PROT_COUNT];
    uint16_t afe[BMS_AFE_PARAM_COUNT];
    uint16_t cells, shunt_res_mohm, shunt_count;
    uint16_t capacity_dah, full_mv, empty_mv;
    uint16_t balance_mv, balance_start_mv, balance_stop_mv;
    uint16_t sleep_low_mv, sleep_low_minutes;
    uint16_t chg_k, dsg_k;
    int16_t chg_b, dsg_b;
} BmsConfig;

void ConfigStore_Init(void);
uint8_t ConfigStore_Save(void);
void ConfigStore_ApplyRuntime(void);
uint8_t ConfigStore_OtherWritable(uint16_t index);
#endif
