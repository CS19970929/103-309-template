# C073 第一阶段重构

## 基线

`refactor/baobo-c073-simplify` 从 `baobo-c073@cb49d09` 建立。本轮覆盖主 BMS，基线和后续编译均使用 ARMCC 5.06u7 和主工程的 `FD_Release`、`FD_Debug`。

| 范围 | C/H 文件 | 物理行 | 函数定义 |
|---|---:|---:|---:|
| AFE 采样及配置文件 | 9 | 3,145 | 82 |
| `Flash.c` / `Flash.h` | 2 | 1,011 | 63 |
| 日志及统计实现 | 2 个独立文件，另含 `Flash.c` 中对应段 | 632 | 32 |
| 主工程 `Source` 下所有 C/H | 64 | 13,387 | 475 |

AFE 统计含 `DataDeal`、`I2C_AFE1`、`SH367309_DataDeal`、`SH367309_Func` 的 C/H，加 `rtc_sleep_afe_sh367309.c`。日志及统计统计含 `LogRecord` 的 C/H 及从日志格式定义至 `StorageFlash_SaveParameters` 之前的实现段。按源码定义统计函数，包含未链接或条件编译的定义。`Flash.c` 单文件为 931 行。

| Keil 目标 | Flash `Code + RO + RW` | RAM `RW + ZI` | 编译 |
|---|---:|---:|---|
| `FD_Release` | 39,988 B | 5,888 B | 0 错误 / 0 警告 |
| `FD_Debug` | 47,504 B | 5,888 B | 0 错误 / 0 警告 |

## 基线调用关系

- `TIM3` 每 10 ms 累计节拍，每 200 ms 可向队列追加一项，最多挂起五项。`Runtime_RunOnce` 调用 `App_AFEGet` 逐项消费。采样状态用 15 个标量字段，包括通信和采样各自的失败、恢复、锁存和计时，以及采样有效期、积压过滤和配置重试。`Fault` 另外保存电流有效位和时间戳，定时器保存 200 ms 分频和挂起数。
- RUN 先读取 `TEMP1` 至 `CADC`，再读硬件状态。在 I2C CRC 成功后才发布数据。采样失败类型、三次通信或采样确认、五分钟故障深睡、PF 和 MOS 写回校验分别有明确用途。RTC 唤醒另读 AFE 状态和采样。SOC 的 200 ms 安时积分及端点确认、软件过流 30 s 恢复、反向 MOS 1 A 门限各有自己的业务条件。
- `StorageFlash_InitParameters` 选 CONFIG A/B 并应用参数。配置写入和批量复位走 `Sci_Upper`，AFE 参数先保存目标再实际烧写。CONFIG 和 SOC 有格式与参数语义校验。日志和统计各用检查点与增量回放，统计同时保存故障位图以防重启后重复加计数。
- `App_LogRecord` 按秒收集故障边沿，当前基线每事件写 Flash。`SleepDeal`、`LowPowerSleep` 和 `App_FlashUpdate` 负责 STOP、深睡和 IAP 前的保存。客户命令 `4`/`5` 读取/清零统计，Modbus `0xC008` / `0x1007` 读取/清空日志。

## 硬件依据

- `STM32F103CBT6` 的 128 KiB Flash、20 KiB SRAM 和 Flash 擦写粒度以 ST 资料为准。`ES096` 适用中容量器件。 [DS5319](https://www.st.com/resource/en/datasheet/stm32f103cb.pdf) · [PM0075](https://www.st.com/resource/en/programming_manual/pm0075-stm32f10xxx-flash-memory-programming-stmicroelectronics.pdf) · [ES096](https://www.st.com/resource/en/errata_sheet/es096-stm32f101x8b-stm32f102x8b-and-stm32f103x8b-mediumdensity-device-limitations-stmicroelectronics.pdf)
- `SH367309` 的 `CADC` 为 4 Hz。开机零点校准分隔读取的等待属于硬件采样要求。RUN 使用产品规定的 200 ms 节拍。 [中颖 SH367309](https://www.sinowealth.com/detaile?pro_id=206)
