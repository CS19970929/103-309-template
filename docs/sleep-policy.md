# C073 低功耗

| 模式 | 进入和退出 |
| --- | --- |
| `BMS_RUN` | 启动和唤醒后执行完整业务。无电流、通信、按键、未收敛满端或待处理故障，持续空闲默认 5 秒进入 RTC。 |
| `BMS_RTC` | 使用 MCU 硬件 STOP 保留 RAM。LSI RTC 每 3 秒唤醒，读 AFE 状态及测量帧，检查充放电、通信和按键。有效活动或采样异常恢复 RUN。 |
| `BMS_STOP` | 可信 AFE UV 持续 180 秒且当前没有充电时进入。允许明确的长故障策略及既有上位机深睡命令进入。通过 PA0 充电或 PA9 开关退出。 |

## RUN 与 RTC

空闲门限由 `PROJECT_CFG_RTC_IDLE_SECONDS` 配置。通信忙或有有效收帧时重置空闲时间。AFE 参数未核对、采样异常或保护待处理时保持 RUN。RTC 巡检使用状态及必要测量，识别通信失败、无效单体/NTC、疑似开线及硬件保护。RTC 无 SOC 积分、端点修正、保护确认或 Flash 保存，退出时一次补记日志间隔。

正常 RTC 保留既有 CTL 电平，暂停 TIM3、ADC 和两路 UART。PA9 下降沿、PA0 上升沿及 PB12 上升沿可退出。RS485 首帧可能不完整，唤醒后由现有上位机重试。完整 RUN 恢复 GPIO、TIM3、串口、ADC 和 AFE 总线。进入 RTC 前撤销旧测量的 MOS 放行资格，恢复后由 RUN 重新采集。

## 产品开关

PA9 短接为低电平。默认按键型在 RUN 按住 3 秒关机。保持型在断开持续 50 ms、无充电激活时关机。关机请求在 MOS 仲裁中禁止两路输出，电源仍使用 RTC 模式，每 10 秒唤醒维护 IWDG，屏蔽 PB12。充电可唤醒。按键型关机后须先松开，再按住 1 秒唤醒，随后松手才可再次关机。保持型短接确认 50 ms 唤醒，充电器移除且开关仍断开时重新执行 50 ms 关机规则。普通空闲 RTC 的按键沿立即恢复 RUN，持续按住可从恢复 TIM3 开始累计 3 秒。

## STOP 与恢复

RUN 首次从有效电压和 AFE UV 状态确认真实过放时归零一次 SOC，并启动 180 秒计时。UV 释放、样本失效或采样调度断开超过 500 ms 时撤销计时，持续的 UV 锁存不会抹去已经补进的充电容量。硬件 UV 动作即时生效。真实通信、测量、温度传感器或核心存储故障另用 300 秒策略。UPGRADE 和待发应答优先。原长期空闲及低压定时寄存器仍可按原范围读写和回显，本版保护性 STOP 使用固定策略。

进入时先关闭 CTL 和许可，核对 AFE CONF 关断，保存 SOC、最近日志及统计，再送 AFE SLEEP。保存限次重试。SOC 保存失败证据保留在 BKP DR4/5。AFE 无法确认安全或接受休眠时停在 RUN 提供诊断。接受 SLEEP 后写入互反的 DR2/3 标记并复位。启动阶段在 APP 启用 IWDG 前关闭 RTC Alarm 并进入 STOP，仅配置 PA0 和 PA9 唤醒。保持低电平的旧按键必须先释放。后续启动从 Flash 恢复 SOC。

## 时钟和验证

默认 HSI 8 MHz，硬件 STOP 返回仍使用 HSI。RTC 在应用启动阶段初始化，休眠后同步 APB1 RTC 寄存器并等待 RTOFF，计数读取使用高低高防回绕。RTC Alarm 清理 ALR、EXTI17 和 NVIC，确认边沿已被 ISR 受理时跳过 WFI，检查与 WFI 间使用 PRIMASK。Alarm 无法设置时回到 RUN。主机验证使用 `tools/test_sleep_policy.py`、`tools/test_board_config.py` 及 `tools/test_uart_protocols.py`。实板需确认 IAP/选项字节的 IWDG 状态、按键和充电唤醒、AFE SLEEP 和 CTL、RTC 功耗及闹钟间隔。 [ST RM0008](https://www.st.com/resource/en/reference_manual/rm0008-stm32f103xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf) · [ES096](https://www.st.com/resource/en/errata_sheet/es096-stm32f101x8b-stm32f102x8b-and-stm32f103x8b-mediumdensity-device-limitations-stmicroelectronics.pdf)
