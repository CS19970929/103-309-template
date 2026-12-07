#include "main.h"
#include "LowPowerSleep.h"

typedef struct SLEEP_RUNTIME_TAG
{
	volatile UINT8 ext_comm;
	UINT8 boot_sleep;
	UINT8 chg_wake;
	UINT8 reserved;
} SLEEP_RUNTIME;

static SLEEP_RUNTIME s_sleep;

static void SleepDeal_MarkBootFromSleepChargerWakeup(void);
static void SleepDeal_WaitStopWakeup(void);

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
	if (SleepDeal_IsChargerWakeupActive())
	{
		SleepDeal_MarkBootFromSleepChargerWakeup();
		return 1;
	}
	if (SleepDeal_IsKeyPressed())
	{
		return 1;
	}

	return 0U;
}

void SleepDeal_Continue(UINT8 sleep_mode)
{
	(void)sleep_mode;
	if (AppUpgrade_IsPending()) return;
	LowPowerSleep_SaveResetState();
    (void)AFE_SetBalance(0U);
	SH367309_DriverMos_Ctrl(GPIO_CHG, 0U);
	SH367309_DriverMos_Ctrl(GPIO_DSG, 0U);
	BootFlag_Write(FLASH_DEEP_SLEEP_VALUE);
	InitAFE1_Sleep(0);
	AFE_Sleep();
	MCU_RESET();
}

static void BootFlag_EnableAccess(void)
{
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
	PWR_BackupAccessCmd(ENABLE);
}

#define SLEEP_BKP_FLAG_REG BKP_DR2
#define SLEEP_BKP_INV_REG BKP_DR3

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

UINT8 SleepDeal_IsBootFromSleepStartup(void)
{
	return s_sleep.boot_sleep;
}

UINT8 SleepDeal_IsBootFromSleepChargerWakeup(void)
{
	if ((s_sleep.chg_wake == 0U) &&
		(BootFlag_Read() == FLASH_SLEEP_CHARGER_WAKE_VALUE))
	{
		s_sleep.chg_wake = 1U;
	}

	return s_sleep.chg_wake;
}

static void SleepDeal_WaitStopWakeup(void)
{
	if (SleepDeal_IsChargerWakeupActive()) {
        SleepDeal_MarkBootFromSleepChargerWakeup();
        return;
    }
    do {
        if (g_irq_t == NO_IRQ) Sys_StopMode();
        if (g_irq_t != NO_IRQ && SleepDeal_IsWakeupValid()) break;
        g_irq_t = NO_IRQ;
    } while (1);
}

void SleepDeal_HandleBootSleepStartup(void)
{
	UINT16 sleep_flag;

	sleep_flag = BootFlag_Read();
	s_sleep.boot_sleep = 0U;
	s_sleep.chg_wake = 0U;
	switch (sleep_flag)
	{
	case FLASH_HICCUP_SLEEP_VALUE:
		break;
	case FLASH_NORMAL_SLEEP_VALUE:
		break;
	case FLASH_DEEP_SLEEP_VALUE:
		s_sleep.boot_sleep = 1U;
		RTC_DisableStopWakeup();
		IOstatus_DeepMode();
        LowPower_ClearWakeupPending();
        g_irq_t = NO_IRQ;
		InitWakeUp_DeepMode();
		// Sys_StandbyMode();		//??????IO???
		SleepDeal_WaitStopWakeup();
        LowPower_DisableWakeupExti();
        RTC_RestoreRunInterrupts();
        BootFlag_Clear();
		break;
	case FLASH_SLEEP_CHARGER_WAKE_VALUE:
		s_sleep.boot_sleep = 1U;
		s_sleep.chg_wake = 1U;
        BootFlag_Clear();
		break;
	case FLASH_SLEEP_RESET_VALUE:
		// ????
		break;
	default:
		BootFlag_Clear();
		break;
	}
}
