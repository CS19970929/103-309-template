"""Test real UART/Modbus C with host stubs; all outputs stay in user temp."""
from pathlib import Path
import os,subprocess,re,sys
sys.stdout.reconfigure(errors="replace")
import tempfile
ROOT=Path(__file__).resolve().parents[1]
src=ROOT/'103 + 309/Project/Source'
parent=Path(tempfile.gettempdir())/'CodexTemp/103-309-copy/uart-tests'
parent.mkdir(parents=True,exist_ok=True)
out=Path(tempfile.mkdtemp(prefix='run-',dir=parent))
sci=(src/'Sci_Upper.c').read_text(encoding='utf-8'); hdr=(src/'Sci_Upper.h').read_text(encoding='utf-8',errors='replace')
pub=(src/'PubFunc.c').read_text(encoding='utf-8')
def func(text,sig):
 start=text.index(sig);brace=text.index('{',start)
 while ';' in text[start:brace]: start=text.index(sig,start+len(sig));brace=text.index('{',start)
 depth=0
 for pos in range(brace,len(text)):
  depth+=(text[pos]=='{')-(text[pos]=='}')
  if depth==0:return text[start:pos+1]+'\n'
 raise ValueError(sig)
def decl(text,sig):
 start=text.index(sig);return text[start:text.index('};',start)+2]+'\n'
pre=r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
typedef uint8_t UINT8; typedef uint16_t UINT16; typedef uint32_t UINT32;
typedef int8_t INT8; typedef int16_t INT16; typedef int32_t INT32;
'''
pre+='\n'.join(line for line in hdr.splitlines() if line.startswith('#define'))+'\n'
pre+=decl(hdr,'enum RS485_CMD_E {')+decl(hdr,'enum RS485_CMD_RW_E {')+decl(hdr,'struct RS485MSG {')
pre+='\n'.join(line for line in (src/'DataDeal.h').read_text(encoding='utf-8').splitlines()
               if line.startswith('#define') and any(name in line for name in
                   ('BMS_SOFTWARE_VERDION_DEFAULT','BMS_HARDWARE_VERDION_DEFAULT','BMS_SERIAL_NUMBER_DEFAULT')))+'\n'
pre+=(src/'ProductionID.h').read_text(encoding='utf-8')+'\n'
pre+=decl((src/'DataDeal.h').read_text(encoding='utf-8'),'enum tagInfoForKBArray {')
pre+=r'''
#define E2P_PARA_NUM_PROTECT 65
#define E2P_PARA_NUM_OTHER_ELEMENT1 32
#define E2P_PARA_NUM_RTC 12
#define SOC_TABLE_SIZE 42
#define AFE_PARAMETES_TOTAL_LENGTH 24
#define RS485_ADDR_RW_AFE_PARAMETER 0x2400
#define FLASH_STORAGE_LOG_RECORD_COUNT 100
#define Record_len 10
static UINT8 g_u8SCITxBuff[SCI_TX_BUF_LEN];
static UINT16 Fault_record_Third[Record_len];
static UINT8 FaultPoint_Third;
PRODUCTION_ID_INFO ProductionInfor;
void Sci_Deal_ReadRegs_0x03(struct RS485MSG *s);
static int writes;
static void SleepDeal_RecordExternalComm(void) {}
static void Sci_Deal_WrReg_0x06(struct RS485MSG *s) { ++writes; }
static void Sci_Deal_WrRegs_0x10(struct RS485MSG *s) { ++writes; }
static void fill(UINT8 *p,UINT8 value) { memset(p,value,SCI_TX_BUF_LEN); }
static void Sci_ACK_0x03_ReadRegs_Data(struct RS485MSG *s,UINT8 *p) { fill(p,0xd0); }
static UINT16 AFE_GetParameterApplyStatus(void) { return 2U; }
UINT16 StorageFlash_GetDiagnostics(void);
static void Sci_ACK_0x03_RW_AFE_Parameters(struct RS485MSG *s,UINT8 *p) { fill(p,0x24); }
static void Sci_ACK_0x03_RW_Data_OtherCanAdd(struct RS485MSG *s,UINT8 *p) { fill(p,0x23); }
static void Sci_ACK_0x03_RW_Data_Other(struct RS485MSG *s,UINT8 *p) { fill(p,0x22); }
static void Sci_ACK_0x03_RW_Data_Pro(struct RS485MSG *s,UINT8 *p) { fill(p,0x21); }
static void Sci_ACK_0x03_RW_Data_Cali(struct RS485MSG *s,UINT8 *p) { fill(p,0x20); }
static void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 *p) {fill(p,0xe0);}
UINT8 StorageFlash_ReadBatteryNumber(UINT8 *number);
'''
code=pre+sci[sci.index('enum SCI_READ_BLOCK {'):sci.index('void Sci_WrRegs_0x10_CalibCoef(')]+func(pub,'UINT16 Sci_CRC16RTU(')
for sig in ['static void Sci_SetWrError(', 'static UINT8 Sci_RangeFits(', 'static const struct SCI_READ_WINDOW *Sci_FindReadWindow(',
            'static void Sci_PutWordBE(', 'static void Sci_PutZeroWordsBE(', 'static UINT8 Sci_RecordBackIndex(',
            'static void Sci_PutFactoryAgingStatusWords(',
            'void Sci_ACK_0x03_ReadRegs_LCD(', 'static void Sci_LoadReadData(', 'void Sci_ACK_0x03(', 'UINT8 Sci_HostReadWords(', 'void Sci_ACK_0x06_0x10(',
            'void CRC_verify(', 'void Sci_Deal_ReadRegs_0x03(', 'void Sci_ResetMessage(',
            'UINT8 Sci_ModbusFeed(', 'UINT8 Sci_ModbusFrameValid(',
            'void Sci_ModbusProcessFrame(']:code+=func(sci,sig)
code+=r'''
UINT16 StorageFlash_GetDiagnostics(void) { return 0U; }
UINT8 StorageFlash_ReadBatteryNumber(UINT8 *number) { memset(number,'0',11); return 1; }
static int frame(struct RS485MSG *s, UINT8 slave,UINT8 function,UINT16 address,UINT16 value,int corrupt) {
 UINT8 p[8]; UINT16 crc; int i,complete=0;
 p[0]=slave;p[1]=function;p[2]=(UINT8)(address>>8);p[3]=(UINT8)address;p[4]=(UINT8)(value>>8);p[5]=(UINT8)value;
 crc=Sci_CRC16RTU(p,6);p[6]=(UINT8)crc;p[7]=(UINT8)(crc>>8);if(corrupt)p[7]^=1;
 Sci_ResetMessage(s);
 for(i=0;i<8;++i)complete+=Sci_ModbusFeed(s,p[i]);
 if(complete)Sci_ModbusProcessFrame(s);
 return complete;
}
static int check(const char *name,int ok) { printf("%s %s\n",ok?"PASS":"FAIL",name);return !ok; }
int main(void) {
 struct RS485MSG s; int failed=0,i,complete=0; UINT8 p[8]={1,3,0xd0,0,0,1};UINT16 crc;
 assert(frame(&s,1,3,0xd000,1,0)==1 && s.AckLenth==7);
 printf("normal_read reply=%u data=%02x%02x\n",s.AckLenth,s.u16Buffer[3],s.u16Buffer[4]);
 frame(&s,0,6,0x1102,1,0); printf("broadcast_write writes=%d reply=%u\n",writes,s.AckLenth);
 failed+=check("broadcast write executes without reply",writes==1 && s.AckLenth==0);
 frame(&s,1,3,0xd000,1,1); printf("bad_crc reply=%u function=%02x error=%02x\n",s.AckLenth,s.u16Buffer[1],s.u16Buffer[2]);
 failed+=check("CRC-invalid request is silently discarded",s.AckLenth==0);
 crc=Sci_CRC16RTU(p,6);p[6]=(UINT8)crc;p[7]=(UINT8)(crc>>8);Sci_ResetMessage(&s);
 for(i=0;i<3;++i)complete+=Sci_ModbusFeed(&s,p[i]);
 /* USART IDLE is disabled; timed gap checks are covered below. */
 for(i=3;i<8;++i)complete+=Sci_ModbusFeed(&s,p[i]);
 printf("valid_frame_with_idle completed=%d buffered=%u\n",complete,s.ptr_no);
 failed+=check("legal sub-1.5-character gap retains frame",complete==1);
 frame(&s,1,3,0x2100,1,0); frame(&s,1,3,0xc000,5,0);
 printf("lcd_read reply=%u data=%02x%02x\n",s.AckLenth,s.u16Buffer[3],s.u16Buffer[4]);
 failed+=check("LCD does not reuse prior protection payload",s.u16Buffer[3]!=0x21 || s.u16Buffer[4]!=0x21);
 frame(&s,1,3,0x2000,1,0); frame(&s,1,3,0xc080,5,0);
 printf("aging_read reply=%u data=%02x%02x\n",s.AckLenth,s.u16Buffer[3],s.u16Buffer[4]);
 failed+=check("aging does not reuse prior calibration payload",s.u16Buffer[3]!=0x20 || s.u16Buffer[4]!=0x20);
 for(i=0;i<65536;++i) {
  Sci_ResetMessage(&s);s.u16Buffer[2]=(UINT8)(i>>8);s.u16Buffer[3]=(UINT8)i;s.u16Buffer[5]=1;
  Sci_Deal_ReadRegs_0x03(&s);
  if(s.AckType==RS485_ACK_POS) { Sci_ACK_0x03(&s);assert(s.AckLenth==7); }
 }
 {
  UINT16 words[123]; int before=writes;
  assert(Sci_HostReadWords(0xc002,48,words)==0);
  assert(Sci_HostReadWords(0xc003,1,words)==RS485_ERROR_ADDR_INVALID);
  assert(Sci_HostReadWords(0xc100,16,words)==RS485_ERROR_ADDR_INVALID);
  assert(Sci_HostReadWords(0xd200,18,words)==0);
  assert(Sci_HostReadWords(0xd200,19,words)==RS485_ERROR_ADDR_INVALID);
  assert(Sci_HostReadWords(0xd000,32768,words)==RS485_ERROR_DATA_INVALID);
  frame(&s,0,3,0xd000,1,0); assert(!s.AckLenth && writes==before);
  frame(&s,1,6,0x1102,7,1); assert(!s.AckLenth && writes==before);
 }
 puts("PASS all 65536 single-word address classifications and replies stay bounded in this harness");
 printf("failures=%d\n",failed);return failed?1:0;
}
'''
(out/'uart_contract_probe.c').write_text(code,encoding='utf-8')
vs=Path(r'C:/Program Files/Microsoft Visual Studio/2022/Community')
if not (vs/'Common7/Tools/VsDevCmd.bat').exists():
    vs=Path(r'C:\Program Files\Microsoft Visual Studio\2022\Enterprise')
setup=out/'compiler-env.bat';setup.write_text('@echo off\ncall "'+str(vs/'Common7/Tools/VsDevCmd.bat')+'" -no_logo -arch=x64 -host_arch=x64 >nul\nset\n')
env=os.environ.copy()
for line in subprocess.check_output(['cmd.exe','/d','/c',str(setup)],text=True,errors='replace').splitlines():
 key,sep,value=line.partition('=')
 if sep and key:env[key]=value
compiler=sorted((vs/'VC/Tools/MSVC').glob('*/bin/Hostx64/x64/cl.exe'))[-1]
r=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11',str(out/'uart_contract_probe.c'),'/Fe:'+str(out/'uart_contract_probe.exe'),'/Fo:'+str(out/'uart_contract_probe.obj')],cwd=out,env=env,capture_output=True,text=True,errors='replace')
if r.returncode:print(r.stdout,r.stderr);raise SystemExit(r.returncode)
r=subprocess.run([str(out/'uart_contract_probe.exe')],cwd=out,capture_output=True,text=True,errors='replace');print(r.stdout)
if r.returncode: raise SystemExit(r.returncode)

# Compile the actual transport and customer implementation together.
core=code[:code.index('static int frame(')]
cut=core.index('#define')
fixtures=(ROOT/'tools/uart_host_cases.h').read_text(encoding='utf-8')
# Hardware application is covered by test_board_config; transport uses the real UART descriptors.
board_header=(src/'conf/Board_Config.h').read_text(encoding='utf-8')
board_source=(src/'conf/Board_Config.c').read_text(encoding='utf-8')
for name in ('BoardIoGroup','BoardIrqConfig','BoardUartConfig'):
    end=board_header.index('} '+name+';')+len('} '+name+';')
    fixtures+='\n'+board_header[board_header.rfind('typedef ',0,end):end]+'\n'
for name in ('g_board_uart1','g_board_uart2'):
    fixtures+=decl(board_source,'const BoardUartConfig '+name)
fixtures+=r'''
static void Board_InitIoGroup(BoardIoGroup group) {
    assert(group==BOARD_INIT_UART1 || group==BOARD_INIT_UART2);
}
static void Board_EnableIrq(const BoardIrqConfig *config) {
    assert(config->preemption_priority==1 && config->sub_priority==3);
}
'''
combo=core[:cut]+fixtures+'\n'+core[cut:]
combo=combo.replace(func(combo,'UINT8 StorageFlash_ReadBatteryNumber('),'')
combo=combo.replace(func(combo,'UINT16 StorageFlash_GetDiagnostics('),'')
combo=combo.replace('static void SleepDeal_RecordExternalComm(void) {}',
                    'static void SleepDeal_RecordExternalComm(void) { ++comm_activity; }')
for name in ('struct SOC_CAL_ELEMENT_UPPER {','struct MDLCHGFAULT_BITS',
             'union  MDLCHGFAULT_REG','struct stCell_Info {'):
    combo+=decl(hdr,name)
combo+=r'''
static struct stCell_Info g_stCellInfoReport;
static UINT8 SeriesNum=7;
static INT32 measured_ma;
static INT32 AfeCurrent_GetCurrent_mA(void) { return measured_ma; }
static struct { struct { UINT16 curValue; } u16TChgOTp,u16VcellOvp,u16VcellUvp,
    u16VcellOvp_Rcv,u16VcellUvp_Rcv,u16IchgOcp_First,u16IdsgOcp_First;
} AFE_Parameters_RS485_Struction;
static struct { struct { struct { UINT8 SC; } bits; } REG_BSTATUS1; } SH367309_Reg_Store;
'''
# Exercise the actual report serializer, including its fixed historical offsets.
combo=combo.replace('static void Sci_ACK_0x03_ReadRegs_Data(struct RS485MSG *s,UINT8 *p) { fill(p,0xd0); }',
                    'void Sci_ACK_0x03_ReadRegs_Data(struct RS485MSG *s,UINT8 *p);')
combo+=(src/'System_Monitor.h').read_text(encoding='utf-8',errors='replace')+'\n'
combo+=decl((src/'RTC.h').read_text(encoding='utf-8',errors='replace'),'struct RTC_ELEMENT {')
combo+=r'''
volatile struct SYSTEM_ERROR System_ErrFlag;
static struct RTC_ELEMENT RTC_time;
static UINT16 Fault_record_Third2[Record_len];
static UINT8 FaultPoint_Third2;
#define OPEN 1
#define RCC_APB1Periph_PWR 1
#define RCC_APB1Periph_BKP 2
#define FAULT_BKP_REASON_REG 11
#define FAULT_BKP_REASON_INV_REG 12
static void PWR_BackupAccessCmd(int enabled) {}
static UINT16 BKP_ReadBackupRegister(int reg) { return reg==11 ? 0x4846U : (UINT16)~0x4846U; }
UINT32 SystemRuntime_GetStatusSnapshot(void) { return 0x12345678UL; }
static struct { UINT16 Cell[16]; } Registers_AFE1;
'''
combo+=func(sci,'static void Sci_PutLatestFaultWords(')+func(sci,'void Sci_ACK_0x03_ReadRegs_Data(')
data=(src/'DataDeal.c').read_text(encoding='utf-8')
afe=(src/'I2C_AFE1.c').read_text(encoding='utf-8')
combo+='\n'.join(line for line in (src/'main.h').read_text(encoding='utf-8').splitlines()
                if line.startswith('#define U16_SwapEndian'))+'\n'
combo+='\n'.join(line for line in afe.splitlines() if line.startswith('#define AFE_CELL_MAX_MV'))+'\n'
combo+=func(afe,'UINT8 AfeCell_DecodeMv(')
start=data.index('const unsigned char SeriesSelect_AFE1')
combo+=data[start:data.index('};',start)+2]+'\n'+func(data,'void DataLoad_CellVolt(')
combo+=(src/'rtc_sleep.h').read_text(encoding='utf-8')+'\n'
combo+='static void LowPower_Request(enum _SLEEP_MODE mode);\n'

# Use the real statistics storage as well as the real UART/protocol code.
flash_stub=(ROOT/'tools/storage_host_cases.c').read_text(encoding='utf-8').split('/* STORAGE_HARDWARE_STUBS_END */')[0]
vendor=(ROOT/'103 + 309/Project/STM32F10x_StdPeriph_Lib_V3.5.0/drivers/stm32f10x.h').read_text(encoding='utf-8',errors='replace')
flash_stub=flash_stub.replace('/* RESET_FLAGS */','\n'.join(line for line in vendor.splitlines()
    if line.lstrip().startswith('#define') and 'RCC_CSR_' in line))
flash=(src/'Flash.c').read_text(encoding='utf-8').split('/* App-to-IAP mailbox. */')[0]
combo+=next(line for line in (src/'conf/Project_Config.h').read_text(encoding='utf-8').splitlines()
            if line.startswith('#define PROJECT_CFG_DEFAULTS_REVISION '))+'\n'
combo+=flash_stub+'\nvoid close_ctlc(void);\nUINT8 Fault_ApplyMosPermits(UINT8,UINT8);\nUINT8 SOC_SaveSnapshotWithLowContext(UINT16);\n'+'\n'.join(line for line in flash.splitlines() if not line.startswith('#include'))
# The storage suite runs the real Config.c validators. This fixture isolates UART.
combo+=r'''
UINT8 Config_IsValid(const CONFIG_DATA *config) { return (UINT8)(config!=0); }
void Config_BuildDefaults(CONFIG_DATA *config) {
    memset(config,0,sizeof(*config)); config->baud_mode=1U;
    memset(config->battery_number,'0',sizeof(config->battery_number));
}
void Config_Apply(const CONFIG_DATA *config) {}
void Config_CaptureParameters(CONFIG_DATA *config) {}
void Config_PackAfe(CONFIG_DATA *config,const UINT16 *words) {}
UINT8 SOC_SaveSnapshotWithLowContext(UINT16 low) { (void)low; return 1U; }
void close_ctlc(void) {}
UINT8 Fault_ApplyMosPermits(UINT8 charge, UINT8 discharge) { assert(!charge && !discharge); return 1U; }
'''
combo+='\n'.join(line for line in (src/'ProductionID.c').read_text(encoding='utf-8').splitlines()
                if not line.startswith('#include'))+'\n'
combo += """static struct { INT8 streak; UINT8 fault; } s_afe_comm={3,0}, s_afe_sample;
static UINT32 sample_dispatch_tick;
static UINT8 AFE_ParametersApplied(void) { return 1U; }
static UINT32 SysTime_Get200msTaskAge(void) { return tick - sample_dispatch_tick; }
"""
combo += next(line for line in data.splitlines() if line.startswith('#define AFE_MAX_CYCLE_GAP_TICKS')) + '\n'
combo += func(data, 'UINT8 AFE_RunSampleOk(')
soc_source=(src/'SOC.c').read_text(encoding='utf-8')
combo+='\n'.join(line for line in soc_source.splitlines() if line.startswith('#define SOC_TIME_'))+'\n'
combo+=func(soc_source,'UINT16 SOC_GetRemainingMinutes(')

# Use the real RAM log serializer and durable clear over Modbus.
log = (src/'LogRecord.c').read_text(encoding='utf-8')
combo = combo.replace('static void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 *p) {fill(p,0xe0);}',
                      'void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 *p);')
log_source = log[:log.index('void App_LogRecord(void)')] + log[log.index('void Sci_ACK_0x03_ReadRegs_EventRecord'):]
combo += '\n'.join(line for line in log_source.splitlines() if not line.startswith('#include')) + '\n'

# Execute real write dispatchers; only unrelated existing commands use stubs.
dispatch=''
for signature in ('void Sci_Deal_WrReg_0x06(', 'void Sci_Deal_WrRegs_0x10('):
    body=func(sci,signature)
    name=signature.split('(')[0].split()[-1]
    dispatch+=body.replace(name+'(', 'Real_'+name+'(',1)
    combo=combo.replace('static '+signature+'struct RS485MSG *s) { ++writes; }',
                        'void Real_'+name+'(struct RS485MSG *s);\nstatic '+signature+
                        'struct RS485MSG *s) { ++writes; Real_'+name+'(s); }')
known={'Sci_SetWrError','Sci_RequestBaudMode','Sci_GetWrRegNum','Sci_IsCalibPairStart',
       'Sci_Deal_WrReg_0x06','Sci_Deal_WrRegs_0x10','Sci_WrReg_0x06_Reset_EventRecord'}
combo+='static UINT8 iap_requests;\nstatic UINT8 AppUpgrade_RequestIap(void) { ++iap_requests; return 1U; }\n'
for name in sorted(set(re.findall(r'\b(Sci_\w+)\(',dispatch))-known):
    if name in ('Sci_WrReg_0x06_BMS_FunctionON','Sci_WrRegs_0x10_FlashConnect'):
        combo+=func(sci,'void '+name+'(')
    elif name=='Sci_WrRegs_0x10_AFE_Parameters':
        combo+='static UINT8 '+name+'(UINT16 a,struct RS485MSG *s) { return 0; }\n'
    elif name=='Sci_WrReg_0x06_Reset_AFE_Parameters':
        combo+='static void '+name+'(struct RS485MSG *s) {}\n'
    else:
        signature=func(sci,'void '+name+'(').split('{',1)[0]
        combo+=signature+'{ }\n'
combo+='UINT8 Sci_RequestBaudMode(UINT16 mode);\n'
for signature in ('static UINT16 Sci_GetWrRegNum(', 'static UINT8 Sci_IsCalibPairStart('):
    combo+=func(sci,signature)
combo+=dispatch
for name in ('Sci_Customer.c','Sci_Uart.c'):
    combo+='\n'.join(line for line in (src/name).read_text(encoding='utf-8').splitlines()
                      if not line.startswith('#include'))+'\n'
can=(src/'Can_HDX.c').read_text(encoding='utf-8')
combo+=func(sci,'UINT8 Sci_HostWriteWords(')
combo+=decl(can,'enum\n{\n\tCOMM_TOOL_CAN_CMD_GET_STATUS')
struct_end=can.index('} CommToolCanRuntime;')+len('} CommToolCanRuntime;')
combo+='\n#define COMM_TOOL_CAN_CMD_QUEUE_SIZE 4U\n'+can[can.rfind('typedef struct',0,struct_end):struct_end]
combo+=r'''
#define CAN_ADRESS_STD_ID 1U
static CommToolCanRuntime s_comm_tool;
static struct { struct { UINT8 b1Sys10msFlag; } bits; } g_st_SysTimeFlag;
static UINT8 can_reply[4];
static void comm_tool_send_frame(UINT8 cmd, UINT8 status, UINT8 value0, UINT8 value1)
{
    can_reply[0]=cmd; can_reply[1]=status; can_reply[2]=value0; can_reply[3]=value1;
}
static void comm_tool_start_read_block_stream(UINT8 count) { s_comm_tool.read_block_count=count; }
static void comm_tool_stop_read_block_stream(void) { s_comm_tool.read_block_count=0U; }
'''
for signature in ('static UINT8 comm_tool_crc_ok(', 'static void comm_tool_fill_crc(',
                  'static UINT8 comm_tool_status_from_host_error(', 'static void comm_tool_handle_cmd_data(',
                  'static void comm_tool_service_enter_iap_delay('):
    combo+=func(can,signature)
cases=(ROOT/'tools/uart_protocol_cases.c').read_text(encoding='utf-8')
# Forward declarations let the wake fixture reuse the transport test helpers.
a=cases.index('int main(void)')
wake=(ROOT/'tools/uart_wake_cases.h').read_text(encoding='utf-8')
rtc=(src/'rtc_sleep.c').read_text(encoding='utf-8')
wake=wake.replace('/* REAL_RTC_FUNCTIONS */',func(rtc,'static bool rtc_sleep_run_hiccup_cycle('))
irq_source=(ROOT/'103 + 309/Project/STM32F10x_StdPeriph_Lib_V3.5.0/drivers/stm32f10x_it.c').read_text(encoding='utf-8')
wake=wake.replace('/* REAL_WAKE_IRQS */',''.join(func(irq_source,'void '+name+'(') for name in ('EXTI3_IRQHandler','EXTI9_5_IRQHandler','EXTI15_10_IRQHandler')))
combo+=(src/'rtc_sleep.h').read_text(encoding='utf-8')+'\n'+cases[:a]+wake+'\n'+cases[a:]
combo=combo.replace('    puts("PASS both UARTs:', '    test_wake_paths();\n    puts("PASS both UARTs:')

(out/'uart_combined.c').write_text(combo,encoding='utf-8')
r=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11','/I'+str(src),
                  str(out/'uart_combined.c'),'/Fe:'+str(out/'uart_combined.exe'),
                  '/Fo:'+str(out/'uart_combined.obj')],cwd=out,env=env,capture_output=True,text=True,errors='replace')
if r.returncode:
    print(r.stdout,r.stderr)
    lines=combo.splitlines()
    for match in re.finditer(r'uart_combined[.]c[(]([0-9]+)[)]',r.stdout+r.stderr):
        line=int(match.group(1))
        for i in range(max(0,line-5),min(len(lines),line+3)):
            print(f'generated C {i+1}: {lines[i]}')
    raise SystemExit(r.returncode)
subprocess.run([str(out/'uart_combined.exe')],cwd=out,check=True)
clock=(ROOT/'tools/uart_clock_cases.c').read_text(encoding='utf-8')
clock=clock.replace('/* REAL_CLOCK_FUNCTION */',
    func((src/'System_Init.c').read_text(encoding='utf-8'),'UINT32 SysTime_GetMicroseconds('))
(out/'uart_clock.c').write_text(clock,encoding='utf-8')
r=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11',
                  str(out/'uart_clock.c'),'/Fe:'+str(out/'uart_clock.exe'),
                  '/Fo:'+str(out/'uart_clock.obj')],cwd=out,env=env,capture_output=True,text=True,errors='replace')
if r.returncode: print(r.stdout,r.stderr);raise SystemExit(r.returncode)
subprocess.run([str(out/'uart_clock.exe')],cwd=out,check=True)

# Compile the read-only product policy against the real write dispatchers too.
readonly=combo[:combo.index('static const UINT8 data1_request')]
readonly=readonly.replace('static void LowPower_Request(enum _SLEEP_MODE mode);',
                          'static void LowPower_Request(enum _SLEEP_MODE mode) {}')
readonly=readonly.replace('#define PROJECT_CFG_HOST_WRITE_ENABLE 1',
                          '#define PROJECT_CFG_HOST_WRITE_ENABLE 0')
readonly=readonly.replace('void Sci_Deal_ReadRegs_0x03(struct RS485MSG *s);',
    'void Sci_Deal_ReadRegs_0x03(struct RS485MSG *s);\nstatic void Sci_SetWrError(struct RS485MSG *s,UINT8 error);')
for signature in ('void Sci_Deal_WrReg_0x06(', 'void Sci_Deal_WrRegs_0x10('):
    stub=func(readonly,'static '+signature)
    readonly=readonly.replace(stub,func(sci,signature))
readonly+=r'''
int main(void) {
    struct RS485MSG m; UINT16 value=7;
    const UINT8 command[]={0xDD,0x5A,0xE1,2,0,3,0xFF,0x1A,0x77};
    Sci_ResetMessage(&m); memcpy(m.u16Buffer,command,sizeof(command)); m.ptr_no=sizeof(command);
    assert(Sci_CustomerFrameValid(&m)); Sci_CustomerProcessFrame(&m);
    assert(m.AckLenth==7 && m.u16Buffer[2]==0x80 && !host_off);
    Sci_ResetMessage(&m); Sci_Deal_WrReg_0x06(&m);
    assert(m.AckType==RS485_ACK_NEG && m.ErrorType==RS485_ERROR_NO_PERMISSION);
    Sci_ResetMessage(&m); Sci_Deal_WrRegs_0x10(&m);
    assert(m.AckType==RS485_ACK_NEG && m.ErrorType==RS485_ERROR_NO_PERMISSION);
    assert(Sci_HostWriteWords(0x1102,&value,1)==RS485_ERROR_NO_PERMISSION);
    assert(Sci_HostWriteWords(0x1008,&value,1)==RS485_ERROR_NO_PERMISSION);
    m.u16Buffer[2]=0x10; m.u16Buffer[3]=8;
    Sci_Deal_WrReg_0x06(&m);
    assert(m.ErrorType==RS485_ERROR_NO_PERMISSION && !s_baud_change_pending);
    m.u16Buffer[2]=0xFF; m.u16Buffer[3]=0xF3;
    Sci_Deal_WrRegs_0x10(&m);
    assert(m.ErrorType==RS485_ERROR_NO_PERMISSION);
    assert(Sci_HostWriteWords(0xFFF0,&value,1)==RS485_ERROR_NO_PERMISSION);
    puts("PASS read-only policy: both Modbus write functions, CAN word writes and customer MOS control rejected");
    return 0;
}
'''
(out/'uart_readonly.c').write_text(readonly,encoding='utf-8')
r=subprocess.run([str(compiler),'/nologo','/W3','/utf-8','/TC','/std:c11','/I'+str(src),
                  str(out/'uart_readonly.c'),'/Fe:'+str(out/'uart_readonly.exe'),
                  '/Fo:'+str(out/'uart_readonly.obj')],cwd=out,env=env,capture_output=True,text=True,errors='replace')
if r.returncode: print(r.stdout,r.stderr);raise SystemExit(r.returncode)
subprocess.run([str(out/'uart_readonly.exe')],cwd=out,check=True)
print('Host evidence only; files: '+str(out))
