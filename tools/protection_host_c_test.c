#include "ProtectionLimits.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    ProtectionLimit ov={3500,3600,3650,3500,100};
    ProtectionLimit uv={3000,2950,2900,3000,100};
    uint16_t count=0;
    assert(PROT_COUNT==13);
    assert(!protection_low(PROT_OV) && protection_low(PROT_UV));
    assert(protection_limit_valid(&ov,false));
    assert(protection_limit_valid(&uv,true));
    assert(!protection_limit_valid(&ov,true));
    ov.delay_10ms=0;
    assert(!protection_limit_valid(&ov,false));
    ov.delay_10ms=100;
    for (unsigned i=0;i<4;++i)
        assert(!protection_step(&count,false,false,3650,3650,3500,100));
    assert(protection_step(&count,false,false,3650,3650,3500,100));
    assert(protection_step(&count,true,false,3550,3650,3500,100));
    assert(!protection_step(&count,true,false,3500,3650,3500,100));
    assert(count==0);
    for (unsigned i=0;i<4;++i)
        assert(!protection_step(&count,false,true,2900,2900,3000,100));
    assert(protection_step(&count,false,true,2900,2900,3000,100));
    assert(protection_step(&count,true,true,2999,2900,3000,100));
    assert(!protection_step(&count,true,true,3000,2900,3000,100));
    assert(!protection_step(&count,false,false,4000,3650,3500,21));
    assert(!protection_step(&count,false,false,3600,3650,3500,21));
    assert(!protection_step(&count,false,false,4000,3650,3500,21));
    assert(protection_step(&count,false,false,4000,3650,3500,21));
    puts("PASS protection: qualification, recovery hysteresis, interrupted samples and parameter ordering");
    return 0;
}
