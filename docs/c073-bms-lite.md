# C073 BMS-Lite 重构与验收

本次在 `baobo-c073` 上从 `cb49d094f2cdbceaeae3c0463d954eb403e22632` 开始，复用同一基线的分轮提交并继续完成其余改动。范围是 STM32F103CBT6 + SH367309 主 BMS 应用。编译默认配置为 7 串 LiFePO4、24.5 Ah 和 `CURR_30A`。独立 STM32F103RET6 通信工具和现有上位机源码保持原样。

## 代码和资源变化

| 统计口径 | 重构前 | 重构后 | 减少 |
| --- | ---: | ---: | ---: |
| C073 主工程应用 C/H 物理行 | 12,069 | 10,198 | 1,871（15.5%） |
| C073 主工程应用 `.c` / `.h` | 28 / 33 | 23 / 27 | 5 / 6 |
| `Project/Source` 全部 C/H 物理行 | 13,387 | 11,283 | 2,104（15.7%） |
| `Project/Source` 全部 `.c` / `.h` | 30 / 34 | 24 / 28 | 6 / 6 |

物理行计入注释和空行，范围为 Git 跟踪的 `Project/Source`，排除标准库、CMSIS、测试、独立通信工具和上位机。主工程口径另外排除 `Can_HDX.c/.h` 和基线中未启用编译的 `Heat_Cool.c`。基线仍包含主工程曾引用的 `Heat_Cool.h`。

| ARMCC 5.06u7 目标 | 基线 Flash / RAM | 本次 Flash / RAM | 编译 |
| --- | ---: | ---: | --- |
| 按键型 `FD_Release` | 39,988 / 5,888 B | 34,616 / 5,624 B | 0 错误，0 警告 |
| 按键型 `FD_Debug` | 47,504 / 5,888 B | 41,116 / 5,632 B | 0 错误，0 警告 |
| 保持型 `FD_Release` | — | 34,600 / 5,624 B | 0 错误，0 警告 |
| 保持型 `FD_Debug` | — | 41,088 / 5,632 B | 0 错误，0 警告 |

Flash 为 `Code + RO + RW`，RAM 为 `RW + ZI`。四次无镜像编译都校验了 APP 起址、链接范围和 SRAM 邮箱保留区。

## 从 main 阅读程序

1. `main.c` 调用 `Runtime_Boot`。启动先识别深睡标志及外部唤醒，再初始化 GPIO、RTC 和 CONFIG，恢复日志及统计。CONFIG 建立成功后恢复 SOC 并初始化 AFE/ADC，最后打开定时和串口。CONFIG 无法建立时保持 CTL 关闭，提供诊断、参数修复和升级入口。
2. `Runtime_RunOnce` 在 RUN 刷新 10 ms 事件，处理 MOS NTC 和 `App_AFEGet`。`TIM3` 提供单一时基，每 200 ms 触发一次 AFE 采样。迟到时只读一帧并重新起算，不回放积压的采样及积分。
3. `App_AFEGet` 读取 SH367309 测量及硬件状态，区分 I²C/CRC 错误和测量异常。通信与测量各有三帧故障确认和三帧恢复。有效帧进入电流保护、`Fault_ApplyMosPermits`、`App_SOC`、UV 观察和寿命计数，再处理待应用的 AFE 参数。
4. 主循环随后处理两路 UART、日志和 IAP 请求，调用 `Power_Run` 后喂 IWDG。定时器、串口和唤醒 ISR 更新节拍、搬运字节或记录唤醒事件。AFE 读写和模式切换均由主循环处理。

采样继续支持 5～16 串配置和 `61001` 空位，保留单体有符号转换、电流 K/B、NTC 和断线判断。已启用的软件过流、三级 MOS 过温、硬件电压/过流/短路/温度保护及 SH367309 内部均衡继续有效。正常 CTL 开启及 MOS 许可集中在 `Fault_ApplyMosPermits`。单路软件关断可凭本轮有效反向 1 A 证据临时放行，保留原锁存，公共保护和双路关断优先。AFE 配置先比较 EEPROM，保留工厂 TR，仅写差异，整段校验后复位复验。每轮最多三次，间隔 5 秒，确认断连恢复后可重试。 [采样、保护与 AFE](software-protection-and-adc.md)

## 删除和合并

- 移除多条 200 ms 待执行任务、独立采样年龄和重复的有效性状态。异步 MOS 请求和客户剩余时间用同一个调度时钟，500 ms 后撤销原测量资格。
- 删除 `SleepDeal.c/.h`、`LowPowerSleep.c/.h`、`rtc_sleep.c/.h`、`rtc_sleep_port.c/.h`、`rtc_sleep_afe_port.h` 和 `rtc_sleep_afe_sh367309.c`。功耗策略集中为 `Power.c/.h`，RTC 寄存器、GPIO/外设和 AFE 操作各回到本模块。
- 删除未启用的 `Heat_Cool.c/.h` 和仅转发启动关断的 `MosStartup.c/.h`。清理无实际处理路径的保护报告影子位、AFE 读写包装和废弃 Flash API。`0xC001` 仍返回原 70 字保留数据；其他产品使用的 `Can_HDX` 保留。
- 移除 SOC 低压参考、端点上下文恢复和多套电压计时；移除日志和统计的增量回放、常态 Flash 写入及每事件写入。快照加载只取对应区域最新完整记录。

## SOC、持久化与休眠

SOC 用有符号 mA、0.1 A·s 容量及 mA·ms 余数做 200 ms 积分，正充负放，循环只累计真实放电量。最高有效单体连续两次达到 `u16Soc_V_100`，首帧确认真实充电后建立满端目标，约每秒额外收敛 1 个百分点。充电停止或过充后保留已确认目标。放电时最低有效单体达到 `u16Soc_V_0`，约每 10 秒额外修正 1 个百分点。可信 AFE UV 可直接归零一次。无效样本、普通静置及 RTC 不触发补积分或静置上调。没有可用快照时以 60% 启动。对外 SOC、容量、SOH、循环和写入编码沿用原接口。 [SOC 判断及恢复](soc.md)

CONFIG、SOC、LOG、STATS 分别占用两个 1 KiB 页，A 页起址依次为 `0x0801E000`、`0x0801E800`、`0x0801F000`、`0x0801F800`。格式 `0x5303` 使用固定长度、CRC、序号和最后写入的提交字。擦写回读、换页保留最新有效数据，单域失败隔离。四域按授权初始化不兼容旧数据。提高 `PROJECT_CFG_DEFAULTS_REVISION` 可以一次性更新已初始化设备的编译默认值，保留有效序列号、电池编号、K/B 及波特率。旧格式中没有可用 CONFIG 时使用编译默认身份、校准和波特率。

普通 RUN 和 RTC 只更新或保留 RAM，日志最多保留最近 100 条，寿命计数按故障沿累加。受控 STOP、升级和配置复位前保存需提交的域。显式修改 SOC、容量、循环和配置以及清空日志或统计时分别提交对应数据。提交失败有限重试；突发掉电可丢失最近一次保存后的 SOC、日志及计数。 [快照页、保存时序及错误处理](flash-storage.md)

`BMS_RUN` 在默认空闲 5 秒后进入 `BMS_RTC`，RTC 用 MCU STOP 保留 RAM，约每 3 秒巡检 AFE 和活动，异常回 RUN。产品关机作为独立的双 MOS 禁止条件，仍使用 RTC 模式，屏蔽 PB12，每 10 秒维护 IWDG，保留 PA9 按键/保持型开关和 PA0 充电唤醒。正常业务自动 `BMS_STOP` 由有效 UV 持续 180 秒且没有活动充电触发，证据失效重新计时。保留持续约 300 秒的安全故障策略及显式主机深睡请求。STOP 确认关断、保存必要数据并发送 AFE SLEEP，以备份标志复位并关闭 RTC 闹钟，仅等待 PA0/PA9 唤醒。 [RTC/STOP、GPIO 和开关时序](sleep-policy.md)

## 通信和 IAP 边界

两路 UART/RS485 的 Modbus、`5A A5` 和 `DD` 客户协议继续使用原地址、长度、CRC、字节序、读写权限与单位。序列号 `0xC002`、电池编号 `0xC004/0xFFF3`、日志 `0xC008/0x1007`、客户命令 4/5、配置恢复和 `0x2420/0x2421` 继续使用原接口。AFE 写入应答确认目标已提交，实际 EEPROM 应用仍由 `0x2420` 查询。历史低功耗参数按原地址和范围回显，自动 STOP 使用本次定义的固定策略。 [寄存器、客户命令与收发合同](uart-protocols.md)

IAP 起址 `0x08000000`，APP 向量及起址 `0x08004800`，APP 独占上界 `0x0801C000`，SRAM 邮箱 `0x20004FE0` 起留 32 B。单播 `0xFFFD` 先校验未提交邮箱并按原格式应答，收到该端口 TC 后关闭 MOS，限次保存运行数据，再提交魔数并软件复位。发送超时留在 APP。

历史同名 IAP 源码用 `0x0801F800` 的 Flash 标志，该地址现为 STATS。经校验和反汇编，另一本地候选镜像 `iap 103 新c073 专用 20260805.bin` 与 `IAP_103_Plus.axf` 的 Flash 加载段一致，支持相同 SRAM 邮箱和 `0x08004800` 向量。候选 IAP 自身写入上限为 `0x0801F800`，超长镜像可能触及预留区、CONFIG、SOC 和 LOG。现有 CLI、GUI 和 APP 的合同上限为 `0x0801C000`。实际装板 IAP 版本及擦写边界为发布前待确认项。 [候选证据和升级合同](configuration-and-upgrade.md)

## 软件验证

| 回归入口 | 已验证 |
| --- | --- |
| `test_storage.py` | 空白与不兼容页、CRC、CONFIG 恢复、单域隔离、72 个 CONFIG 写入断点、其他域的写入/换页中断、100 条日志、寿命统计、IAP/配置复位保存顺序 |
| `run_soc_host_c_test.py`、`run_current_calibration_host_c_test.py` | 25 组 SOC 和 200,000 周期积分对照、正负方向及两个端点、坏帧、真 UV、手动配置、快照、300 ms 零点样本及 K/B |
| `test_afe_cell_voltage.py`、`test_afe_fault_classification.py`、`test_protection_refactor.py` | 5～16 串映射、无效单体、开线/PF、AFE 未供电及部分写入、三帧恢复、524,288 项 MOS 仲裁组合、温度及过流保护和恢复 |
| `test_sleep_policy.py`、`test_board_config.py` | 两种开关、22 个板级引脚、RTC 闹钟同步、RS485/PA9 并发边沿、IWDG 调用、UV 180 秒和独立故障 300 秒、外部唤醒及 tick 回绕 |
| `test_uart_protocols.py` | 双端口、三种波特率、六个客户命令、寄存器读写与权限、错误帧、同端口 TC、升级和唤醒 |
| `test_flash_app_bounds.py`、`test_bms_dev_workflow.py`、`project_check.py --quiet` | APP 地址和文件长度检查、工作流回归、工程一致性，零错误及零警告 |

另用相同测量和配置夹具，对比 `cb49d09` 与本次 `Sci_Upper` 实现的 1,048,576 组 Modbus 读请求及异常应答（65,536 地址乘 16 个数量），6,442,164 字节完全一致，SHA-256 为 `3c53eafd500be56a3035743fc0d3b0e34e5c16fb2ba7503407be869771a1a959`。动态测量、SOC、计数和休眠时机按本次策略变化。

## 实板待验证

- 在限流实板验证 AFE 电源异步上电、EEPROM 部分写与恢复、真实开线及 NTC、均衡、过充/过放动作和恢复、低电流和反向电流下的实际 MOS 导通及 CTL 电平。
- 验证实际 Flash 掉电、跨页、默认修订执行一次和同格式 APP 升级后的四域数据。核对真实充放电电流、SOC 0%/100%、停止充电后收敛及真实 UV 归零。
- 测量 RUN、周期 RTC、关机及深睡的电流和实际 RTC 周期。验证 PA9 两种开关、充电、RS485 首帧重试、STOP 回睡、watchdog/选项字节、长时间运行及唤醒后外设恢复。
- 确认量产装板 IAP 版本，接原上位机完成 APP→IAP→APP，并现场记录擦页地址，确认 Boot、保留区及四个存储域完整。候选 Boot 的范围差异解决前，量产升级验收保持开放。

需保留的复杂逻辑包括 AFE 校验和有限重试、实际 CADC 零点等待、MOS 单路反向放行、Flash A/B 选页及提交校验、UART TC 复位门槛，以及 STM32 RTC/EXTI/WFI 时序。它们分别约束无效读数、控制失效、掉电或错过唤醒时的行为。 [STM32 RM0008](https://www.st.com/resource/en/reference_manual/rm0008-stm32f103xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf) · [STM32 ES096](https://www.st.com/resource/en/errata_sheet/es096-stm32f101x8b-stm32f102x8b-and-stm32f103x8b-mediumdensity-device-limitations-stmicroelectronics.pdf) · [中颖 SH367309](https://www.sinowealth.com/detaile?pro_id=206)

## 分轮提交

| 轮次 | 本地提交 |
| --- | --- |
| 基线 | `bae14b2` 记录 C073 第一阶段重构基线 |
| 采样及保护输入 | `cbdabbb` 收敛 AFE 周期采样和保护输入 |
| AFE 配置 | `efdbc7f` 精简 SH367309 配置核对与恢复 |
| Flash 和保存策略 | `670f537` 配置双页快照，`de70e3b` SOC 快照，`f158045` RAM 日志和统计，`6f2bf32` 保存时机，`d0da355` 删除冗余接口，`3c24f07` 统计按需保存及默认修订号 |
| SOC | `99c18ce` 简化 SOC 积分、端点及持久快照 |
| 三模式及清理 | `192db88` 合并运行、周期巡检与保护深睡模式，`4662e0b` 统一 CTL 恢复并清理未使用的应用分支 |
| 升级 | `a703013` 在本端口应答和数据保存后提交 IAP 邮箱 |
| 最终审查 | 本报告所在提交。修订 SOC 满端、采样确认、UV 续计时和 RTC GPIO 保留配置 |

完整提交列表可用 `git log --reverse --format="%h %s" cb49d09..HEAD`。提交均留在本地 `baobo-c073`。本次没有生成固件 BIN/HEX，没有连接实板或执行烧录，也没有 push。
