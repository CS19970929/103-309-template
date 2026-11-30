#include "main.h"
#include "LowPowerSleep.h"

typedef struct SLEEP_RUNTIME_TAG
{
	volatile UINT8 ext_comm;
	UINT8 chg_wake;
	UINT8 key_state;
	UINT32 key_press_tick;
	UINT8 undervoltage_handled;
	UINT8 uv_soc_calibrated; /* Once per continuous UV event; charging must not re-zero. */
	UINT8 normal_idle_tracking;
	UINT32 normal_idle_since;
} SLEEP_RUNTIME;

static SLEEP_RUNTIME s_sleep;

enum { KEY_READY, KEY_TIMING, KEY_WAIT_RELEASE };
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
#define KEY_SLEEP_TICKS 5U
#define KEY_WAKE_STEPS 5U
#else
#define KEY_SLEEP_TICKS 300U
#define KEY_WAKE_STEPS 100U
#endif

static void SleepDeal_MarkBootFromSleepChargerWakeup(void);
static void SleepDeal_WaitStopWakeup(void);
static void SleepDeal_RecordSocSaveResult(UINT8 saved);

static UINT8 SleepDeal_IsChargerWakeupActive(void)
{
	return (UINT8)(GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN) == Bit_SET);
}

static UINT8 SleepDeal_IsKeyPressed(void)
{
	return (UINT8)(MCUI_ENI_DI1 == 0);
}

UINT8 SleepDeal_IsWakeupValid(void)
{
	UINT8 held;
	if (SleepDeal_IsChargerWakeupActive())
	{
		SleepDeal_MarkBootFromSleepChargerWakeup();
		SleepDeal_ResetKeyState(0U);
		return 1;
	}
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_PUSHBUTTON
	/* HICCUP accepts a pressed-switch IRQ without a hold check. Neither
	 * releasing after the sleep hold nor an old low level on RTC wakes RUN. */
	if (g_stLowPowerRtcStatus.mode==HICCUP_MODE)
		return (UINT8)(g_irq_t==soc_key && SleepDeal_IsKeyPressed());
#endif
	if (!SleepDeal_IsKeyPressed()) { s_sleep.key_state=KEY_READY; return 0U; }
	if (s_sleep.key_state==KEY_WAIT_RELEASE) return 0U;
	/* TIM3 is stopped here. Use bounded input qualification after the STOP
	 * clock restore, while ADC and normal business remain paused. */
	for (held=0U; held<KEY_WAKE_STEPS; ++held) {
		__delay_ms(10U);
		Feed_IWatchDog;
		if (SleepDeal_IsChargerWakeupActive()) {
			SleepDeal_MarkBootFromSleepChargerWakeup();
			SleepDeal_ResetKeyState(0U);
			return 1U;
		}
		if (!SleepDeal_IsKeyPressed()) { s_sleep.key_state=KEY_READY; return 0U; }
	}
	s_sleep.key_state=KEY_WAIT_RELEASE;
	return 1U;
}

void SleepDeal_ResetKeyState(UINT8 hiccup_key_wake)
{
	s_sleep.key_state=SleepDeal_IsKeyPressed() ? KEY_WAIT_RELEASE : KEY_READY;
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_PUSHBUTTON
	if (hiccup_key_wake && s_sleep.key_state==KEY_WAIT_RELEASE) {
		/* Start only after RUN restores its timer; InitTimer resets the tick. */
		s_sleep.key_press_tick=SysTime_Get10msTickCount();
		s_sleep.key_state=KEY_TIMING;
	}
#else
	(void)hiccup_key_wake;
#endif
}

UINT8 SleepDeal_TakeKeySleepRequest(void)
{
	UINT32 now=SysTime_Get10msTickCount();
#if PROJECT_CFG_SWITCH_MODE == PROJECT_SWITCH_MAINTAINED
	/* Charger wake is still allowed with an open switch. Re-arm the open
	 * request while charging, so unplugging returns to NORMAL after debounce. */
	if (SleepDeal_IsKeyPressed() || SleepDeal_IsChargerWakeupActive()) {
		s_sleep.key_state=KEY_READY;
		s_sleep.normal_idle_tracking=0U;
		return 0U;
	}
#else
	if (!SleepDeal_IsKeyPressed()) { s_sleep.key_state=KEY_READY; return 0U; }
#endif
	s_sleep.normal_idle_tracking=0U;
	if (s_sleep.key_state==KEY_WAIT_RELEASE) return 0U;
	if (s_sleep.key_state==KEY_READY) {
		s_sleep.key_press_tick=now;
		s_sleep.key_state=KEY_TIMING;
		return 0U;
	}
	if ((UINT32)(now-s_sleep.key_press_tick)<KEY_SLEEP_TICKS) return 0U;
	s_sleep.key_state=KEY_WAIT_RELEASE;
	return 1U;
}

void SleepDeal_Continue(UINT8 sleep_mode)
{
	UINT16 boot_flag = s_sleep.undervoltage_handled ? FLASH_UNDERVOLTAGE_SLEEP_VALUE : FLASH_DEEP_SLEEP_VALUE;

    close_ctlc();
	SleepDeal_RecordSocSaveResult(LowPowerSleep_SaveResetState());
	InitAFE1_Sleep(0);
	if (!AFE_Sleep()) {
		close_ctlc();
		SystemError_SetActive(ERROR_AFE1, 1U);
		SystemRuntime_PausePersistentFailureTimers();
		g_stLowPowerRtcStatus.idle=0U;
		g_stLowPowerRtcStatus.force=0U;
		g_stLowPowerRtcStatus.vlow=0U;
		LowPower_Request(NO_SLEEP);
		return;
	}
	BootFlag_Write(boot_flag);
	LogRecord_RequestSleep();
	MCU_RESET();
}

void SleepDeal_UpdateOverdischarge(UINT8 active, UINT8 voltage_fresh)
{
    /* Hardware UV protection always wins. Do not make a permanent SOC
     * zero decision from a cached, signed-invalid or PF-frozen ADC frame. */
    if (!active) {
        s_sleep.undervoltage_handled = 0U;
        s_sleep.uv_soc_calibrated = 0U;
        return;
    }
    if (!s_sleep.uv_soc_calibrated && voltage_fresh &&
        AFE_ParametersApplied() &&
        !SH367309_Reg_Store.REG_BSTATUS1.bits.PF &&
        SOC_CellVoltagesValid() &&
        g_stCellInfoReport.u16VCellMin <=
            (UINT32)AFE_Parameters_RS485_Struction.u16VcellUvp.curValue + 20U) {
        SOC_NotifyOverdischarge();
        s_sleep.uv_soc_calibrated = 1U;
        if (s_sleep.undervoltage_handled) (void)SOC_SaveSnapshot();
    }
    /* A later valid sample may correct an initially untrusted UV once.
     * A continuing hardware UV must not repeatedly erase new charge. */
    if (s_sleep.undervoltage_handled) return;
    s_sleep.undervoltage_handled=1U;
    LowPower_Request(DEEP_MODE);
}

UINT8 SleepDeal_NormalIdleExpired(UINT8 activity)
{
	UINT32 now;
	if (activity || OtherElement.u16Sleep_TimeNormal==0U) {
		s_sleep.normal_idle_tracking=0U;
		return 0U;
	}
	/* RTC continues through STOP. The 10 ms RUN tick is restarted on wake and
	 * cannot measure a multi-day idle interval. TimeNormal remains minutes. */
	now=RTC_GetCounter();
	if (!s_sleep.normal_idle_tracking) {
		s_sleep.normal_idle_since=now;
		s_sleep.normal_idle_tracking=1U;
		return 0U;
	}
	/* Backward RTC correction is not a multi-day idle interval. */
	if ((INT32)(now-s_sleep.normal_idle_since)<0) {
		s_sleep.normal_idle_since=now;
		return 0U;
	}
	if ((UINT32)(now-s_sleep.normal_idle_since)<(UINT32)OtherElement.u16Sleep_TimeNormal*60U)
		return 0U;
	s_sleep.normal_idle_tracking=0U;
	return 1U;
}

static void BootFlag_EnableAccess(void)
{
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
	PWR_BackupAccessCmd(ENABLE);
}

#define SLEEP_BKP_FLAG_REG BKP_DR2
#define SLEEP_BKP_INV_REG BKP_DR3
/* DR1 is RTC; DR2/3 hold the sleep reason. DR4/5 survive software reset. */
#define SOC_SAVE_BKP_FLAG_REG BKP_DR4
#define SOC_SAVE_BKP_INV_REG BKP_DR5
#define SOC_SAVE_FAILED_VALUE ((UINT16)0x5346U)

static void SleepDeal_RecordSocSaveResult(UINT8 saved)
{
    UINT16 value=saved ? 0U : SOC_SAVE_FAILED_VALUE;
    BootFlag_EnableAccess();
    BKP_WriteBackupRegister(SOC_SAVE_BKP_FLAG_REG,value);
    BKP_WriteBackupRegister(SOC_SAVE_BKP_INV_REG,(UINT16)(~value));
}

static void SleepDeal_RestoreSocSaveFailure(void)
{
    BootFlag_EnableAccess();
    if (BKP_ReadBackupRegister(SOC_SAVE_BKP_FLAG_REG)==SOC_SAVE_FAILED_VALUE &&
        BKP_ReadBackupRegister(SOC_SAVE_BKP_INV_REG)==(UINT16)(~SOC_SAVE_FAILED_VALUE))
        StorageFlash_ReportSocFailure();
}

void BootFlag_Write(UINT16 flag)
{
	BootFlag_EnableAccess();
	BKP_WriteBackupRegister(SLEEP_BKP_FLAG_REG, flag);
	BKP_WriteBackupRegister(SLEEP_BKP_INV_REG, (UINT16)(~flag));
}

static void SleepDeal_MarkBootFromSleepChargerWakeup(void)
{
	s_sleep.chg_wake = 1U;
	BootFlag_Write(FLASH_SLEEP_CHARGER_WAKE_VALUE);
}

void SleepDeal_RecordExternalComm(void)
{
	s_sleep.ext_comm++;
	/* Reset directly: 256 valid frames between policy polls must not hide
	 * activity when the existing small communication counter wraps. */
	s_sleep.normal_idle_tracking=0U;
}

UINT8 SleepDeal_GetExternalCommCounter(void)
{
	return s_sleep.ext_comm;
}

UINT16 BootFlag_Read(void)
{
	UINT16 flag;
	UINT16 inverse_flag;

	BootFlag_EnableAccess();
	flag = BKP_ReadBackupRegister(SLEEP_BKP_FLAG_REG);
	inverse_flag = BKP_ReadBackupRegister(SLEEP_BKP_INV_REG);
	if ((UINT16)(flag ^ inverse_flag) != 0xFFFF)
	{
		return BOOT_FLAG_RESET_VALUE;
	}

	switch (flag)
	{
	case FLASH_HICCUP_SLEEP_VALUE:
	case FLASH_NORMAL_SLEEP_VALUE:
	case FLASH_DEEP_SLEEP_VALUE:
	case FLASH_UNDERVOLTAGE_SLEEP_VALUE:
	case FLASH_SLEEP_CHARGER_WAKE_VALUE:
	case FLASH_SLEEP_RESET_VALUE:
		return flag;
	default:
		return BOOT_FLAG_RESET_VALUE;
	}
}

void BootFlag_Clear(void)
{
	BootFlag_Write(BOOT_FLAG_RESET_VALUE);
}



static void SleepDeal_WaitStopWakeup(void)
{
	do
	{
		Feed_IWatchDog;
		Sys_StopMode();
		Feed_IWatchDog;
	} while (!SleepDeal_IsWakeupValid());
}

void SleepDeal_HandleBootSleepStartup(void)
{
	UINT16 sleep_flag;

	SleepDeal_RestoreSocSaveFailure();
	sleep_flag = BootFlag_Read();
	s_sleep.chg_wake = 0U;
	s_sleep.undervoltage_handled=(UINT8)(sleep_flag==FLASH_UNDERVOLTAGE_SLEEP_VALUE);
	s_sleep.uv_soc_calibrated=0U; /* Requalify using a fresh cell frame after boot. */
	switch (sleep_flag)
	{
	case FLASH_HICCUP_SLEEP_VALUE:
		break;
	case FLASH_NORMAL_SLEEP_VALUE:
		break;
	case FLASH_DEEP_SLEEP_VALUE:
	case FLASH_UNDERVOLTAGE_SLEEP_VALUE:
		IOstatus_DeepMode();
		LowPower_ClearWakeupPending();
		InitWakeUp_DeepMode();
		SleepDeal_ResetKeyState(0U);
		// Sys_StandbyMode();		//??????IO???
		SleepDeal_WaitStopWakeup();
		/* Keep the sleep reason across any reset while still waiting. */
		if (!s_sleep.chg_wake) BootFlag_Clear();
		break;
	case FLASH_SLEEP_CHARGER_WAKE_VALUE:
		s_sleep.chg_wake = 1U;
		break;
	case FLASH_SLEEP_RESET_VALUE:
		// ????
		break;
	default:
		BootFlag_Clear();
		break;
	}
}
