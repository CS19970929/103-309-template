#include "main.h"
#include "LowPowerSleep.h"

void LowPowerSleep_SaveCoreState(void)
{
    Can_PrepareSleep();
}

void LowPowerSleep_SaveResetState(void)
{
    Can_PrepareSleep();
    (void)SOC_SaveSnapshotBeforeSleep();
    (void)LogRecord_Flush();
}
