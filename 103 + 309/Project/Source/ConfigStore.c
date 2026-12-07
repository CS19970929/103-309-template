#include "main.h"

typedef char ProtectLayout[(sizeof(struct PRT_E2ROM_PARAS)==sizeof(ProtectionLimit)*PROT_COUNT)?1:-1];
typedef char OtherLayout[(sizeof(struct OTHER_ELEMENT)==E2P_PARA_NUM_OTHER_ELEMENT1*sizeof(UINT16))?1:-1];
typedef char AfeLayout[(AFE_PARAMETES_TOTAL_LENGTH==BMS_AFE_PARAM_COUNT)?1:-1];

void ConfigStore_ApplyRuntime(void)
{
    SeriesNum=(UINT8)OtherElement.u16Sys_SeriesNum;
    g_u32CS_Res_AFE=((UINT32)OtherElement.u16Sys_CS_Res_Num*1000U)/OtherElement.u16Sys_CS_Res;
}

static void sync_afe_aliases(void)
{
    OtherElement.u16CBC_DelayT=AFE_Parameters_RS485_Struction.u16CBC_DelayT.curValue;
    OtherElement.u16CBC_Cur_DSG=AFE_Parameters_RS485_Struction.u16CBC_Cur_DSG.curValue;
}

static void load_defaults(void)
{
    const struct PRT_E2ROM_PARAS protect=E2P_PROTECT_DEFAULT_PRT;
    const struct OTHER_ELEMENT other=OtherElement_default;
    UINT16 i;
    PRT_E2ROMParas=protect;
    OtherElement=other;
    for (i=0U;i<KB_NUM;++i) {
        g_u16CalibCoefK[i]=SYSKDEFAULT;
        g_i16CalibCoefB[i]=SYSBDEFAULT;
    }
    AFE_LoadDefaults();
    sync_afe_aliases();
}

static uint8_t config_valid(const BmsConfig *d)
{
    const struct PRT_E2ROM_PARAS pmin=E2P_PROTECT_MIN_PRT, pmax=E2P_PROTECT_MAX_PRT;
    UINT16 lo[E2P_PARA_NUM_PROTECT], hi[E2P_PARA_NUM_PROTECT], words[E2P_PARA_NUM_PROTECT],i;
    memcpy(lo,&pmin,sizeof(lo)); memcpy(hi,&pmax,sizeof(hi));
    memcpy(words,d->protect,sizeof(words));
    for (i=0U;i<E2P_PARA_NUM_PROTECT;++i)
        if (words[i]<lo[i] || words[i]>hi[i]) return 0U;
    if (!Protection_Validate(d->protect) || !AFE_ConfigValuesValid(d->afe)) return 0U;
    if (d->cells<BMS_SERIES_MIN || d->cells>BMS_SERIES_MAX ||
        !d->shunt_res_mohm || d->shunt_res_mohm>65000U ||
        !d->shunt_count || d->shunt_count>10000U ||
        ((UINT32)d->shunt_count*1000U)/d->shunt_res_mohm==0U) return 0U;
    if (!d->capacity_dah || d->capacity_dah>10000U ||
        d->empty_mv<1500U || (UINT32)d->empty_mv+100U>=d->full_mv ||
        d->full_mv>(PROJECT_CFG_BAT_CHEMISTRY==1?3700U:4300U)) return 0U;
    if (d->balance_mv<1000U || d->balance_mv>5000U ||
        !d->balance_start_mv || d->balance_start_mv>2000U ||
        d->balance_stop_mv>=d->balance_start_mv) return 0U;
    if (d->sleep_low_mv<1000U || d->sleep_low_mv>5000U ||
        !d->sleep_low_minutes || d->sleep_low_minutes>65000U) return 0U;
    return d->chg_k>=CURRENT_CAL_K_MIN && d->chg_k<=CURRENT_CAL_K_MAX &&
           d->dsg_k>=CURRENT_CAL_K_MIN && d->dsg_k<=CURRENT_CAL_K_MAX &&
           d->chg_b>=CURRENT_CAL_B_MIN_Q10_A && d->chg_b<=CURRENT_CAL_B_MAX_Q10_A &&
           d->dsg_b>=CURRENT_CAL_B_MIN_Q10_A && d->dsg_b<=CURRENT_CAL_B_MAX_Q10_A;
}

uint8_t ConfigStore_Save(void)
{
    BmsConfig d;
    memset(&d,0,sizeof(d));
    memcpy(d.protect,&PRT_E2ROMParas,sizeof(d.protect));
    AFE_GetConfig(d.afe);
    d.cells=OtherElement.u16Sys_SeriesNum;
    d.shunt_res_mohm=OtherElement.u16Sys_CS_Res;
    d.shunt_count=OtherElement.u16Sys_CS_Res_Num;
    d.capacity_dah=OtherElement.u16Soc_Ah;
    d.full_mv=OtherElement.u16Soc_V_100;
    d.empty_mv=OtherElement.u16Soc_V_0;
    d.balance_mv=OtherElement.u16Balance_OpenVoltage;
    d.balance_start_mv=OtherElement.u16Balance_OpenWindow;
    d.balance_stop_mv=OtherElement.u16Balance_CloseWindow;
    d.sleep_low_mv=OtherElement.u16Sleep_Vlow;
    d.sleep_low_minutes=OtherElement.u16Sleep_TimeVlow;
    d.chg_k=g_u16CalibCoefK[MDL_ICHG];
    d.dsg_k=g_u16CalibCoefK[MDL_IDSG];
    d.chg_b=g_i16CalibCoefB[MDL_ICHG];
    d.dsg_b=g_i16CalibCoefB[MDL_IDSG];
    if (!config_valid(&d) || !StorageFlash_SaveConfig(&d)) return 0U;
    sync_afe_aliases();
    return 1U;
}

uint8_t ConfigStore_OtherWritable(uint16_t i)
{
    /* Only live parameters (10/11 are aliases of the AFE short settings).
     * Reserved legacy fields remain readable at the same offsets. */
    return i<=2U || i==10U || i==11U || i==18U || i==19U ||
           (i>=24U && i<=30U);
}

void ConfigStore_Init(void)
{
    BmsConfig d;
    load_defaults();
    if (StorageFlash_LoadConfig(&d) && config_valid(&d)) {
        memcpy(&PRT_E2ROMParas,d.protect,sizeof(d.protect));
        AFE_ApplyConfig(d.afe);
        OtherElement.u16Sys_SeriesNum=d.cells;
        OtherElement.u16Sys_CS_Res=d.shunt_res_mohm;
        OtherElement.u16Sys_CS_Res_Num=d.shunt_count;
        OtherElement.u16Soc_Ah=d.capacity_dah;
        OtherElement.u16Soc_V_100=d.full_mv;
        OtherElement.u16Soc_V_0=d.empty_mv;
        OtherElement.u16Balance_OpenVoltage=d.balance_mv;
        OtherElement.u16Balance_OpenWindow=d.balance_start_mv;
        OtherElement.u16Balance_CloseWindow=d.balance_stop_mv;
        OtherElement.u16Sleep_Vlow=d.sleep_low_mv;
        OtherElement.u16Sleep_TimeVlow=d.sleep_low_minutes;
        g_u16CalibCoefK[MDL_ICHG]=d.chg_k;
        g_u16CalibCoefK[MDL_IDSG]=d.dsg_k;
        g_i16CalibCoefB[MDL_ICHG]=d.chg_b;
        g_i16CalibCoefB[MDL_IDSG]=d.dsg_b;
    } else if (!ConfigStore_Save()) {
        System_ERROR_UserCallback(ERROR_EEPROM_STORE);
    }
    sync_afe_aliases();
    ConfigStore_ApplyRuntime();
    AFE_RequestConfig();
    ReadEEPROM_EventRecord_Parameters();
}
