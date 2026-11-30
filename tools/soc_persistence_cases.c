/* Real SOC, parameter writer and Flash snapshots in the same power-cut fixture. */
static INT32 persistence_current_ma;
static UINT8 persistence_sample_ok=1U;
INT32 AfeCurrent_GetCurrent_mA(void) { return persistence_current_ma; }
UINT8 AFE_RunSampleOk(void) { return persistence_sample_ok; }
struct {UINT16 u16VCellMin,u16VCellMax,u16VCell[32];
    struct {struct {UINT8 b1CellUvp,b1CellOvp;} bits;} unMdlFault_Third;
    struct {UINT16 u16Soc,u16Soh,u16CapacityNow,u16CapacityFull,u16CapacityFactory,u16Cycle_times;} SocElement;
} g_stCellInfoReport;
enum {NORMAL_MODE,HICCUP_MODE,DEEP_MODE,NO_SLEEP};
static struct {UINT8 mode;} g_stLowPowerRtcStatus;
#define RS485_CMD_ADDR_BALANCE_OV 0x2300U
#define RS485_ACK_POS 0U
#define RS485_ACK_NEG 1U
#define RS485_ERROR_CMD_INVALID 4U
#define RS485_ERROR_DATA_INVALID 3U
struct RS485MSG {UINT8 u16Buffer[80],AckType,ErrorType;};
static UINT8 afe_config_pending;
static UINT8 AFE_ParametersApplied(void) { return (UINT8)!afe_config_pending; }
static UINT8 AFE_PreflightSettings(UINT16 a, UINT16 b, UINT16 c) { return 1U; }
static UINT16 AFE_GetParameterApplyStatus(void) { return 2U; }
static void AFE_RequestParameterApply(void) { afe_config_pending=1; }
/* SOC_AND_PARAMETER_SOURCE */

static void persistence_boot(void)
{
    unsigned i;
    
    persistence_current_ma=0;tick=0;
    persistence_sample_ok=1U;g_stLowPowerRtcStatus.mode=NO_SLEEP;
    assert(StorageFlash_InitParameters());
    InitData_SOC();
    afe_config_pending=0;
    g_stCellInfoReport.u16VCellMin=g_stCellInfoReport.u16VCellMax=3300U;
    for(i=0;i<32;i++) g_stCellInfoReport.u16VCell[i]=i<SeriesNum ? 3300U : 61001U;
}

static void persistence_write(UINT16 address,UINT16 count,UINT16 first,UINT16 second,struct RS485MSG *msg)
{
    memset(msg,0,sizeof(*msg));
    msg->u16Buffer[5]=(UINT8)count;msg->u16Buffer[6]=(UINT8)(count*2U);
    msg->u16Buffer[7]=(UINT8)(first>>8);msg->u16Buffer[8]=(UINT8)first;
    msg->u16Buffer[9]=(UINT8)(second>>8);msg->u16Buffer[10]=(UINT8)second;
    Sci_WrRegs_0x10_OtherElement(address,msg);
}

static void run_capacity_change_sample(void)
{
    persistence_current_ma=-5000;
    tick+=20U;
    App_SOC(1U,1U);
}

static void test_soc_persistence(void)
{
    STORAGE_FLASH_SOC_DATA old,data;
    struct RS485MSG msg;
    int cut,writes,ok;
    unsigned i;
    UINT32 before,entry;
    memset((void *)FLASH_STORAGE_BEGIN,0xFF,8192U);
    persistence_boot();
    assert(!StorageFlash_LoadSocData(&data));
    assert(SOC_RequestSetOnce(80U));
    assert(StorageFlash_LoadSocData(&old) && old.flags==SOC_SNAPSHOT_MANUAL_OVERRIDE);
    assert(sizeof(old)==28U && offsetof(STORAGE_FLASH_SOC_DATA,flags)==26U);
    save_flash();mutations=0;
    assert(SOC_RequestSetOnce(35U));writes=mutations;
    for(cut=0;cut<=writes;cut++) {
        restore_flash();persistence_boot();cut_after=cut;
        ok=SOC_RequestSetOnce(35U);cut_after=-1;persistence_boot();
        assert(StorageFlash_LoadSocData(&data));
        assert(data.remaining_as10==(ok ? old.basis_as10*35U/100U : old.remaining_as10));
        assert(s_soc.now_as10==data.remaining_as10);
        assert(data.flags==SOC_SNAPSHOT_MANUAL_OVERRIDE);
    }

    restore_flash();persistence_boot();mutations=0;
    persistence_write(0x2318U,2U,490U,17U,&msg);
    assert(msg.AckType==RS485_ACK_NEG && !mutations);
    persistence_write(0x2319U,1U,17U,0U,&msg);writes=mutations;
    assert(msg.AckType==RS485_ACK_POS && writes);
    for(cut=0;cut<=writes;cut++) {
        restore_flash();persistence_boot();cut_after=cut;
        persistence_write(0x2319U,1U,17U,0U,&msg);cut_after=-1;persistence_boot();
        assert(StorageFlash_LoadSocData(&data));
        assert(data.cycles_x100==(msg.AckType==RS485_ACK_POS ? 1700U : old.cycles_x100));
        assert(data.remaining_as10==old.remaining_as10);
        assert(!memcmp((void *)FLASH_CONFIG_A,saved,2048U)); /* SOC owns cycle commands. */
    }
    assert(g_stCellInfoReport.SocElement.u16Cycle_times==17U);
    run_capacity_change_sample();
    before=s_soc.now_as10;
    assert(before<old.remaining_as10);
    save_flash(); mutations=0;
    persistence_write(0x2318U,1U,490U,0U,&msg);
    assert(msg.AckType==RS485_ACK_POS && s_soc.full_as10==old.basis_as10*2U);
    writes=mutations;
    for(cut=0;cut<=writes;++cut) {
        restore_flash(); persistence_boot(); run_capacity_change_sample();
        cut_after=cut;
        persistence_write(0x2318U,1U,490U,0U,&msg); cut_after=-1;
        if(msg.AckType==RS485_ACK_NEG)
            assert(s_soc.full_as10==old.basis_as10 && OtherElement.u16Soc_Ah==245U);
        persistence_boot();
        if(msg.AckType==RS485_ACK_POS)
            assert(s_soc.now_as10==before*2U && s_soc.full_as10==old.basis_as10*2U);
        else
            assert(s_soc.full_as10==old.basis_as10 &&
                   (s_soc.now_as10==before || s_soc.now_as10==old.remaining_as10));
        assert(s_soc.cycle_x100==1700U);
    }

    persistence_current_ma=-100; mutations=0;
    g_stCellInfoReport.u16VCellMin=g_stCellInfoReport.u16VCell[1]=3040U;
    for(i=0;i<150U;i++) {tick+=20U;App_SOC(1,1);}
    assert(!mutations && s_soc.low_entry_as10);
    entry=s_soc.low_entry_as10;
    assert(SOC_SaveSnapshot());
    persistence_boot();assert(s_soc.low_entry_as10==entry);
    assert(StorageFlash_LoadSocData(&data) && data.low_entry_as10==entry);
    persistence_write(0x231BU,1U,3060U,0U,&msg);
    assert(msg.AckType==RS485_ACK_POS && !s_soc.low_entry_as10);
    persistence_boot();assert(!s_soc.low_entry_as10);

    persistence_current_ma=200;
    g_stCellInfoReport.u16VCellMax=g_stCellInfoReport.u16VCell[0]=3550U;
    for(i=0;i<60U;i++) {tick+=20U;App_SOC(1,1);}
    assert(SOC_HasPendingFull() && SOC_SaveSnapshot());
    before=s_soc.now_as10;
    persistence_boot();
    assert(!SOC_HasPendingFull() && s_soc.now_as10==before);
    puts("PASS SOC: manual and cycle cut points, mixed write rejection, ordered capacity change cuts, RAM integration and low-voltage context");
}
