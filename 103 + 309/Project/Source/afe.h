#ifndef AFE_H
#define AFE_H
#include <stdbool.h>
#include <stdint.h>

bool afe_init(void);
bool afe_is_configured(void);
bool afe_set_mos(bool chg, bool dsg);
bool afe_set_series(uint8_t series);
bool afe_set_balance(uint32_t mask);
bool afe_set_load_detection(bool enable);
bool afe_refresh_load_status(void);
bool afe_sleep(void);

#endif
