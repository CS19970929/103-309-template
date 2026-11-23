#include "main.h"
#include "Config.h"
#include "Heat_Cool.h"
#include <stddef.h>

static const struct PRT_E2ROM_PARAS s_protect_defaults = E2P_PROTECT_DEFAULT_PRT;
static const struct OTHER_ELEMENT s_other_defaults = OtherElement_default;
static const struct HEAT_COOL_ELEMENT s_heat_defaults = HeatCoolElement_Default;
typedef char ConfigAbiCheck[(sizeof(CONFIG_DATA)==132U && sizeof(AFE_STORAGE_TARGET)==44U &&
    offsetof(CONFIG_DATA,idle_deep_min)==50U && offsetof(CONFIG_DATA,heat_on_offset_dc)==68U &&
    offsetof(CONFIG_DATA,chg_k_q10)==78U && offsetof(CONFIG_DATA,serial)==86U &&
    offsetof(CONFIG_DATA,battery_number)==118U && offsetof(CONFIG_DATA,baud_mode)==130U) ? 1 : -1];

void Config_PackAfe(CONFIG_DATA *config, const UINT16 *words)
{
    UINT16 active[22], index, count=0U;
    for (index=0U; index<AFE_PARAMETES_TOTAL_LENGTH; ++index)
        if (index!=7U && index!=11U) active[count++]=words[index];
    memcpy(&config->afe,active,sizeof(active));
}

static void Config_UnpackAfe(const CONFIG_DATA *config, UINT16 *words)
{
    UINT16 active[22], index, count=0U;
    const AFE_Value_Typedef *afe=&AFE_Parameters_RS485_Struction.u16VcellOvp;
    memcpy(active,&config->afe,sizeof(active));
    for (index=0U; index<AFE_PARAMETES_TOTAL_LENGTH; ++index)
        words[index]=(index==7U || index==11U) ? afe[index].defaultValue : active[count++];
}

static void Config_SetProtectionAndOther(CONFIG_DATA *config,
                                       const struct PRT_E2ROM_PARAS *protect,
                                       const struct OTHER_ELEMENT *other)
{
    config->mos_hot_offset_dc=protect->u16TmosOTp_Third;
    config->mos_hot_release_offset_dc=protect->u16TmosOTp_Rcv;
    config->mos_hot_trip_10ms=protect->u16TmosOTp_Filter;
    config->idle_deep_min=other->u16Sleep_TimeNormal;
    config->low_sleep_mv=other->u16Sleep_Vlow;
    config->low_sleep_min=other->u16Sleep_TimeVlow;
    config->capacity_deci_ah=other->u16Soc_Ah;
    config->soc_full_mv=other->u16Soc_V_100;
    config->soc_low_mv=other->u16Soc_V_0;
    config->series_count=other->u16Sys_SeriesNum;
    config->shunt_mohm=other->u16Sys_CS_Res;
    config->parallel_shunt_count=other->u16Sys_CS_Res_Num;
}

void Config_BuildDefaults(CONFIG_DATA *config)
{
    UINT16 words[AFE_PARAMETES_TOTAL_LENGTH], i;
    const AFE_Value_Typedef *afe=&AFE_Parameters_RS485_Struction.u16VcellOvp;
    memset(config,0,sizeof(*config));
    Config_SetProtectionAndOther(config,&s_protect_defaults,&s_other_defaults);
    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i) words[i]=afe[i].defaultValue;
    Config_PackAfe(config,words);
    config->heat_on_offset_dc=s_heat_defaults.u16Heat_OpenTemp;
    config->heat_off_offset_dc=s_heat_defaults.u16Heat_CloseTemp;
    config->heat_min_deci_a=s_heat_defaults.u16Heat_OpenCur;
    config->cool_on_offset_dc=s_heat_defaults.u16Cool_OpenTemp;
    config->cool_off_offset_dc=s_heat_defaults.u16Cool_CloseTemp;
    config->chg_k_q10=SYSKDEFAULT;
    config->dsg_k_q10=SYSKDEFAULT;
    memset(config->battery_number,'0',sizeof(config->battery_number));
    config->baud_mode=1U;
}

UINT8 Config_IsValid(const CONFIG_DATA *config)
{
    UINT16 words[AFE_PARAMETES_TOTAL_LENGTH], i;
    UINT8 ended=0U;
    if (config==0 || config->identity_flags>CONFIG_SERIAL_PRESENT ||
        config->baud_mode<1U || config->baud_mode>3U ||
        config->mos_hot_offset_dc<400U || config->mos_hot_offset_dc>1450U ||
        config->mos_hot_release_offset_dc<400U ||
        config->mos_hot_release_offset_dc>=config->mos_hot_offset_dc ||
        config->mos_hot_trip_10ms==0U || config->mos_hot_trip_10ms>50000U ||
        config->idle_deep_min>65000U || config->low_sleep_min==0U ||
        config->low_sleep_min>65000U || config->low_sleep_mv<1000U ||
        config->low_sleep_mv>5000U || config->capacity_deci_ah==0U ||
        config->capacity_deci_ah>65000U || config->soc_full_mv>5000U ||
        config->soc_full_mv<=config->soc_low_mv || config->soc_low_mv<=config->afe.uv_mv ||
        config->shunt_mohm>65000U || config->parallel_shunt_count>10000U ||
        config->heat_on_offset_dc>2000U || config->heat_off_offset_dc>2000U ||
        config->heat_on_offset_dc>=config->heat_off_offset_dc || config->heat_min_deci_a>2000U ||
        config->cool_on_offset_dc>2000U || config->cool_off_offset_dc>2000U ||
        config->cool_on_offset_dc<=config->cool_off_offset_dc ||
        config->chg_k_q10<CURRENT_CAL_K_MIN || config->chg_k_q10>CURRENT_CAL_K_MAX ||
        config->dsg_k_q10<CURRENT_CAL_K_MIN || config->dsg_k_q10>CURRENT_CAL_K_MAX ||
        config->chg_b_q10_a<CURRENT_CAL_B_MIN_Q10_A || config->chg_b_q10_a>CURRENT_CAL_B_MAX_Q10_A ||
        config->dsg_b_q10_a<CURRENT_CAL_B_MIN_Q10_A || config->dsg_b_q10_a>CURRENT_CAL_B_MAX_Q10_A)
        return 0U;

    for (i=0U; i<BATTERY_NUMBER_LENGTH; ++i)
        if (config->battery_number[i]<0x20U || config->battery_number[i]>0x7EU) return 0U;
    if (config->identity_flags && config->serial[0]==0U) return 0U;
    for (i=0U; i<CONFIG_SERIAL_LENGTH; ++i) {
        UINT8 value=config->serial[i];
        if (!value) ended=1U;
        else if (!config->identity_flags || ended || value<0x20U || value>0x7EU) return 0U;
    }
    Config_UnpackAfe(config,words);
    return AFE_ValidateSettings(words,config->series_count,config->shunt_mohm,
                               config->parallel_shunt_count);
}

void Config_CaptureParameters(CONFIG_DATA *config)
{
    Config_SetProtectionAndOther(config,&PRT_E2ROMParas,&OtherElement);
    config->chg_k_q10=g_u16CalibCoefK[MDL_ICHG];
    config->chg_b_q10_a=g_i16CalibCoefB[MDL_ICHG];
    config->dsg_k_q10=g_u16CalibCoefK[MDL_IDSG];
    config->dsg_b_q10_a=g_i16CalibCoefB[MDL_IDSG];
}

void Config_Apply(const CONFIG_DATA *config)
{
    UINT16 words[AFE_PARAMETES_TOTAL_LENGTH], i;
    AFE_Value_Typedef *afe=&AFE_Parameters_RS485_Struction.u16VcellOvp;
    PRT_E2ROMParas=s_protect_defaults;
    PRT_E2ROMParas.u16TmosOTp_Third=config->mos_hot_offset_dc;
    PRT_E2ROMParas.u16TmosOTp_Rcv=config->mos_hot_release_offset_dc;
    PRT_E2ROMParas.u16TmosOTp_Filter=config->mos_hot_trip_10ms;
    OtherElement=s_other_defaults;
    OtherElement.u16Sleep_TimeNormal=config->idle_deep_min;
    OtherElement.u16Sleep_Vlow=config->low_sleep_mv;
    OtherElement.u16Sleep_TimeVlow=config->low_sleep_min;
    OtherElement.u16Soc_Ah=config->capacity_deci_ah;
    OtherElement.u16Soc_V_100=config->soc_full_mv;
    OtherElement.u16Soc_V_0=config->soc_low_mv;
    OtherElement.u16Sys_SeriesNum=config->series_count;
    OtherElement.u16Sys_CS_Res=config->shunt_mohm;
    OtherElement.u16Sys_CS_Res_Num=config->parallel_shunt_count;
    SeriesNum=(UINT8)config->series_count;
    g_u32CS_Res_AFE=((UINT32)config->parallel_shunt_count*1000U)/config->shunt_mohm;
    for (i=0U; i<KB_NUM; ++i) {
        g_u16CalibCoefK[i]=SYSKDEFAULT;
        g_i16CalibCoefB[i]=SYSBDEFAULT;
    }
    g_u16CalibCoefK[MDL_ICHG]=config->chg_k_q10;
    g_i16CalibCoefB[MDL_ICHG]=config->chg_b_q10_a;
    g_u16CalibCoefK[MDL_IDSG]=config->dsg_k_q10;
    g_i16CalibCoefB[MDL_IDSG]=config->dsg_b_q10_a;
    Config_UnpackAfe(config,words);
    for (i=0U; i<AFE_PARAMETES_TOTAL_LENGTH; ++i) afe[i].curValue=words[i];
}
