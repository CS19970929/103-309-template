#ifndef AFE_H
#define AFE_H
#include <stdbool.h>
#include <stdint.h>

bool afe_init(void);
bool afe_is_configured(void);
bool afe_set_balance(uint32_t mask);
bool afe_sleep(void);

#endif
