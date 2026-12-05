#include "main.h"

/* Sleep entry is owned by SleepDeal.c; no legacy I2C AFE wakeup path. */
void entersleep(enum _SLEEP_MODE mode)
{
    if (mode == NO_SLEEP)
    {
        Sleep_Mode.all = 0;
        Sleep_Status = SLEEP_HICCUP_SHIFT;
        return;
    }
    Sleep_Mode.bits.b1ForceToSleep_L1 = (mode == HICCUP_MODE);
    Sleep_Mode.bits.b1ForceToSleep_L2 = (mode == NORMAL_MODE);
    Sleep_Mode.bits.b1ForceToSleep_L3 = (mode == DEEP_MODE);
}
