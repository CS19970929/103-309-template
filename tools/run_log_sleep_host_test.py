"""Run the real log/sleep C sources with hardware mocks, outside the worktree.

Windows: run from a VS Developer shell; otherwise provide gcc/clang via CC.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "103 + 309/Project/Source"

MOCK_MAIN = r'''
#ifndef TEST_MAIN_H
#define TEST_MAIN_H
#include <stdint.h>
#include <string.h>
typedef uint8_t UINT8;
typedef int8_t INT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
#define DEBUG_WATCH_ENABLED 0
#define PROJECT_CFG_LOG_RECORD_REPEAT_MIN_INTERVAL_SEC 3600
#include "LogRecord.h"
#include "SleepDeal.h"
static void LogEvent_Record(UINT8 temp, LogEventArray event, UINT32 *seconds);
enum { NORMAL_MODE, HICCUP_MODE, DEEP_MODE, NO_SLEEP };
enum irqWakeup { NO_IRQ, bms_keyirq, soc_key };
static enum irqWakeup g_irq_t;
static struct { struct { UINT8 b1Sys1000msFlag; } bits; } g_st_SysTimeFlag;
static struct { struct { struct {
 UINT8 b1CellOvp,b1BatOvp,b1IchgOcp,b1CellUvp,b1BatUvp,b1IdischgOcp;
 UINT8 b1CellChgUtp,b1CellDischgUtp,b1CellChgOtp,b1CellDischgOtp,b1VcellDeltaBig;
} bits; } unMdlFault_Third; struct { UINT16 u16Soc; } SocElement; } g_stCellInfoReport;
struct RS485MSG { UINT8 u16Buffer[8], AckType, ErrorType; };
enum { ERROR_STATUS_AFE1, ERROR_STATUS_AFE2, ERROR_STATUS_EEPROM_STORE,
 ERROR_STATUS_EEPROM_COM, ERROR_STATUS_CBC_DSG, ERROR_EEPROM_STORE };
enum { RS485_ACK_NEG, RS485_ERROR_CMD_INVALID, RS485_ERROR_DATA_INVALID };
enum { GPIO_CHG_IN=1, GPIO_SOC_KEY, GPIO_MAIN_SW, GPIO_SOC_LED_25 };
enum { PIN_CHG_IN, PIN_SOC_KEY, PIN_MAIN_SW, PIN_SOC_LED_25 };
enum { Bit_RESET, Bit_SET, ENABLE=1, RCC_APB1Periph_PWR=1, RCC_APB1Periph_BKP=2 };
enum { IRQDBG_PHASE_SLEEP_PREPARE, IRQDBG_PHASE_RESET_SLEEP_WAIT,
 IRQDBG_PHASE_STOP_WAIT, IRQDBG_PHASE_STOP_WAKE_RAW, BKP_DR2=2, BKP_DR3=3 };
#define FLASH_NORMAL_SLEEP_VALUE 0x1234
#define FLASH_DEEP_SLEEP_VALUE 0x1235
#define FLASH_HICCUP_SLEEP_VALUE 0x1236
#define FLASH_SLEEP_CHARGER_WAKE_VALUE 0x1237
#define FLASH_SLEEP_RESET_VALUE 0xffff
#define BOOT_FLAG_RESET_VALUE FLASH_SLEEP_RESET_VALUE
#define LEDBAR_SOC_DISPLAY_10MS 500
#define MCU_RESET() test_reset()
#define __delay_ms(ms) test_delay(ms)
UINT8 StorageFlash_SaveLogData(UINT8 point, const UINT8 records[100][2]);
UINT8 StorageFlash_LoadLogData(UINT8 *point, UINT8 records[100][2]);
UINT8 System_ERROR_UserCallback(int code);
int MosStartup_Is5vChargeActive(void);
int GPIO_ReadInputDataBit(int port, int pin);
void LedBar_SetSleep(UINT8 value);
void LowPowerSleep_SaveResetState(void);
void InitAFE1_Sleep(UINT8 mode);
void AFE_Sleep(void);
void test_reset(void);
void RCC_APB1PeriphClockCmd(int clock, int enable);
void PWR_BackupAccessCmd(int enable);
void BKP_WriteBackupRegister(int reg, UINT16 value);
UINT16 BKP_ReadBackupRegister(int reg);
void IrqDebug_SetPhase(UINT8 phase);
void LedBar_PrepareForStop(void);
void LedBar_ShowSleepSocPreview(void);
void GPIO_WriteBit(int port, int pin, int level);
void test_delay(int ms);
void Sys_StopMode(void);
void Init_RTC(void);
void IOstatus_RTCMode(void);
void InitWakeUp_RTCMode(void);
void IORecover_RTCMode(void);
void IOstatus_NormalMode(void);
void InitWakeUp_NormalMode(void);
void IORecover_NormalMode(void);
void IOstatus_DeepMode(void);
void InitWakeUp_DeepMode(void);
void IORecover_DeepMode(void);
#endif
'''


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log-only", action="store_true")
    args = parser.parse_args()
    cc = os.environ.get("CC") or next(
        (shutil.which(name) for name in ("clang", "gcc", "cl") if shutil.which(name)), None
    )
    if not cc:
        raise SystemExit("Set CC to gcc/clang, or run from a VS Developer shell (cl).")
    base = Path(os.environ.get("LOCALAPPDATA", tempfile.gettempdir())) / "CodexTemp/d009"
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="log-sleep-test-", dir=base) as work:
        work = Path(work)
        for name in ("LogRecord.c", "LogRecord.h", "SleepDeal.c", "SleepDeal.h", "LowPowerSleep.h"):
            shutil.copyfile(SOURCE / name, work / name)
        for name in ("DebugWatch.h", "IrqDebug.h"):
            (work / name).write_text("/* hardware mock */\n")
        (work / "main.h").write_text(MOCK_MAIN)
        shutil.copyfile(ROOT / "tools/log_sleep_host_test.c", work / "test.c")
        define = [] if args.log_only else ["-DTEST_SLEEP_OWNER"]
        exe = work / ("test.exe" if os.name == "nt" else "test")
        if Path(cc).name.lower() in ("cl", "cl.exe"):
            cmd = [cc, "/nologo", "/W3", "/utf-8", "/D_CRT_SECURE_NO_WARNINGS",
                   *[item.replace("-D", "/D", 1) for item in define], "test.c", "/Fe:" + str(exe)]
        else:
            cmd = [cc, "-std=c99", "-Wall", "-Wextra", *define, "test.c", "-o", str(exe)]
        subprocess.run(cmd, cwd=work, check=True)
        subprocess.run([str(exe)], cwd=work, check=True)


if __name__ == "__main__":
    main()
