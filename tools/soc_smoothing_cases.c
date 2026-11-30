/* The caller invokes App_SOC once per scheduled 200 ms RUN sample. */
static void smooth_tick(INT32 ma, UINT16 minimum, UINT16 maximum, UINT8 valid)
{
    host_current_ma=ma;
    set_voltages(minimum, maximum);
    host_tick+=20U;
    App_SOC(valid);
}

static void smooth_seconds(UINT32 seconds, INT32 ma, UINT16 minimum, UINT16 maximum)
{
    UINT32 i;
    for (i=0; i<seconds*5U; ++i)
        smooth_tick(ma, minimum, maximum, 1U);
}

static void test_smooth_full(void)
{
    UINT32 before, previous, i;
    UINT16 last;
    reset_case(245,20);
    before=s_soc.now_as10;
    smooth_seconds(100,0,3530,3550);
    assert(s_soc.now_as10==before && !SOC_HasPendingFull());
    smooth_seconds(15,200,3300,3549);
    assert(!SOC_HasPendingFull());
    /* One qualifying charge sample and a second voltage confirmation. */
    smooth_tick(200,3150,4000,1U);
    assert(!SOC_HasPendingFull());
    g_stCellInfoReport.unMdlFault_Third.bits.b1CellOvp=1U;
    smooth_tick(0,3150,3990,1U);
    assert(SOC_HasPendingFull());
    previous=s_soc.now_as10;
    last=soc_percent();
    for (i=0; i<500; ++i)
    {
        smooth_tick(0,3300,3400,1U);
        assert(s_soc.now_as10>=previous && s_soc.now_as10-previous<=1764U);
        assert(soc_percent()-last<=1U);
        previous=s_soc.now_as10;
        last=soc_percent();
    }
    assert(s_soc.now_as10==s_soc.full_as10 && last==100U && !SOC_HasPendingFull());
    assert(s_soc.cycle_x100==300U && !s_soc.passed_as10 && !save_attempts);

    reset_case(245,70);
    smooth_seconds(1,200,3300,3550);
    before=s_soc.now_as10;
    smooth_seconds(1,-50,3300,3400);
    assert(s_soc.now_as10>before && SOC_HasPendingFull());
    smooth_tick(-500,3300,3400,1U);
    assert(!SOC_HasPendingFull());
    before=s_soc.now_as10;
    smooth_seconds(100,0,3300,3550);
    assert(s_soc.now_as10==before);
    puts("PASS full: real charging, wide spread, overcharge/current stop keeps confirmed target, smooth convergence, discharge cancels");
}

static void test_smooth_empty(void)
{
    UINT32 previous, i;
    UINT16 last;
    reset_case(245,50);
    smooth_seconds(60,-100,3051,3300);
    expect_capacity(245,expected_capacity(245,50,-100,60));
    previous=s_soc.now_as10;
    smooth_seconds(30,0,3020,3300);
    assert(s_soc.now_as10==previous);
    last=soc_percent();
    for (i=0; i<2600; ++i)
    {
        smooth_tick(-100,3050,3300,1U);
        assert(s_soc.now_as10<=previous && previous-s_soc.now_as10<=178U);
        assert(last-soc_percent()<=1U);
        previous=s_soc.now_as10;
        last=soc_percent();
    }
    assert(s_soc.now_as10==0U && last==0U && !save_attempts);
    assert(s_soc.cycle_x100==300U && s_soc.passed_as10==580U);
    puts("PASS empty: only discharging below SOC0 corrects toward zero; calibration does not count as discharged capacity");
}

static void test_smooth_manual_bounds(void)
{
    const UINT8 targets[]={0U,100U,35U};
    unsigned i;
    for (i=0; i<sizeof(targets)/sizeof(targets[0]); ++i)
    {
        UINT32 expected;
        reset_case(245,50);
        smooth_seconds(2,200,3300,3550);
        assert(SOC_HasPendingFull());
        assert(SOC_RequestSetOnce(targets[i]));
        expected=(UINT32)((uint64_t)s_soc.full_as10*targets[i]/100U);
        assert(s_soc.now_as10==expected && stored.remaining_as10==expected);
        smooth_seconds(20,0,3500,3550);
        assert(s_soc.now_as10==expected && !SOC_HasPendingFull());
        InitData_SOC();
        assert(s_soc.now_as10==expected);
    }
    puts("PASS manual: immediate, durable 0/100/intermediate values clear the old target");
}

static void test_smooth_timing_and_invalid(void)
{
    UINT32 before;
    reset_case(245,50);
    before=s_soc.now_as10;
    smooth_tick(200,3300,3550,1U);
    smooth_tick(200,3300,3550,0U);
    smooth_tick(0,3300,3550,1U);
    assert(!SOC_HasPendingFull() && s_soc.now_as10==before);
    smooth_tick(200,3300,3550,1U);
    SOC_PauseCalibration();
    host_tick+=100000U;
    smooth_tick(0,3300,3550,1U);
    assert(!SOC_HasPendingFull());
    smooth_tick(200,0,3550,1U);
    smooth_tick(0,3300,3550,1U);
    assert(!SOC_HasPendingFull());
    host_tick=UINT32_MAX-9U;
    smooth_seconds(1,200,3300,3550);
    assert(SOC_HasPendingFull());
    before=s_soc.now_as10;
    smooth_tick(200,3300,3550,0U);
    smooth_tick(0,3300,61001,1U);
    assert(s_soc.now_as10==before && SOC_HasPendingFull());
    host_tick+=100000U;
    smooth_tick(0,3300,3400,1U);
    assert(s_soc.now_as10-before==1764U); /* One scheduled sample, no catch-up. */
    puts("PASS timing: invalid measurements and RTC pause confirmation/integration; wrap and missed time do not create extra samples");
}

static void test_smooth_restore_and_sleep(void)
{
    unsigned attempts;
    reset_case(245,50);
    smooth_seconds(150,-100,3040,3300);
    assert(s_soc.now_as10>0U && !save_attempts);
    SOC_NotifyOverdischarge();
    assert(s_soc.now_as10==0U && soc_percent()==0U);
    attempts=save_attempts;
    g_stLowPowerRtcStatus.mode=DEEP_MODE;
    assert(LowPowerSleep_SaveResetState());
    assert(save_attempts==attempts+1 && stored.remaining_as10==0U);
    InitData_SOC();
    assert(s_soc.now_as10==0U);
    g_stLowPowerRtcStatus.mode=NO_SLEEP;
    run_seconds(20,100,3300);
    assert(s_soc.now_as10==20U);
    puts("PASS confirmed UV: zero is immediate, saved before deep sleep and restored before charging");
}

static void test_smooth_parameter_reset(void)
{
    struct RS485MSG msg;
    UINT32 before;
    reset_case(245,50);
    smooth_seconds(1,200,3300,3550);
    assert(SOC_HasPendingFull());
    before=s_soc.now_as10;
    write_parameter(0x231A,3600,&msg);
    assert(msg.AckType==RS485_ACK_POS && s_soc.now_as10==before && !SOC_HasPendingFull());
    smooth_seconds(20,0,3300,3600);
    assert(s_soc.now_as10==before);
    write_parameter(0x231B,3100,&msg);
    assert(msg.AckType==RS485_ACK_POS);
    assert(SOC_SaveSnapshot());
    InitData_SOC();
    assert(!SOC_HasPendingFull() && s_soc.now_as10==before);
    puts("PASS SOC100/SOC0 writes preserve capacity and reset endpoint confirmation");
}

static void test_repeated_soc_endpoints(void)
{
    unsigned cycle;
    reset_case(245,68);
    for (cycle=0; cycle<3U; ++cycle)
    {
        UINT32 cycles_before, passed_before;
        smooth_seconds(1,250,3505,3550);
        assert(SOC_HasPendingFull());
        smooth_seconds(110,0,3300,3400);
        assert(s_soc.now_as10==s_soc.full_as10 && soc_percent()==100U);
        smooth_seconds(300,-6000,3200,3300);
        cycles_before=s_soc.cycle_x100;
        passed_before=s_soc.passed_as10;
        SOC_NotifyOverdischarge();
        assert(s_soc.now_as10==0U && s_soc.cycle_x100==cycles_before &&
               s_soc.passed_as10==passed_before);
        assert(SOC_SaveSnapshot());
        InitData_SOC();
        assert(s_soc.now_as10==0U);
    }
    puts("PASS three 0/100 cycles: anchors do not fabricate discharge throughput");
}
