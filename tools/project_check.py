#!/usr/bin/env python3
"""Validate the active C073 Keil targets and persistent Flash boundaries."""
import argparse
import re
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "103 + 309" / "Project"
SRC = PROJECT / "Source"
UVPROJ = PROJECT / "Users" / "CommomSH367309_16series_103RCT6_C.uvprojx"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-q", "--quiet", action="store_true")
    args = parser.parse_args()
    errors = []
    def require(condition, message):
        if not condition:
            errors.append(message)
        elif not args.quiet:
            print("OK:", message)
    xml = ET.parse(UVPROJ).getroot()
    targets = xml.findall("./Targets/Target")
    require({t.findtext("TargetName") for t in targets} ==
            {"FD_Release", "FD_Debug"}, "release/debug targets")
    for target in targets:
        name = target.findtext("TargetName")
        paths = [n.text for n in target.findall(".//FilePath") if n.text]
        for path in paths:
            require((UVPROJ.parent / path.replace("\\", "/")).is_file(),
                    name + ": " + path)
        for filename in ("SocEnhance.c", "SOC.c", "Flash.c", "ConfigStore.c",
                         "LogRecord.c", "ProductionID.c", "power.c", "sh367309.c", "registers.c"):
            require(any(path.replace("\\", "/").endswith("/" + filename)
                        for path in paths), name + " includes " + filename)
        regions = [(int(r.findtext("StartAddress", "0"), 0),
                    int(r.findtext("Size", "0"), 0))
                   for r in target.findall(".//OnChipMemories/*")
                   if r.find("StartAddress") is not None]
        require((0x08004800, 0x17800) in regions,
                name + ": APP range ends at 0x0801C000")
        require("generate_build_id.ps1" in ET.tostring(target, encoding="unicode"),
                name + ": build ID hook")
    header = (SRC / "Flash.h").read_text(encoding="utf-8", errors="replace")
    macros = dict(re.findall(r"^#define\s+(\w+)\s+([^\n]+)", header, re.M))
    def addr(name):
        value = macros[name]
        match = re.search(r"0x[0-9A-Fa-f]+", value)
        return int(match.group(), 16) if match else addr(value.strip())
    pages = [addr("FLASH_ADDR_STORAGE_" + kind + "_SLOT_" + slot)
             for kind in ("CONFIG", "LOG", "SOC", "SN")
             for slot in ("A", "B")]
    require(len(set(pages)) == len(pages), "independent storage pages")
    require(all(0x0801C000 <= v and v + 1024 <= 0x0801F000
                and v % 1024 == 0 for v in pages), "storage page alignment/range")
    require(addr("FLASH_ADDR_APP_START") == 0x08004800, "APP start")
    for filename in ("EEPROM.c", "EEPROM.h", "UpgradeParamPolicy.h", "Heat_Cool.c",
                     "I2C_AFE1.c", "SH367309_Func.c", "SH367309_DataDeal.c",
                     "MosStartup.c", "ShortFunc.c", "rtc_sleep.c", "SleepDeal.c", "LowPowerSleep.c"):
        require(not (SRC / filename).exists(), "removed " + filename)
    for error in errors:
        print("ERROR:", error)
    print("Project check:", len(errors), "error(s)")
    return int(bool(errors))


if __name__ == "__main__":
    raise SystemExit(main())
