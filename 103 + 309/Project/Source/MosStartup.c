#include "main.h"
#include "MosStartup.h"

static void MosStartup_WriteMosState(UINT8 charge_on, UINT8 discharge_on, BitAction mcc_level)
{
    (void)mcc_level;
    (void)SH367309_SetMosState(charge_on, discharge_on);
}

UINT8 IsChargeActive(void)
{
	return (UINT8)(GPIO_ReadInputDataBit(GPIO_CHG_IN, PIN_CHG_IN) == Bit_SET);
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
	MosStartup_WriteMosState(1U, 1U, Bit_SET);
}

void MosStartup_ApplyInitialState(void)
{
	MosStartup_EnterFactoryMode(true);
}

void Mos_OpenAll(void)
{
	MosStartup_WriteMosState(1U, 1U, Bit_RESET);
}
