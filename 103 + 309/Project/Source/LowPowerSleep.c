#include "main.h"
#include "LowPowerSleep.h"

void LowPowerSleep_SaveCoreState(void)
{
    Can_PrepareSleep();
}

void LowPowerSleep_SaveResetState(void)
{
    UINT8 attempt;
    Can_PrepareSleep();
    for (attempt = 0U; attempt < 3U; ++attempt) {
        if (SOC_SaveSnapshotBeforeSleep()) break;
        Feed_IWatchDog;
    }
    for (attempt = 0U; attempt < 3U; ++attempt) {
        if (LogRecord_Flush()) break;
        Feed_IWatchDog;
    }
}
