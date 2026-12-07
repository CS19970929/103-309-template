#ifndef PROTECTION_LIMITS_H
#define PROTECTION_LIMITS_H
#include <stdint.h>
#include <stdbool.h>

enum { PROT_OV, PROT_UV, PROT_PACK_OV, PROT_PACK_UV, PROT_OCC, PROT_OCD,
       PROT_OTC, PROT_UTC, PROT_OTD, PROT_UTD, PROT_MOS, PROT_DELTA, PROT_SOC,
       PROT_COUNT };
typedef struct {
    uint16_t alarm1, alarm2, trip, release, delay_10ms;
} ProtectionLimit;

static inline bool protection_low(unsigned i)
{
    return i==PROT_UV || i==PROT_PACK_UV || i==PROT_UTC || i==PROT_UTD || i==PROT_SOC;
}

static inline bool protection_limit_valid(const ProtectionLimit *l, bool low)
{
    if (!l->delay_10ms) return false;
    return low ? (l->alarm1>=l->alarm2 && l->alarm2>=l->trip && l->release>=l->trip)
               : (l->alarm1<=l->alarm2 && l->alarm2<=l->trip && l->release<=l->trip);
}

/* One count represents one successful 200 ms sample. The confirmed latch
 * survives invalid samples; incomplete qualification does not. */
static inline bool protection_step(uint16_t *count, bool active, bool low,
                                   uint16_t value, uint16_t threshold,
                                   uint16_t release, uint16_t delay_10ms)
{
    bool hit=low ? value<=threshold : value>=threshold;
    if (hit) {
        uint16_t required=(uint16_t)(((uint32_t)delay_10ms+19U)/20U);
        if (*count<required) ++*count;
        return active || *count>=required;
    }
    *count=0U;
    if (active && (low ? value<release : value>release)) return true;
    return false;
}
#endif
