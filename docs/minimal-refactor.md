# C073 极简模板开发说明

本分支直接从旧模板重构，不支持旧 Flash 记录迁移。SOC 核心参考 telink-new-sdk-b85 refactor/d008-bms-minimal 的 9a84a39a；平台适配在 SOC.c，算法在 SocEnhance.c。正常电流固定 200 ms 积分，端点修正和显示追赶与 D008 一致，保护确认欠压可信时直接清零。低压保护和休眠不受 SOC 电压可信判断限制。

- `python tools/project_check.py`：工程文件与 APP/Flash 分区基本静态检查。
- `python tools/run_soc_host_c_test.py`：编译实际 SOC 核心，运行积分、端点、异常、快照及循环/SOH 测试；依赖 GCC 或 Clang。
- `powershell -ExecutionPolicy Bypass -File .\tools\bms_dev_workflow.ps1 -Mode quick`：静态检查、SOC C 测试和电流校准测试。
- `-Mode build -Target FD_Release` / `FD_Debug`：需安装 Keil ARMCC5。
- 旧 Python SOC 镜像、骑行模拟、可视化 trace 已退役，不应作为当前固件的验证结果。线上监控工具保留。

Flash 需要实物确认至少 128 KB、1 KB 擦除页；当前 Keil Device 名称不等同实际硬件。BMS IAP 的实际 Bootloader 不在本仓库，本次仅修改 APP 请求路径，通信工具自身固件不变。需要实板验证充放电、硬件保护、RTC/深睡、Flash 掉电、IAP 和原上位机；不能以主机测试替代实板验证。
