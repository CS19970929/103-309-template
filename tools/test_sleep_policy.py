"""Exercise the real switch and low-power policy; no firmware images or board I/O."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'103 + 309/Project/Source'

def function(text,signature):
    start=text.index(signature)
    brace=text.index('{',start)
    depth=0
    for pos in range(brace,len(text)):
        depth+=(text[pos]=='{')-(text[pos]=='}')
        if depth==0: return text[start:pos+1]
    raise ValueError(signature)

def main():
    parent=Path(tempfile.gettempdir())/'CodexTemp/103-309-copy'
    parent.mkdir(parents=True,exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='sleep-host-',dir=parent))
    vs=Path(r'C:\Program Files\Microsoft Visual Studio\2022\Community')
    if not (vs/'Common7/Tools/VsDevCmd.bat').exists():
        vs=Path(r'C:\Program Files\Microsoft Visual Studio\2022\Enterprise')
    setup=output/'compiler-env.bat'
    setup.write_text('@echo off\ncall "'+str(vs/'Common7/Tools/VsDevCmd.bat')+'" -no_logo -arch=x64 -host_arch=x64 >nul\nset\n')
    env=os.environ.copy()
    for line in subprocess.check_output(['cmd.exe','/d','/c',str(setup)],text=True,errors='replace').splitlines():
        key,sep,value=line.partition('=')
        if sep and key: env[key]=value
    compiler=sorted((vs/'VC/Tools/MSVC').glob('*/bin/Hostx64/x64/cl.exe'))[-1]
    code=(ROOT/'tools/sleep_policy_cases.c').read_text(encoding='utf-8')
    for marker,name in (('SLEEP_SOURCE','SleepDeal.c'),('RTC_SOURCE','rtc_sleep.c')):
        text=(SOURCE/name).read_text(encoding='utf-8')
        code=code.replace('/* '+marker+' */','\n'.join(line for line in text.splitlines() if not line.startswith('#include')))
    afe=(SOURCE/'rtc_sleep_afe_sh367309.c').read_text(encoding='utf-8')
    code=code.replace('/* AFE_WAKE_SOURCE */',afe[afe.index('UINT8 RtcSleep_AfePortHasAfeWake('):])
    port=(SOURCE/'rtc_sleep_port.c').read_text(encoding='utf-8')
    code=code.replace('/* RESET_SLEEP_SOURCE */',function(port,'void RtcSleep_PortCommitResetSleep('))
    code=code.replace('/* RTC_STOP_SOURCE */',function(port,'void RtcSleep_PortEnterStop('))
    monitor=(SOURCE/'System_Monitor.c').read_text(encoding='utf-8')
    timer='static UINT32 s_persistent_error_tick;\nstatic UINT8 s_persistent_error_tracking;\n'
    timer+=function(monitor,'void SystemRuntime_PausePersistentFailureTimers(')+'\n'
    timer+=function(monitor,'void SystemRuntime_ObservePersistentFailures(')
    code=code.replace('/* ERROR_SLEEP_SOURCE */',timer)
    path=output/'sleep.c'; path.write_text(code,encoding='utf-8')
    for mode in (0,1):
        exe=output/f'sleep-{mode}.exe'
        result=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11','/I'+str(SOURCE),
            f'/DPROJECT_CFG_SWITCH_MODE={mode}',str(path),'/Fe:'+str(exe),
            '/Fo:'+str(output/f'sleep-{mode}.obj')],cwd=output,env=env,capture_output=True,text=True,errors='replace')
        if result.returncode: raise RuntimeError(result.stdout+result.stderr)
        subprocess.run([str(exe)],cwd=output,check=True)
    guard=output/'guard.c'
    guard.write_text('#include "conf/Project_BuildGuard.h"\n')
    for mode in (-1,0,1,2):
        result=subprocess.run([str(compiler),'/nologo','/EP','/TC','/I'+str(SOURCE),
            f'/DPROJECT_CFG_SWITCH_MODE={mode}',str(guard)],cwd=output,env=env,capture_output=True)
        assert (result.returncode==0)==(mode in (0,1)),result.stderr.decode(errors='replace')
    print('PASS switch mode guard: accepts 0/1, rejects -1/2')
    stop=(ROOT/'tools/stop_entry_cases.c').read_text(encoding='utf-8')
    stop=stop.replace('/* STOP_ENTRY_SOURCE */',function(
        (SOURCE/'conf/conf.c').read_text(encoding='utf-8'),'void Sys_StopMode('))
    path=output/'stop-entry.c'; path.write_text(stop,encoding='utf-8')
    exe=output/'stop-entry.exe'
    result=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11',str(path),
        '/Fe:'+str(exe),'/Fo:'+str(output/'stop-entry.obj')],cwd=output,env=env,capture_output=True,text=True,errors='replace')
    if result.returncode: raise RuntimeError(result.stdout+result.stderr)
    subprocess.run([str(exe)],cwd=output,check=True)
    clock=(ROOT/'tools/rtc_clock_cases.c').read_text(encoding='utf-8')
    clock=clock.replace('/* RTC_INIT_SOURCE */',function(
        (SOURCE/'RTC.c').read_text(encoding='utf-8'),'UINT8 Init_RTC('))
    path=output/'rtc-clock.c'; path.write_text(clock,encoding='utf-8')
    exe=output/'rtc-clock.exe'
    result=subprocess.run([str(compiler),'/nologo','/W3','/TC','/std:c11',str(path),
        '/Fe:'+str(exe),'/Fo:'+str(output/'rtc-clock.obj')],cwd=output,env=env,capture_output=True,text=True,errors='replace')
    if result.returncode: raise RuntimeError(result.stdout+result.stderr)
    subprocess.run([str(exe)],cwd=output,check=True)
    print(f'Host evidence only; files: {output}')

if __name__=='__main__': main()
