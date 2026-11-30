"""Run the real Flash storage code with half-word power-cut injection (no board writes)."""
import argparse
import os
import re
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / '103 + 309/Project/Source'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    temp_root = Path(tempfile.gettempdir()) / 'CodexTemp/103-309-copy'
    temp_root.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='storage-host-', dir=temp_root))
    vs = Path(r'C:\Program Files\Microsoft Visual Studio\2022\Community')
    if not (vs/'Common7/Tools/VsDevCmd.bat').exists():
        vs=Path(r'C:\Program Files\Microsoft Visual Studio\2022\Enterprise')
    setup = output / 'compiler-env.bat'
    setup.write_text('@echo off\ncall "' + str(vs / 'Common7/Tools/VsDevCmd.bat') +
                     '" -no_logo -arch=x64 -host_arch=x64 >nul\nset\n')
    env = os.environ.copy()
    for line in subprocess.check_output(['cmd.exe', '/d', '/c', str(setup)],
                                        text=True, errors='replace').splitlines():
        key, sep, value = line.partition('=')
        if sep and key:
            env[key] = value
    compiler = sorted((vs / 'VC/Tools/MSVC').glob('*/bin/Hostx64/x64/cl.exe'))[-1]
    flash = (SOURCE / 'Flash.c').read_text(encoding='utf-8')
    flash, iap_source = flash.split('/* App-to-IAP mailbox. */', 1)
    flash = '\n'.join(line for line in flash.splitlines() if not line.startswith('#include'))
    iap_source = iap_source[iap_source.index('static volatile APP_UPGRADE_MAILBOX *AppUpgrade_Mailbox'):]

    iap_source = iap_source.replace('void App_FlashUpdate(void)', 'static void host_apply_flash_update(void)')
    code = (ROOT / 'tools/storage_host_cases.c').read_text(encoding='utf-8')
    vendor = (ROOT / '103 + 309/Project/STM32F10x_StdPeriph_Lib_V3.5.0/drivers/stm32f10x.h').read_text(encoding='utf-8', errors='replace')
    code = code.replace('/* RESET_FLAGS */', '\n'.join(line for line in vendor.splitlines()
                        if line.lstrip().startswith('#define') and 'RCC_CSR_' in line))

    conf = (SOURCE / 'conf/conf.h').read_text(encoding='utf-8')
    data = (SOURCE / 'DataDeal.h').read_text(encoding='utf-8')
    headers = (SOURCE / 'conf/Project_Config.h').read_text(encoding='utf-8') + '\n'
    headers += '#if PROJECT_CFG_BAT_CHEMISTRY == 1\n#define LIFEPO\n#else\n#define TERNARYLI\n#endif\n'
    headers += conf[conf.index('#define   CURR_10A'):conf.index('typedef enum GPIO_TYPE')]
    headers += data[data.index('enum tagInfoForKBArray {'):data.index('enum AFE_CURRENT_ZERO_STATUS_E')]
    for name in ('Fault.h','SH367309_DataDeal.h'):
        text = (SOURCE / name).read_text(encoding='utf-8',errors='replace')
        headers += '\n'.join(line for line in text.splitlines() if not line.startswith('#include'))+'\n'
    code = code.replace('/* PARAMETER_HEADERS */',headers)
    log = (SOURCE / 'LogRecord.c').read_text(encoding='utf-8')
    log_code = log[:log.index('void App_LogRecord(void)')]
    log_code += log[log.index('void Sci_ACK_0x03_ReadRegs_EventRecord('):log.index('void Sci_WrReg_0x06_Reset_EventRecord(')]
    code = code.replace('/* LOG_SOURCE */', log_code.replace('#include "main.h"', ''))
    soc = '\n'.join(line for line in (SOURCE / 'SOC.c').read_text(encoding='utf-8').splitlines()
                    if not line.startswith('#include'))
    sci = (SOURCE / 'Sci_Upper.c').read_text(encoding='utf-8')
    def function(signature, source=sci):
        start = source.index(signature)
        brace = source.index('{', start)
        while ';' in source[start:brace]:
            start = source.index(signature, start + len(signature))
            brace = source.index('{', start)
        depth = 0
        for position in range(brace, len(source)):
            depth += (source[position] == '{') - (source[position] == '}')
            if depth == 0:
                return source[start:position+1] + '\n'
        raise ValueError(signature)
    afe = (SOURCE / 'SH367309_DataDeal.c').read_text(encoding='utf-8')
    afe_tables = afe[afe.index('static const UINT16 s_sh_afe_ocd1v_occv'):
                     afe.index('#define SH367309_EEPROM_PROFILE_BYTES')]
    config = '\n'.join(line for line in (SOURCE / 'Config.c').read_text(encoding='utf-8').splitlines()
                       if not line.startswith('#include'))
    code = code.replace('/* PRODUCTION_SOURCE */',
                        'static const UINT16 iSheldTemp_10K_NTC[141]={0};\n' +
                        afe_tables + function('UINT8 AFE_ValidateSettings(', afe) + config + '\n' + flash)
    for signature in ('static void Sci_SetWrError(', 'static UINT16 Sci_GetWrRegNum(',
                      'static UINT16 Sci_GetWrValue(', 'static UINT8 Sci_WrRegsByteCountValid(',
                      'static UINT8 Sci_RangeFits(', 'static UINT8 Sci_RangeOverlaps(',
                      'static void Sci_CopyWords(', 'static UINT8 Sci_WrValuesInRange(',
                      'static void Sci_WriteWordsFromRequest(', 'static void Sci_ApplyOtherElementSideEffects(',
                      'void Sci_WrRegs_0x10_OtherElement(', 'void Sci_WrReg_0x06_Reset_OtherCanAdd('):
        soc += function(signature)
    cases = (ROOT / 'tools/soc_persistence_cases.c').read_text(encoding='utf-8')
    code = code.replace('/* SOC_PERSISTENCE_TESTS */', cases.replace('/* SOC_AND_PARAMETER_SOURCE */', soc))
    runtime_cases = (ROOT / 'tools/storage_runtime_cases.c').read_text(encoding='utf-8')
    runtime = (SOURCE / 'Runtime.c').read_text(encoding='utf-8')
    monitor = (SOURCE / 'System_Monitor.c').read_text(encoding='utf-8')
    runtime_source = '\n'.join(line for line in runtime.splitlines() if not line.startswith('#include'))
    runtime_source += '\n' + function('void SystemRuntime_ObservePersistentFailures(', monitor)
    code = code.replace('/* STORAGE_RUNTIME_TESTS */',
                        runtime_cases.replace('/* IAP_SOURCE */', iap_source)
                                     .replace('/* RUNTIME_AND_DELAY_SOURCE */', runtime_source))
    path = output / 'storage.c'
    path.write_text(code, encoding='utf-8')
    exe = output / 'storage.exe'
    result = subprocess.run([str(compiler), '/nologo', '/W3', '/utf-8', '/TC', '/std:c11',
                             '/DPROJECT_CFG_DEFAULTS_REVISION=2',
                             '/I' + str(SOURCE), str(path), '/Fe:' + str(exe),
                             '/Fo:' + str(output / 'storage.obj')], cwd=output, env=env,
                            capture_output=True, text=True, errors='replace')
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    subprocess.run([str(exe)], cwd=output, check=True)

    print(f'Host evidence only; files: {output}')


if __name__ == '__main__':
    main()
