# ADC / AFE 数据流设计

文档状态：CURRENT
源码验证：PARTIAL
主要参考源码：`ADC.c`, `ADC.h`, `I2C_AFE1.c`, `I2C_AFE1.h`, `SH367309_Func.c`, `SH367309_DataDeal.c`, `DataDeal.c`, `rtc_sleep_afe_sh367309.c`
最后更新时间：2026-10-31
未确认事项：实板电流精度、均衡需求、AFE 参数写权限、温度探头数量、Type-C 电流计入 SOC 的产品语义。

## 1. ADC 数据流

```text
TIM2_CC2
  -> ADC1 scan
  -> DMA1_Channel1
  -> g_u16ADCVal / g_u16ADCValFilter
  -> App_AnlogCal()
```

当前三路：

| 通道 | GPIO | 用途 |
|---|---|---|
| ADC_Channel_9 | PB1 | MOS/NMOS 温度 |
| ADC_Channel_2 | PA2 | Type-C 输出电流 |
| ADC_Channel_1 | PA1 | VBC/总压分压 |

低功耗前会停止 TIM2/ADC/DMA，唤醒后重新 `InitADC()`。

## 2. AFE 数据流

当前 AFE 是 SH367309，软件 I2C 读写。

```text
Runtime_Boot()
  InitIO()                         // 配置输出前先将 CTLC 锁存为低
  InitE2PROM()
  InitAFE1()                       // I2C、CTLC 关闭、AFE reset/ready/config
  BmsCurrent_BootZeroCalibrate()    // 每次 MCU 启动只执行一次
  ADC / SOC / timer / 系统状态初始化
  MosStartup_ApplyInitialState()    // 写入 D009 原有启动策略后放行 CTLC

App_AFEGet()
  UpdateVoltageFromBqMaximo()
  DataLoad_CellVolt()
  DataLoad_Temperature()
  DataLoad_Current()
  App_SH367309()
  new_todo_logi()
  App_SOC()
```

## 3. 采样、滤波、校准

| 数据 | 当前处理 |
|---|---|
| 电芯电压 | AFE raw -> mV，按串数映射到 `u16VCell[]` |
| 总压 | 单体求和 + ADC VBC 另一路 |
| 温度 | AFE 两路温度 + ADC MOS 温度，ENV2/ENV3 强制 -40 |
| 主回路电流 | 有符号 CADC -> 固定启动零点 -> mA×4 -> 死区 -> 充/放电报告，100 mA/LSB |
| Type-C 电流 | ADC PA2 当前 raw 直接折算电池侧等效电流，保留死区/限幅 |

### 3.1 启动零点校准（2026-10-31）

算法来源：`E:\TODO\103-309-template`，提交 `92cd41726776f7680180fbf9601e19cd3b1cb114` 的 `DataDeal.c`、`DataDeal.h`。迁移启动采样、判定、失败回退和固定零点换算；D009 的 K/B 禁用策略、采样电阻配置及充电/放电/老化策略继续保留。

1. `InitIO()` 配置 CTLC 输出前先锁存低电平；启动校准尚未结束时，`open_ctlc()`、`MosStartup` 和直接 MOS 控制入口均禁止使能 MOS。
2. 校准写入 `MTP_CONF`：`CADCON=1`，`CHGMOS=DSGMOS=PCHMOS=0`，CTLC 保持低。
3. 等待 300 ms 后读取第一份 CADC，再等待 300 ms 后读取第二份。每次读取前后均回读 `MTP_CONF`，确认 CADC 开启且三路 MOS 控制位为 0，同时读取 `BSTATUS3 & 0x07`，确认三路 FET 状态为 0。正常路径共两次 CADC、四次配置及四次状态回读。等待按不超过 100 ms 分片，现有 `__delay_ms()` 内部喂 watchdog。
4. 两份有符号 raw 必须各自满足 `abs(raw) <= 65 counts`，并满足 `abs(raw2 - raw1) <= 15 counts`。成功保存 `zero_raw_x4 = (raw1 + raw2) * 2`，保留平均值的 0.5 count 精度。
5. 运行时以 `raw * 4 - zero_raw_x4` 换算电流；成功校准使用 0 mA 死区。删除原冷/热启动参数和运行期自动学习，稳定的小电流不会继续被学成零点。
6. 任一写入、回读、MOS 状态、幅值或稳定性检查失败，立即结束本次校准，零点取 0，使用 500 mA 死区（严格小于 500 mA 时清零）。失败状态保留，不在运行中重试学习。
7. 校准结束后，在 `Runtime_Boot()` 完成核心初始化时恢复原 D009 策略：检测到 5 V 充电时充电开/放电关；否则老化时双开；普通启动时充电关/放电开。启动配置写入返回成功后才放行 CTLC。此结果是通信写入结果，不代表物理导通验收。

零点及状态仅保存在 RAM，不写 Flash/EEPROM。AFE 通信恢复调用 `InitAFE1()` 时沿用本次零点并恢复原启动策略；RTC STOP 返回不重新校准。进入会导致 MCU 重启的深度休眠后，下次启动重新执行校准。

门限单位是 CADC counts。D009 默认 `CS_Res=2`、`CS_Res_Num=3`，65 counts 约为 908 mA；不得套用参考板采样电阻对应的 mA 数值。换算使用实际 `OtherElement` 电阻/并联数量，单个配置为 0 时回退该项产品默认值，64 位中间运算避免乘法溢出；协议电流仍为 100 mA/LSB。

`BmsCurrent_GetBootZeroStatus()` 与调试快照 `g_dbg.afe.current_zero_state` 的取值：

| 值 | 状态 |
|---|---|
| 0 | `NOT_RUN`，校准尚未结束 |
| 1 | `VALID` |
| 2 | `CONFIG_WRITE_ERROR` |
| 3 | `CONFIG_READBACK_ERROR` |
| 4 | `SAMPLE_READ_ERROR` |
| 5 | `FET_ACTIVE`，也包含 CADC 未开启或 MOS 控制位不符 |
| 6 | `UNSTABLE` |
| 7 | `OUT_OF_RANGE` |

`current_zero_ready` 仅在校准有效时为 1；`BmsCurrent_GetBootZeroRawX4()` 可读取有效零点。失败时 `ready=0` 仍允许正常启动 MOS 策略，不能把它当成永久关断条件。虚拟电流仅在已有 `__VIRTURE_CURRENT__` 编译条件和 `sys_time.isdebugenable==1` 时覆盖报告，不参与启动采样或零点学习。

### 3.2 本次验证边界

- `tools/test_current_zero.py` 提取真实生产函数，用硬件 mock 验证启动顺序、MOS 门控、600 ms 两份采样、半 count 零点、幅值/稳定性边界、各次读取失败、写失败、成功/失败后不重复校准、AFE 重初始化、原三种启动策略及虚拟电流隔离。
- 在 VS Developer shell 执行 `python -B tools/test_current_zero.py --reference-root E:/TODO/103-309-template`：全部通过。有效零点、半 count 零点、失败回退三种状态各遍历 65536 个 CADC 输入，196608 组换算与参考真实函数一致（参考 K=1024、B=0，对应 D009 保留 K/B 禁用）。连续 1000 次主机注入约 699 mA 对应的 CADC 值，报告电流保持，零点不变。
- `tools/run_log_sleep_host_test.py` 回归通过，启动日志请求和统一休眠入口仍保留。
- 使用 ARMCC 5.06 update 7，按当前工程 `STM32F103C8` / `STM32F10X_MD` 配置在用户临时区编译链接。`FD_Release`：0 错误、0 警告，Code/RO/RW/ZI 为 46276/3148/1360/5264 字节（Flash 50784、RAM 6624 字节）；`FD_Debug`：0 错误、3 个 `SystemDebug.c` 枚举类型警告，60608/3260/1392/11072 字节（Flash 65260、RAM 12464 字节）。临时工程禁用全部用户构建命令和 HEX 导出，未生成 BIN，未烧录。
- 以上为源码、host 与编译链接证据。实板仍须验证空载冷启动/休眠重启、充电器及负载接入、CTLC/MCC/三路 Gate 时序、双向小电流、温度漂移、通信失败恢复及实际零点精度；原配置声明的 Flash 容量与 IAP/App/参数区适配须按既有项目边界验收。

## 4. AFE 参数

`PRT_E2ROMParas` 和 `OtherElement` 会转换为 AFE ROM/寄存器字段。参数差异时写入并 reset AFE。

当前注意点：

- `u16Balance_OpenVoltage` 当前没有真正参与计算，源码硬编码 4160。
- AFE MTP/ROM 写入是高风险动作，需要工装权限确认。

## 5. 当前问题

1. 编译启用虚拟电流时，调试开关会覆盖电流报告；精度验收必须关闭该开关并使用独立电流表。
2. 主动均衡入口未确认。
3. 温度 ENV2/ENV3 无效值需要确认。
4. AFE 抽象层尚未形成。

## 6. 后续建议

1. 对当前固定启动零点及真实 CADC 换算路径做硬件验证。
2. 再设计 AFE interface，当前 SH367309 作为第一个实现。
3. 均衡是否落地必须先由用户确认。

## 7. RTC 唤醒后 ADC 直接采样简化（2026-06-04）

文档状态：部分验证

专项文档：`docs/review/adc_rtc_wakeup_simplification_2026-06-04.md`

参考源码：

- `103 + 309/Project/Source/ADC.c`
- `103 + 309/Project/Source/ADC.h`
- `103 + 309/Project/Source/conf/conf.c`
- `103 + 309/Project/Source/Runtime.c`
- `103 + 309/Project/Source/DataDeal.c`
- `103 + 309/Project/Source/SOC.c`

当前源码事实：

- STOP 前 `ADC_StopForLowPower()` 会关闭 TIM2、ADC1 和 DMA1。
- STOP 唤醒恢复中 `InitRunAfterStopWakeup()` 会再次停止 ADC 后调用 `InitADC()`。
- `InitADC()` 会清零 `s_adc.raw[]`、`s_adc.result[]`、`s_adc.vbat` 和 Type-C 电流，并通过 `discard` 丢弃 1 个 10ms tick。
- `ADC_IsReady()` 在 `ADC_StopForLowPower()`/`InitADC()`/`ADC_ResetAnlogCalSchedule()` 后为 0，完成一次 `App_AnlogCal()` 直接计算后置 1。
- VBC 当前由最新 `ADC_VBC` raw 直接换算 ADC mV 和电池侧 mV，不再做 8 点平均和 1/8 IIR。
- MOS 温度当前由最新 `ADC_TEMP_MOS1` raw 查表后直接写入结果，不再做 IIR。
- Type-C 当前由最新 `ADC_CUR_AMP` raw 直接换算 delta_mV/mA，保留 `AD_CurZeroDeadband` 和最大值限幅，不再做 32 点平均。
- `App_AnlogCal()` 当前为 latest-sample 模式，不再按历史 10ms tick 补跑滤波。
- 主业务总压仍由 AFE 单体累加得到，ADC VBC 不应覆盖主总压路径。
- `DataDeal.c` 中 RF_EN 熔断逻辑使用 ADC Vbat 时必须通过 `ADC_IsReady()` 门控；ADC not ready 时只允许 AFE 温度/单体电压等已有效路径参与熔断判断。

验证重点：

1. 冷启动和 RTC STOP 唤醒后，VBC/MOS/Type-C 最终值不再长时间从 0 慢收敛。
2. Type-C 小电流、插拔和断开清零边界需上板确认，避免直接采样噪声影响 SOC 附加放电。
3. AFE 单体累加总压、AFE 电流 sample seq、SOC 主积分和协议字段含义必须保持不变。
