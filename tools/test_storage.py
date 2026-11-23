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
    parser.add_argument('--flash-backup', type=Path, help='Use a 128 KiB board readback as the legacy fixture')
    args = parser.parse_args()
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
    # Omit only the unrelated SRAM IAP mailbox and MCU-reset routines.
    flash = flash.split('/* App-to-IAP mailbox. */')[0]
    flash = '\n'.join(line for line in flash.splitlines() if not line.startswith('#include'))
    code = (ROOT / 'tools/storage_host_cases.c').read_text(encoding='utf-8')
    vendor = (ROOT / '103 + 309/Project/STM32F10x_StdPeriph_Lib_V3.5.0/drivers/stm32f10x.h').read_text(encoding='utf-8', errors='replace')
    code = code.replace('/* RESET_FLAGS */', '\n'.join(line for line in vendor.splitlines()
                        if line.lstrip().startswith('#define') and 'RCC_CSR_' in line))
    code = code.replace('/* PRODUCTION_SOURCE */', flash)
    conf = (SOURCE / 'conf/conf.h').read_text(encoding='utf-8')
    data = (SOURCE / 'DataDeal.h').read_text(encoding='utf-8')
    headers = (SOURCE / 'conf/Project_Config.h').read_text(encoding='utf-8') + '\n'
    headers += '#if PROJECT_CFG_BAT_CHEMISTRY == 1\n#define LIFEPO\n#else\n#define TERNARYLI\n#endif\n'
    headers += 'enum { SOC_TABLE_LIFEPO=1, SOC_TABLE_TERNARYLI=2 };\n'
    headers += conf[conf.index('#define   CURR_10A'):conf.index('typedef enum GPIO_TYPE')]
    headers += data[data.index('enum tagInfoForKBArray {'):data.index('enum AFE_CURRENT_ZERO_STATUS_E')]
    for name in ('Fault.h','Heat_Cool.h','SH367309_DataDeal.h'):
        text = (SOURCE / name).read_text(encoding='utf-8',errors='replace')
        headers += '\n'.join(line for line in text.splitlines() if not line.startswith('#include'))+'\n'
    code = code.replace('/* PARAMETER_HEADERS */',headers)
    log = (SOURCE / 'LogRecord.c').read_text(encoding='utf-8')
    log_code = log[:log.index('void App_LogRecord(void)')]
    log_code += log[log.index('void Sci_ACK_0x03_ReadRegs_EventRecord('):log.index('void Sci_WrReg_0x06_Reset_EventRecord(')]
    log_code += log[log.index('UINT8 EEPROM_ResetData_EventRecord_ToDefault(void)'):]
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
                        runtime_cases.replace('/* RUNTIME_AND_DELAY_SOURCE */', runtime_source))
    path = output / 'storage.c'
    path.write_text(code, encoding='utf-8')
    exe = output / 'storage.exe'
    result = subprocess.run([str(compiler), '/nologo', '/W3', '/utf-8', '/TC', '/std:c11',
                             '/I' + str(SOURCE), str(path), '/Fe:' + str(exe),
                             '/Fo:' + str(output / 'storage.obj')], cwd=output, env=env,
                            capture_output=True, text=True, errors='replace')
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    command = [str(exe)]
    if args.flash_backup is not None:
        command.append(str(args.flash_backup.resolve(strict=True)))
    subprocess.run(command, cwd=output, check=True)
    # Check the actual build guard with each bad value, using only disposable
    # header copies. The worktree configuration is never changed by tests.
    guards = output / 'guards'
    guards.mkdir()
    (guards / 'Project_BuildGuard.h').write_bytes((SOURCE / 'conf/Project_BuildGuard.h').read_bytes())
    guard_source = guards / 'guard.c'
    guard_source.write_text('#include "Project_BuildGuard.h"\n')
    config_text = (SOURCE / 'conf/Project_Config.h').read_text(encoding='utf-8')
    def check_guard(values, expected_ok):
        configured = config_text
        for name, value in values.items():
            configured = re.sub(r'(^#define ' + name + r')\s+[^\n]+',
                                lambda match: match[1] + ' ' + str(value), configured, flags=re.M)
        (guards / 'Project_Config.h').write_text(configured, encoding='utf-8')
        checked = subprocess.run([str(compiler), '/nologo', '/EP', '/TC', str(guard_source)],
                                 cwd=guards, env=env, capture_output=True)
        assert (checked.returncode == 0) == expected_ok, checked.stderr.decode(errors='replace')

    gen = 'PROJECT_CFG_STORAGE_UPDATE_GENERATION'
    mask = 'PROJECT_CFG_STORAGE_UPDATE_MASK'
    reset = 'PROJECT_CFG_STORAGE_RESET_GENERATION'
    check_guard({}, True)
    check_guard({reset: 0, gen: 65534, mask: 255}, True)
    check_guard({reset: 65534}, True)
    for values in ({gen: -1}, {gen: 65535}, {mask: -1}, {mask: 512},
                   {gen: 1, mask: 0}, {gen: 0, mask: 1},
                   {reset: -1}, {reset: 65535}, {reset: 1, gen: 1, mask: 255}):
        check_guard(values, False)
    print('PASS storage update generation/mask build guards')

    task = (SOURCE / 'DataDeal.c').read_text(encoding='utf-8')
    task = task[task.index('void App_AFEGet(void)'):]
    # App_AFEGet is currently the last definition; use its balanced body only.
    depth = 0
    for index in range(task.index('{'), len(task)):
        depth += (task[index]=='{')-(task[index]=='}')
        if depth==0:
            task=task[:index+1]
            break
    sampling = (ROOT / 'tools/storage_sampling_cases.c').read_text(encoding='utf-8')
    path = output / 'sampling.c'
    path.write_text(sampling.replace('/* AFE_TASK_SOURCE */',task), encoding='utf-8')
    exe = output / 'sampling.exe'
    result = subprocess.run([str(compiler), '/nologo', '/W3', '/utf-8', '/TC', '/std:c11',
                             str(path), '/Fe:' + str(exe), '/Fo:' + str(output / 'sampling.obj')],
                            cwd=output, env=env, capture_output=True, text=True, errors='replace')
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    subprocess.run([str(exe)], cwd=output, check=True)
    print(f'Host evidence only; files: {output}')


if __name__ == '__main__':
    main()
