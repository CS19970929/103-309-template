#include "main.h"
#include "LowPowerSleep.h"

#define LOW_POWER_SOC_SAVE_ATTEMPTS 2U

UINT8 LowPowerSleep_SaveResetState(void)
{
    UINT8 attempt, saved = 0U;

    /* A protective reset proceeds after at most one immediate retry. */
    for (attempt = 0U; attempt < LOW_POWER_SOC_SAVE_ATTEMPTS; ++attempt)
    {
        Feed_IWatchDog;
        saved = SOC_SaveSnapshot();
        if (saved) break;
    }
    if (!saved)
        StorageFlash_ReportSocFailure();
    StorageFlash_FlushStatistics();
    return saved;
}
