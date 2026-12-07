#include "main.h"

struct PRT_E2ROM_PARAS PRT_E2ROMParas;

union FAULT_FLAG_FIRST Fault_Flag_Fisrt;
union FAULT_FLAG_SECOND Fault_Flag_Second;
union FAULT_FLAG_THIRD Fault_Flag_Third;

UINT16 Fault_record_Third[Record_len];

UINT16 Fault_record_Third2[Record_len];

UINT8 FaultPoint_Third;

UINT8 FaultPoint_Third2;

void FaultWarnRecord2(enum FaultFlag num);

void FaultWarnRecord2(enum FaultFlag num)
{
	if (FaultPoint_Third2 >= Record_len)
	{
		FaultPoint_Third2 = 0;
	}
	Fault_record_Third2[FaultPoint_Third2++] = num;
}

/* The wire bits do not follow the parameter order for all temperatures.
 * Keep one explicit mapping rather than relying on struct bitfield order. */
static const UINT16 wire_bits[PROT_COUNT] = {
    1U<<0,1U<<1,1U<<2,1U<<3,1U<<4,1U<<5,1U<<6,1U<<8,
    1U<<7,1U<<9,1U<<13,1U<<10,1U<<12
};
#define CHARGE_TRIPS ((1U<<0)|(1U<<2)|(1U<<4)|(1U<<6)|(1U<<8))
#define DISCHARGE_TRIPS ((1U<<1)|(1U<<3)|(1U<<5)|(1U<<7)|(1U<<9))
#define COMMON_TRIPS ((1U<<10)|(1U<<13))
#define ACTION_TRIPS (CHARGE_TRIPS|DISCHARGE_TRIPS|COMMON_TRIPS)
static UINT16 count[PROT_COUNT][3], flags[3];
static UINT16 legacy_oc_hold[2];

typedef char ProtectionLayoutCheck[(sizeof(struct PRT_E2ROM_PARAS)==sizeof(ProtectionLimit)*PROT_COUNT)?1:-1];

UINT8 Protection_Validate(const void *parameters)
{
    ProtectionLimit limits[PROT_COUNT];
    unsigned i;
    memcpy(limits,parameters,sizeof(limits));
    for (i=0;i<PROT_COUNT;++i)
        if (!protection_limit_valid(&limits[i],protection_low(i))) return 0U;
    return 1U;
}

static void read_values(UINT16 value[PROT_COUNT])
{
    const struct stCell_Info *s=&g_stCellInfoReport;
    value[PROT_OV]=s->u16VCellMax;
    value[PROT_UV]=s->u16VCellMin;
    value[PROT_PACK_OV]=value[PROT_PACK_UV]=s->u16VCellTotle;
    value[PROT_OCC]=s->u16Ichg;
    value[PROT_OCD]=s->u16IDischg;
    value[PROT_OTC]=value[PROT_OTD]=s->u16TempMax;
    value[PROT_UTC]=value[PROT_UTD]=s->u16TempMin;
    value[PROT_MOS]=s->u16Temperature[MOS_TEMP1];
    value[PROT_DELTA]=s->u16VCellDelta;
    value[PROT_SOC]=s->SocElement.u16Soc;
}

void Protection_Interrupt(void)
{
    memset(count,0,sizeof(count));
}

/* Preserve the former first-stage AFE-window software overcurrent
 * threshold and its 30 s retry, independently of new three-level alarms. */
static UINT16 legacy_current_trip(void)
{
    const UINT16 current[2]={g_stCellInfoReport.u16Ichg,g_stCellInfoReport.u16IDischg};
    const UINT16 limit[2]={AFE_Parameters_RS485_Struction.u16IchgOcp_First.curValue,
                           AFE_Parameters_RS485_Struction.u16IdsgOcp_First.curValue};
    UINT16 result=0;
    unsigned i;
    for (i=0;i<2;++i) {
        if (current[i]>=limit[i]) legacy_oc_hold[i]=150U;
        else if (legacy_oc_hold[i]) --legacy_oc_hold[i];
        if (legacy_oc_hold[i]) result|=wire_bits[PROT_OCC+i];
    }
    return result;
}

UINT8 Protection_Update(void)
{
    ProtectionLimit limits[PROT_COUNT];
    UINT16 value[PROT_COUNT], previous[3], combined, legacy;
    unsigned i, level;
    UINT8 charge, discharge;
    memcpy(limits,&PRT_E2ROMParas,sizeof(limits));
    memcpy(previous,flags,sizeof(flags));
    read_values(value);
    for (i=0;i<PROT_COUNT;++i) {
        UINT16 bit=wire_bits[i];
        const ProtectionLimit *l=&limits[i];
        const UINT16 threshold[3]={l->alarm1,l->alarm2,l->trip};
        bool low=protection_low(i);
        if (i==PROT_MOS && !ADC_IsReady()) {
            memset(count[i],0,sizeof(count[i]));
            continue;
        }
        for (level=0;level<3;++level) {
            bool active=(flags[level]&bit)!=0;
            UINT16 release=level<2?threshold[level]:l->release;
            UINT16 delay=l->delay_10ms;
            if (i==PROT_SOC && !threshold[level]) {
                flags[level]&=(UINT16)~bit;
                count[i][level]=0U;
                continue;
            }
            if (level==2 && (i==PROT_OCC || i==PROT_OCD) && active &&
                value[i]<=release && value[i]<threshold[level]) {
                /* Avoid instant MOS reclose when opening MOS removes current. */
                if (count[i][level]<150U) ++count[i][level];
                if (count[i][level]<150U) continue;
                count[i][level]=0U;
                flags[level]&=(UINT16)~bit;
                continue;
            }
            if (active && level==2 && (i==PROT_OCC || i==PROT_OCD)) count[i][level]=0U;
            if (protection_step(&count[i][level],active,low,value[i],
                                threshold[level],release,delay)) {
                flags[level]|=bit;
                if (level==2 && (i==PROT_OCC || i==PROT_OCD)) count[i][level]=0U;
            } else flags[level]&=(UINT16)~bit;
        }
    }
    legacy=legacy_current_trip();
    combined=flags[2]|legacy|AFE_HardwareFaults();
    previous[2]=g_stCellInfoReport.unMdlFault_Third.all;
    g_stCellInfoReport.unMdlFault_First.all=flags[0];
    g_stCellInfoReport.unMdlFault_Second.all=flags[1];
    g_stCellInfoReport.unMdlFault_Third.all=combined;
    for (level=0;level<3;++level) {
        UINT16 now=level==2?combined:flags[level];
        for (i=0;i<PROT_COUNT;++i)
            if ((now&wire_bits[i]) && !(previous[level]&wire_bits[i]))
                FaultWarnRecord2((enum FaultFlag)(1U+level*PROT_COUNT+i));
    }
    charge=(combined&(CHARGE_TRIPS|COMMON_TRIPS))==0U;
    discharge=(combined&(DISCHARGE_TRIPS|COMMON_TRIPS))==0U;
    if (AFE_PARAM_WRITE_Flag || SH367309_Reg_Store.REG_BSTATUS1.bits.PF) charge=discharge=0U;
    return SH367309_SetMosState(charge,discharge);
}

UINT8 Protection_HasTrip(void)
{
    return (g_stCellInfoReport.unMdlFault_Third.all&ACTION_TRIPS)!=0U;
}

UINT8 Protection_RtcWake(void)
{
    ProtectionLimit limits[PROT_COUNT];
    UINT16 value[PROT_COUNT];
    unsigned i;
    if (AFE_HardwareFaults()&ACTION_TRIPS) return 1U;
    memcpy(limits,&PRT_E2ROMParas,sizeof(limits));
    read_values(value);
    /* MOS temperature ADC is off in RTC; SOC alarm never forces MOS off. */
    for (i=0;i<PROT_SOC;++i) {
        if (i==PROT_MOS) continue;
        if (protection_low(i)?value[i]<=limits[i].trip:value[i]>=limits[i].trip)
            return 1U;
    }
    return 0U;
}
