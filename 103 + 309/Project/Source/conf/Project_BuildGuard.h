#ifndef PROJECT_BUILD_GUARD_H
#define PROJECT_BUILD_GUARD_H

#include "Project_Config.h"

#if (PROJECT_CFG_BAT_CHEMISTRY != 0) && (PROJECT_CFG_BAT_CHEMISTRY != 1)
#error "Invalid PROJECT_CFG_BAT_CHEMISTRY"
#endif
#if (PROJECT_CFG_SWITCH_MODE != PROJECT_SWITCH_MAINTAINED) && \
    (PROJECT_CFG_SWITCH_MODE != PROJECT_SWITCH_PUSHBUTTON)
#error "Invalid project switch mode"
#endif
#if (PROJECT_CFG_HOST_WRITE_ENABLE != 0) && (PROJECT_CFG_HOST_WRITE_ENABLE != 1)
#error "Invalid PROJECT_CFG_HOST_WRITE_ENABLE"
#endif
#if (PROJECT_CFG_SYSCLK_USE_HSE != 0) && (PROJECT_CFG_SYSCLK_USE_HSE != 1)
#error "Invalid APP system clock source"
#endif
#if (PROJECT_CFG_STORAGE_RESET_GENERATION < 0) || (PROJECT_CFG_STORAGE_RESET_GENERATION > 65534)
#error "Invalid Flash full reset generation"
#endif
#if PROJECT_CFG_STORAGE_RESET_GENERATION && (PROJECT_CFG_STORAGE_UPDATE_GENERATION || PROJECT_CFG_STORAGE_UPDATE_MASK)
#error "Full reset and per-group update cannot be enabled together"
#endif
#if (PROJECT_CFG_STORAGE_UPDATE_GENERATION < 0) || (PROJECT_CFG_STORAGE_UPDATE_GENERATION > 65534)
#error "Invalid Flash update generation"
#endif
#if (PROJECT_CFG_STORAGE_UPDATE_MASK < 0) || (PROJECT_CFG_STORAGE_UPDATE_MASK > 255)
#error "Invalid Flash update mask"
#endif
#if ((PROJECT_CFG_STORAGE_UPDATE_GENERATION == 0) != (PROJECT_CFG_STORAGE_UPDATE_MASK == 0))
#error "Flash update generation and mask must both be zero or both be nonzero"
#endif
#if (PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC > 86400)
#error "Invalid PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC"
#endif

#endif /* PROJECT_BUILD_GUARD_H */
