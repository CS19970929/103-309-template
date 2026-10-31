#include "main.h"
#include "FactoryAging.h"
#include "MosStartup.h"

static UINT8 MosStartup_WriteMosState(UINT8 charge_on, UINT8 discharge_on, BitAction mcc_level)
{
	UINT8 result;

	if (BmsCurrent_GetBootZeroStatus() == BOOT_CURRENT_ZERO_NOT_RUN)
	{
		charge_on = 0U;
		discharge_on = 0U;
		mcc_level = Bit_RESET;
		SH367309_Reg_Store.REG_MTP_CONF.bits.PCHMOS = 0U;
		close_ctlc();
	}
	SH367309_Reg_Store.REG_MTP_CONF.bits.CADCON = 1;
	SH367309_Reg_Store.REG_MTP_CONF.bits.CHGMOS = charge_on;
	SH367309_Reg_Store.REG_MTP_CONF.bits.DSGMOS = discharge_on;
	result = MTPWrite(MTP_CONF, 1, &SH367309_Reg_Store.REG_MTP_CONF.all);
	GPIO_WriteBit(GPIO_MCC_C, PIN_MCC_C, mcc_level);
	return result;
}

UINT8 MosStartup_Is5vChargeActive(void)
{
	return (UINT8)(GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN) == Bit_RESET);
}

void MosStartup_OpenChargeCloseDischarge(void)
{
	MosStartup_WriteMosState(1U, 0U, Bit_SET);
}

void MosStartup_OpenDischargeCloseCharge(void)
{
	MosStartup_WriteMosState(0U, 1U, Bit_RESET);
}

void MosStartup_EnterFactoryMode(bool on)
{
	if (MosStartup_Is5vChargeActive() != 0U)
	{
		MosStartup_OpenChargeCloseDischarge();
		return;
	}

	if (on)
	{
		MosStartup_WriteMosState(1U, 1U, Bit_SET);
	}
	else
	{
		MosStartup_OpenDischargeCloseCharge();
	}
}

void MosStartup_ApplyInitialState(void)
{
	UINT8 result;

	if (BmsCurrent_GetBootZeroStatus() == BOOT_CURRENT_ZERO_NOT_RUN)
	{
		close_ctlc();
		return;
	}
	if (MosStartup_Is5vChargeActive() != 0U)
	{
		result = MosStartup_WriteMosState(1U, 0U, Bit_SET);
	}
	else if (FactoryAging_ShouldStartOnBoot() != 0U)
	{
		result = MosStartup_WriteMosState(1U, 1U, Bit_SET);
	}
	else
	{
		result = MosStartup_WriteMosState(0U, 1U, Bit_RESET);
	}
	/* Release CTLC only after the normal D009 MOS request was written. */
	if (result != 0U)
	{
		open_ctlc();
	}
}
