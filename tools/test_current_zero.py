"""Compile real D009 zero-current and MOS-gate functions with hardware mocks.

Run from a VS Developer shell, or set CC to gcc/clang. Optional:
  python -B tools/test_current_zero.py --reference-root E:/TODO/103-309-template
All generated files stay in the user temporary directory.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "103 + 309/Project/Source"


def read(path):
    return path.read_bytes().decode("latin1").replace("\r\n", "\n")


def function_source(source, name):
    match = re.search(r"^(?:static )?\w+ " + re.escape(name) + r"\([^;]*?\)\s*\{",
                      source, re.MULTILINE)
    if not match:
        raise RuntimeError("Missing production function: " + name)
    pos, depth = match.end(), 1
    while depth:
        depth += (source[pos] == "{") - (source[pos] == "}")
        pos += 1
    body = source[match.start():pos]
    # Reference logging is irrelevant to arithmetic and not linked into this host.
    body = re.sub(r"\s*log_[iw]\(.*?\);", "", body, flags=re.DOTALL)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", body, flags=re.DOTALL)


CURRENT = [
    "BmsCurrent_RawToSigned", "BmsCurrent_AbsI32", "SH309_CurrentRawX4To_mAX4",
    "BmsCurrent_ApplyCalibration_mAX4", "BmsCurrent_mAX4To_mA", "BmsCurrent_Deadband_mA",
    "BmsCurrent_mAX4ToReport", "BmsCurrent_ApplyBootZeroX4", "BmsCurrent_BootZeroFail",
    "SH309_CurrentWaitFreshSample", "SH309_CurrentPrepareBootZero", "SH309_CurrentCheckBootZeroSafe",
    "SH309_CurrentReadRaw", "BmsCurrent_BootZeroCalibrate", "BmsCurrent_IsBootZeroValid",
    "BmsCurrent_GetBootZeroStatus", "BmsCurrent_GetBootZeroRawX4", "BmsCurrent_GetCurrent_mA",
    "BmsCurrent_Update", "DataLoad_Current", "open_ctlc", "close_ctlc",
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference-root", type=Path)
    args = parser.parse_args()
    cc = os.environ.get("CC") or next(
        (shutil.which(name) for name in ("clang", "gcc", "cl") if shutil.which(name)), None)
    if not cc:
        raise SystemExit("Run from a VS Developer shell or set CC to gcc/clang.")
    base = Path(os.environ.get("LOCALAPPDATA", tempfile.gettempdir())) / "CodexTemp/d009"
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="boot-zero-", dir=base) as work:
        work = Path(work)
        current = read(SOURCE / "DataDeal.c")
        constants = "\n".join(re.findall(
            r"^#define (?:SH309_CADC|BOOT_CURRENT|CURRENT_|AFE_CURRENT_KB_)\w+[^\n]*",
            current, re.MULTILINE))
        state = "\n".join(re.findall(
            r"^static (?:INT32|UINT8) g_(?:i32BootCurrentZeroRawX4|u8BootCurrentZeroStatus|i32Current_mA) = [^;]+;",
            current, re.MULTILINE))
        header = read(SOURCE / "DataDeal.h").replace('#include "conf.h"', "")
        header = re.sub(r"/\*.*?\*/|//[^\n]*", "", header, flags=re.DOTALL)
        (work / "DataDeal.h").write_text(header, encoding="latin1")
        (work / "current_constants.h").write_text(constants)
        conf = re.search(r"typedef union __MTP_REG_CONF.*?}MTP_REG_CONF;",
                         read(SOURCE / "SH367309_Func.h"), re.DOTALL)[0]
        conf = re.sub(r"/\*.*?\*/|//[^\n]*", "", conf, flags=re.DOTALL)
        (work / "mtp_conf.h").write_text(conf, encoding="latin1")
        bodies = [state] + [function_source(current, name) for name in CURRENT]
        for file, names in {
            "MosStartup.c": ["MosStartup_WriteMosState", "MosStartup_Is5vChargeActive",
                             "MosStartup_OpenChargeCloseDischarge", "MosStartup_OpenDischargeCloseCharge",
                             "MosStartup_EnterFactoryMode", "MosStartup_ApplyInitialState"],
            "SH367309_Func.c": ["SH367309_Enable_AFE_Wdt_Cadc_Drivers", "SH367309_DriverMos_Ctrl"],
            "I2C_AFE1.c": ["InitAFE1"],
            "conf/conf.c": ["InitIO"],
            "Runtime.c": ["Runtime_Boot"],
        }.items():
            text = read(SOURCE / file)
            bodies.extend(function_source(text, name) for name in names)
        if args.reference_root:
            reference = read(args.reference_root / "103 + 309/Project/Source/DataDeal.c")
            names = CURRENT[:8] + CURRENT[14:19]
            ref_state = state
            ref_functions = "\n".join(function_source(reference, name) for name in names)
            for name in names + ["g_i32BootCurrentZeroRawX4", "g_u8BootCurrentZeroStatus", "g_i32Current_mA"]:
                ref_state = re.sub(r"\b" + name + r"\b", "ref_" + name, ref_state)
                ref_functions = re.sub(r"\b" + name + r"\b", "ref_" + name, ref_functions)
            bodies += [ref_state, ref_functions]
        (work / "production.inc").write_text("\n\n".join(bodies), encoding="latin1")
        shutil.copyfile(ROOT / "tools/current_zero_host_test.c", work / "test.c")
        exe = work / ("test.exe" if os.name == "nt" else "test")
        defines = ["__VIRTURE_CURRENT__"] + (["TEST_REFERENCE"] if args.reference_root else [])
        if Path(cc).name.lower() in ("cl", "cl.exe"):
            cmd = [cc, "/nologo", "/W3", "/WX", "/O2", *["/D" + d for d in defines],
                   "test.c", "/Fe:" + str(exe)]
        else:
            cmd = [cc, "-std=c99", "-Wall", "-Wextra", "-O2", *["-D" + d for d in defines],
                   "test.c", "-o", str(exe)]
        subprocess.run(cmd, cwd=work, check=True)
        subprocess.run([str(exe)], cwd=work, check=True)


if __name__ == "__main__":
    main()
