"""Run real AFE monitor, MTP retries and MOS arbitration C with host bus stubs.

No board I/O or firmware images; all generated files stay in user temp.
"""
import os
from pathlib import Path
import subprocess
import tempfile

from test_protection_refactor import ADC_STUBS, FAULT_STUBS, function, run_c

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "103 + 309/Project/Source"

BUS_STUBS = r'''
#define AFE_ID 0x34
#define Feed_IWatchDog ((void)0)
static int read_failures, write_failures, status_fail;
static void Delay1ms(int ms) { (void)ms; }
static UINT8 TwiRead(UINT8 id, UINT8 addr, UINT8 len, UINT8 *p) {
    (void)id; (void)len; ++reads;
    if (read_failures) { --read_failures; return 0U; }
    if (status_fail && addr==0x41U) return 0U;
    *p=addr==MTP_CONF ? hardware_conf : 0U;
    if (bad_verify && addr==MTP_CONF && writes) *p^=0x10U;
    return 1U;
}
static UINT8 TwiWrite(UINT8 id, UINT8 addr, UINT8 len, UINT8 *p) {
    (void)id; (void)len; ++writes;
    if (write_failures) { --write_failures; return 0U; }
    if (fail_write) return 0U;
    if (addr==MTP_CONF) hardware_conf=*p;
    return 1U;
}
'''

APP_STUBS = r'''
static UINT8 ctl, afe_status, input_sample;
static UINT8 MCUO_DEBUG_LED1, soc_data_ok, uv_sample_ok, published_comm_fault;
static unsigned published, config_calls, config_fails, counter_calls, calibration_calls;
static void SystemRuntime_SetAfeStatus(UINT8 index, UINT8 ok) {
    assert(index==0U); afe_status=ok;
}
static void AfeCell_InvalidatePairHistory(void) {}
static UINT8 UpdateVoltageFromBqMaximo(void) {
    UINT8 ignored;
    if (!MTPRead(0x46U, 42U, &ignored)) return 1U;
    return input_sample;
}
static UINT8 App_SH367309(void) {
    UINT8 ignored;
    return MTPRead(0x41U, 5U, &ignored);
}
static void DataLoad_CellVolt(void) {
    ++published; published_comm_fault=SystemError_IsActive(ERROR_STATUS_AFE1);
}
static void DataLoad_CellVoltMaxMinFind(void) {}
static void DataLoad_Temperature(void) {}
static void DataLoad_TemperatureMaxMinFind(void) {}
static void DataLoad_Current(void) {}
static void App_SOC(UINT8 data_ok) { soc_data_ok=data_ok; }
static void Power_ObserveUv(UINT8 status_valid, UINT8 data_ok) {
    assert(!data_ok || status_valid);
    uv_sample_ok=data_ok;
}
static void Sci_CustomerUpdateCounters(void) { ++counter_calls; }
static UINT8 SH367309_ApplyConfig(void) { ++config_calls; return (UINT8)!config_fails; }
static void AfeCurrent_StartupZeroCal(void) { ++calibration_calls; }
'''

CASES = r'''
static void reset_monitor(void) {
    memset(&s_afe_comm,0,sizeof(s_afe_comm));
    memset(&s_afe_sample,0,sizeof(s_afe_sample));
    memset(&g_stCellInfoReport,0,sizeof(g_stCellInfoReport));
    memset(&SH367309_Reg_Store,0,sizeof(SH367309_Reg_Store));
    memset(test_error_state,0,sizeof(test_error_state));
    s_host_mos_off=0U; s_afe_comm_failed=0U;
    read_failures=write_failures=status_fail=fail_write=bad_verify=0;
    reads=writes=forced_ctl_close=0; input_sample=ctl=afe_status=0U;
    uv_sample_ok=0U;
    published=config_calls=config_fails=counter_calls=calibration_calls=0U;
    tick=s_last_200ms_dispatch=s_config_attempt_tick=0U;
    s_config_attempts=AFE_CONFIG_VERIFIED;
    hardware_conf=0x38U; s_pack_sensor_fault=s_pack_sensor_ok_count=s_mos_sensor_fault=0U;
    AFE_Parameters_RS485_Struction.u16IchgOcp_First.curValue=120U;
    AFE_Parameters_RS485_Struction.u16IdsgOcp_First.curValue=150U;
    Fault_PauseMeasurements();
}
static void cycles(unsigned n) {
    while(n--) { tick+=20U; App_AFEGet(); }
}
int main(void) {
    unsigned i; UINT8 value=0U;
    /* The exact board failure: disconnected CELL at boot, healthy I2C. */
    reset_monitor(); input_sample=3U; cycles(3U);
    assert(!SystemError_IsActive(ERROR_STATUS_AFE1) && afe_status);
    assert(AFE_HasDataFault() && !AFE_RunReady() && !AFE_RunSampleOk());
    assert(!ctl && !(hardware_conf&0x30U) && published==3U && !soc_data_ok);
    for(i=0;i<4U;i++) {
        g_stCellInfoReport.u16Ichg=20U; g_stCellInfoReport.u16IDischg=20U;
        Fault_UpdateCurrentProtection(1U);
        assert(Fault_SetHostMosOff((UINT8)i));
        assert(!(hardware_conf&0x30U) && !ctl);
    }
    /* Recovery cannot erase the host request or a separate protection. */
    input_sample=0U; cycles(2U); assert(AFE_HasDataFault() && !ctl && !soc_data_ok);
    cycles(1U); assert(!AFE_HasDataFault() && !ctl && s_host_mos_off==3U);
    assert(Fault_SetHostMosOff(0U)); cycles(1U); assert(ctl && AFE_RunReady());
    assert((hardware_conf&0x30U)==0x30U && published==7U && soc_data_ok);

    reset_monitor(); cycles(3U); assert(ctl);
    input_sample=3U; cycles(2U); assert(!AFE_HasDataFault());
    cycles(1U); assert(AFE_HasDataFault() && !ctl && !(hardware_conf&0x30U));
    input_sample=0U; g_stCellInfoReport.unMdlFault_Third.bits.b1TmosOtp=1U;
    cycles(3U); assert(!AFE_HasDataFault() && !ctl && !(hardware_conf&0x30U));

    /* NTC invalid and PF are unusable data, with successful communication. */
    reset_monitor(); input_sample=2U; cycles(3U);
    assert(afe_status && !SystemError_IsActive(ERROR_STATUS_AFE1));
    assert(SystemError_IsActive(ERROR_STATUS_TEMP_BREAK) && !ctl);
    reset_monitor(); SH367309_Reg_Store.REG_BSTATUS1.bits.PF=1U; cycles(3U);
    assert(afe_status && !SystemError_IsActive(ERROR_STATUS_AFE1));
    assert(!soc_data_ok && !ctl && AFE_HasDataFault());

    /* Missing status and a failed MTP read are actual comm failures. */
    reset_monitor(); cycles(3U); hardware_conf=0x08U;
    status_fail=1; cycles(1U);
    assert(!soc_data_ok && !AFE_RunSampleOk() && hardware_conf==0x08U);
    assert(counter_calls==3U && !SystemError_IsActive(ERROR_STATUS_AFE1));

    reset_monitor(); status_fail=1; cycles(2U);
    assert(!SystemError_IsActive(ERROR_STATUS_AFE1)); cycles(1U);
    assert(SystemError_IsActive(ERROR_STATUS_AFE1) && !afe_status && !ctl);
    status_fail=0; input_sample=3U; cycles(3U);
    assert(!SystemError_IsActive(ERROR_STATUS_AFE1) && AFE_HasDataFault());
    reset_monitor();
    for(i=0;i<3U;i++) { read_failures=2; cycles(1U); }
    assert(SystemError_IsActive(ERROR_STATUS_AFE1) && published_comm_fault);
    cycles(2U); assert(SystemError_IsActive(ERROR_STATUS_AFE1) && !soc_data_ok);
    assert(published_comm_fault && !AFE_RunSampleOk());
    cycles(1U); assert(!SystemError_IsActive(ERROR_STATUS_AFE1) && !ctl);
    assert(!published_comm_fault && !soc_data_ok && config_calls==1U);
    cycles(3U); assert(ctl && soc_data_ok);

    /* MTP retries: only final failure is latched, and success cannot erase it. */
    reset_monitor(); read_failures=1; assert(MTPRead(0x46U,1U,&value));
    assert(!AFE_TakeCommFailure());
    read_failures=2; assert(!MTPRead(0x46U,1U,&value));
    assert(MTPRead(0x46U,1U,&value)); assert(AFE_TakeCommFailure());
    assert(!AFE_TakeCommFailure());
    write_failures=1; assert(MTPWrite(MTP_CONF,1U,&value));
    assert(!AFE_TakeCommFailure());
    write_failures=2; assert(!MTPWrite(MTP_CONF,1U,&value));
    assert(AFE_TakeCommFailure());
    write_failures=2; assert(!MTPWriteROM(0U,1U,&value));
    assert(AFE_TakeCommFailure());

    /* Real MOS write errors reach comm monitoring on the next RUN cycle.
       Successful I2C with mismatched CONF remains a control error only. */
    reset_monitor(); fail_write=1; input_sample=3U; cycles(6U);
    assert(SystemError_IsActive(ERROR_STATUS_AFE1));
    reset_monitor(); bad_verify=1; input_sample=3U; cycles(6U);
    assert(!SystemError_IsActive(ERROR_STATUS_AFE1));
    assert(test_error_state[ERROR_RESERVED_21] && !ctl);

    /* RTC pause discards measurements but retains the independently latched fault. */
    reset_monitor(); input_sample=3U; cycles(3U); tick=s_last_200ms_dispatch=0U;
    AFE_PauseRunSampling();
    assert(AFE_HasDataFault() && !AFE_RunSampleOk() && !AFE_RunReady());
    cycles(3U); assert(!SystemError_IsActive(ERROR_STATUS_AFE1) && AFE_HasDataFault());
    reset_monitor(); status_fail=1; cycles(3U); tick=s_last_200ms_dispatch=0U;
    AFE_PauseRunSampling();
    assert(s_afe_comm.fault && !AFE_RunSampleOk() && !AFE_RunReady());
    cycles(3U); assert(SystemError_IsActive(ERROR_STATUS_AFE1));
    reset_monitor(); input_sample=3U; tick=1000U;
    for(i=0;i<100U;i++) App_AFEGet(); /* Only one dispatch after a long stall. */
    tick+=19U; App_AFEGet(); assert(published==1U);
    ++tick; App_AFEGet(); assert(published==2U && s_afe_sample.streak==-2);
    cycles(1U); assert(AFE_HasDataFault());
    reset_monitor(); cycles(3U); assert(uv_sample_ok);
    tick+=AFE_MAX_CYCLE_GAP_TICKS; App_AFEGet(); assert(uv_sample_ok);
    tick+=AFE_MAX_CYCLE_GAP_TICKS+1U; App_AFEGet(); assert(soc_data_ok && !uv_sample_ok);
    cycles(1U); assert(uv_sample_ok);
    reset_monitor(); input_sample=3U; tick=20U; App_AFEGet();
    for(i=0;i<100U;i++) App_AFEGet();
    assert(!AFE_HasDataFault() && s_afe_sample.streak==-1);
    reset_monitor(); cycles(3U); read_failures=2;
    assert(!MTPRead(MTP_CONF,1U,&value)); /* Failed access from a host request. */
    App_AFEGet();
    assert(s_afe_comm_failed); /* Same-tick calls cannot lose a bus failure. */
    cycles(1U); assert(!s_afe_comm_failed && s_afe_comm.streak==-1);
    cycles(1U); assert(s_afe_comm.streak==1);
    reset_monitor(); tick=s_last_200ms_dispatch=UINT32_MAX-40U; input_sample=3U; cycles(3U);
    assert(AFE_HasDataFault() && !SystemError_IsActive(ERROR_STATUS_AFE1));

    reset_monitor(); AFE_RequestParameterApply(); cycles(1U);
    assert(config_calls==1U && calibration_calls==1U && !ctl);
    cycles(3U); assert(ctl && !SystemError_IsActive(ERROR_STATUS_AFE1));

    /* AFE absent during a MCU-only boot. Be silent between retries and
       reopen a bounded budget if power returns after the initial budget. */
    reset_monitor(); AFE_RequestParameterApply(); status_fail=config_fails=1U;
    assert(AFE_GetParameterApplyStatus()==1U);
    cycles(1U); assert(config_calls==1U && !ctl && !calibration_calls);
    cycles(24U); assert(config_calls==1U);
    cycles(26U); assert(config_calls==3U && AFE_GetParameterApplyStatus()==3U);
    cycles(30U); assert(config_calls==3U && !calibration_calls && !ctl);
    config_fails=status_fail=0U; cycles(3U);
    assert(config_calls==4U && calibration_calls==1U && AFE_GetParameterApplyStatus()==2U && !ctl);
    cycles(3U); assert(ctl);

    /* An EEPROM-only failure never continually retries on a healthy bus. */
    reset_monitor(); AFE_RequestParameterApply(); config_fails=1U; cycles(100U);
    assert(AFE_GetParameterApplyStatus()==3U && config_calls==3U && !ctl && !calibration_calls);
    puts("PASS AFE classification: boot/wake open wire, I2C/CRC retries, NTC/PF,");
    puts("     MOS/host/reverse arbitration, recovery, RTC pause, no replay, UV gap and tick wrap");
    return 0;
}
'''


def main():
    data = (SOURCE / "DataDeal.c").read_text(encoding="utf-8")
    i2c = (SOURCE / "I2C_AFE1.c").read_text(encoding="utf-8")
    upper = (SOURCE / "Sci_Upper.h").read_text(encoding="utf-8")
    bits = upper[upper.index("struct MDLCHGFAULT_BITS"):
                 upper.index("};", upper.index("union  MDLCHGFAULT_REG")) + 2]
    stubs = FAULT_STUBS.replace(
        "static UINT8 AFE_HasDataFault(void) { return 0U; }",
        "UINT8 AFE_HasDataFault(void);")
    for signature in ("static int MTPRead(", "static int MTPWrite("):
        stubs = stubs.replace(function(stubs, signature), "")
    stubs = stubs.replace("static int forced_ctl_close;", "static int forced_ctl_close;\nstatic UINT8 ctl;")
    stubs = stubs.replace("++forced_ctl_close;", "++forced_ctl_close; ctl=0U;")
    stubs = stubs.replace("++ctl_open;", "++ctl_open; ctl=1U;")
    stubs = stubs.replace("static UINT8 AFE_RunReady(void) { return 1U; }", "UINT8 AFE_RunReady(void);")
    stubs = stubs.replace("struct { UINT8 SC, PF; }", "struct { UINT8 SC, PF, UV; }")
    stubs = stubs.replace("} REG_BSTATUS1;", "} REG_BSTATUS1;\n"
                         "    struct { struct { UINT8 EEPR_WR; } bits; } REG_BSTATUS3;")
    stubs = stubs.replace(function(stubs, "static UINT8 AFE_RunSampleOk("),
                          "UINT8 AFE_RunSampleOk(void);\nUINT32 SysTime_Get200msTaskAge(void);\n")
    stubs = stubs.replace(
        "static UINT8 AFE_ParametersApplied(void) { return (UINT8)!afe_config_pending; }",
        "UINT8 AFE_ParametersApplied(void);")
    timer = (SOURCE / "System_Init.c").read_text(encoding="utf-8")
    scheduler = "#define SYS_TIME_200MS_TICKS 20U\nstatic UINT32 s_last_200ms_dispatch;\n"
    scheduler += function(timer, "UINT32 SysTime_Take200msTaskPeriod(")
    scheduler += function(timer, "UINT32 SysTime_Get200msTaskAge(")
    wrappers = "static UINT8 s_afe_comm_failed;\n" + "".join(function(i2c, sig) for sig in (
        "UINT8 AFE_TakeCommFailure(", "UINT8 MTPRead(", "UINT8 MTPWrite(", "UINT8 MTPWriteROM("))
    driver = (SOURCE / "SH367309_Func.c").read_text(encoding="utf-8")
    driver = "".join(function(driver, sig) for sig in (
        "static UINT8 SH367309_WriteConfBits(", "UINT8 SH367309_SetMosPermits("))
    defines = "\n".join(line for line in data.splitlines() if line.startswith(
        ("#define AFE_CONFIRM_", "#define AFE_FAULT_", "#define AFE_MAX_CYCLE_GAP_", "#define AFE_CONFIG_"))) + "\n"
    types = data[data.index("/* Positive streaks"):data.index("UINT16 g_u16CalibCoefK")]
    types = types.replace("static AFE_CURRENT_RUNTIME s_current;\n", "")
    types = "typedef int8_t INT8;\n" + types
    monitor = "".join(function(data, sig) for sig in (
        "void AFE_PauseRunSampling(",
        "UINT8 AFE_RunSampleOk(", "UINT8 AFE_RunReady(", "UINT8 AFE_HasDataFault(",
        "static void AFE_ConfirmFault(",
        "UINT8 AFE_ParametersApplied(", "void AFE_RequestParameterApply(",
        "UINT16 AFE_GetParameterApplyStatus(", "void AFE_ApplyPendingConfiguration(",
        "void App_AFEGet("))
    fault = (SOURCE / "Fault.c").read_text(encoding="utf-8").replace('#include "main.h"', "")
    # The same CTL variable is shared by real arbitration and App_AFEGet.
    app = APP_STUBS.replace("static UINT8 ctl,", "static UINT8")
    code = (ADC_STUBS + (SOURCE / "ADC.h").read_text(encoding="utf-8") +
            (SOURCE / "Fault.h").read_text(encoding="utf-8") + bits + stubs +
            BUS_STUBS + wrappers + scheduler + driver + fault + app + defines + types + monitor + CASES)
    output = Path(tempfile.mkdtemp(prefix="bms-afe-classification-"))
    vs = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community")
    setup = output / "compiler-env.bat"
    setup.write_text('@echo off\ncall "' + str(vs / "Common7/Tools/VsDevCmd.bat") +
                     '" -no_logo -arch=x64 -host_arch=x64 >nul\nset\n', encoding="utf-8")
    env = os.environ.copy()
    for line in subprocess.check_output(["cmd.exe", "/d", "/c", str(setup)],
                                        text=True, errors="replace").splitlines():
        key, sep, value = line.partition("=")
        if sep and key:
            env[key] = value
    compiler = sorted((vs / "VC/Tools/MSVC").glob("*/bin/Hostx64/x64/cl.exe"))[-1]
    run_c("afe_classification", code, output, env, compiler)
    print("Host-only evidence:", output)


if __name__ == "__main__":
    main()
