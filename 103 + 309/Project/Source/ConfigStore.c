#include "main.h"

typedef char ProtectSizeCheck[(sizeof(struct PRT_E2ROM_PARAS)==FLASH_STORAGE_RW_PARAM_PROTECT_WORD_COUNT*sizeof(UINT16))?1:-1];
typedef char OtherSizeCheck[(sizeof(struct OTHER_ELEMENT)==FLASH_STORAGE_RW_PARAM_OTHER_WORD_COUNT*sizeof(UINT16))?1:-1];

static void update_runtime_config(void)
{
    SeriesNum=(UINT8)OtherElement.u16Sys_SeriesNum;
    g_u32CS_Res_AFE=((UINT32)OtherElement.u16Sys_CS_Res_Num*1000U)/OtherElement.u16Sys_CS_Res;
}

static void load_defaults(void)
{
    const struct PRT_E2ROM_PARAS protect=E2P_PROTECT_DEFAULT_PRT;
    const struct OTHER_ELEMENT other=OtherElement_default;
    UINT16 i;
    PRT_E2ROMParas=protect;
    OtherElement=other;
    for (i=0U; i<KB_NUM; ++i) {
        g_u16CalibCoefK[i]=SYSKDEFAULT;
        g_i16CalibCoefB[i]=SYSBDEFAULT;
    }
    update_runtime_config();
}

static UINT8 words_valid(const UINT16 *values, const void *min, const void *max, UINT16 count)
{
    const UINT8 *lo=(const UINT8 *)min, *hi=(const UINT8 *)max;
    UINT16 i, a, b;
    for (i=0U; i<count; ++i) {
        memcpy(&a,lo+i*sizeof(a),sizeof(a));
        memcpy(&b,hi+i*sizeof(b),sizeof(b));
        if (values[i]<a || values[i]>b) return 0U;
    }
    return 1U;
}

static UINT8 config_valid(const STORAGE_FLASH_RW_PARAM_DATA *d)
{
    const struct PRT_E2ROM_PARAS pmin=E2P_PROTECT_MIN_PRT, pmax=E2P_PROTECT_MAX_PRT;
    const struct OTHER_ELEMENT omin=OtherElement_min, omax=OtherElement_max;
    if (d->other[1]<=d->other[2]) return 0U;
    if (!words_valid(d->protect,&pmin,&pmax,FLASH_STORAGE_RW_PARAM_PROTECT_WORD_COUNT) ||
        !words_valid(d->other,&omin,&omax,FLASH_STORAGE_RW_PARAM_OTHER_WORD_COUNT) ||
        !Protection_Validate(d->protect)) return 0U;
    if (!d->other[24] || d->other[24]>10000U ||
        d->other[27]<1500U || (UINT32)d->other[27]+100U>=d->other[26] ||
        d->other[26]>(PROJECT_CFG_BAT_CHEMISTRY==1?3700U:4300U)) return 0U;
    if (!d->other[29] || ((UINT32)d->other[30]*1000U)/d->other[29]==0U) return 0U;
    return d->chg_k>=CURRENT_CAL_K_MIN && d->chg_k<=CURRENT_CAL_K_MAX &&
           d->dsg_k>=CURRENT_CAL_K_MIN && d->dsg_k<=CURRENT_CAL_K_MAX &&
           d->chg_b>=CURRENT_CAL_B_MIN_Q10_A && d->chg_b<=CURRENT_CAL_B_MAX_Q10_A &&
           d->dsg_b>=CURRENT_CAL_B_MIN_Q10_A && d->dsg_b<=CURRENT_CAL_B_MAX_Q10_A;
}

UINT8 ConfigStore_Save(void)
{
    STORAGE_FLASH_RW_PARAM_DATA data;
    memset(&data,0,sizeof(data));
    memcpy(data.protect,&PRT_E2ROMParas,sizeof(data.protect));
    memcpy(data.other,&OtherElement,sizeof(data.other));
    data.chg_k=g_u16CalibCoefK[MDL_ICHG];
    data.dsg_k=g_u16CalibCoefK[MDL_IDSG];
    data.chg_b=g_i16CalibCoefB[MDL_ICHG];
    data.dsg_b=g_i16CalibCoefB[MDL_IDSG];
    if (!config_valid(&data)) return 0U;
    return StorageFlash_SaveRwParamData(&data);
}

void ConfigStore_Init(void)
{
    STORAGE_FLASH_RW_PARAM_DATA data;
    load_defaults();
    if (StorageFlash_LoadRwParamData(&data) && config_valid(&data)) {
        memcpy(&PRT_E2ROMParas,data.protect,sizeof(data.protect));
        memcpy(&OtherElement,data.other,sizeof(data.other));
        g_u16CalibCoefK[MDL_ICHG]=data.chg_k;
        g_u16CalibCoefK[MDL_IDSG]=data.dsg_k;
        g_i16CalibCoefB[MDL_ICHG]=data.chg_b;
        g_i16CalibCoefB[MDL_IDSG]=data.dsg_b;
        update_runtime_config();
    } else if (!ConfigStore_Save()) {
        System_ERROR_UserCallback(ERROR_EEPROM_STORE);
    }
    ReadEEPROM_AFE_Parameters();
    ReadEEPROM_EventRecord_Parameters();
}
