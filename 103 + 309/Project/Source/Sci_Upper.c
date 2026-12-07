#include "main.h"
#include "registers.h"

static struct RS485MSG g_stCurrentMsgPtr_SCI1;
static UINT16 gu16_CommuErrCnt_SCI1 = 0; // SCI通信异常计数
static UINT8 gu8_TxEnable_SCI1 = 0;
static UINT8 gu8_TxFinishFlag_SCI1 = 0;

#ifdef _COMMOM_UPPER_SCI2
static struct RS485MSG g_stCurrentMsgPtr_SCI2;
static UINT16 gu16_CommuErrCnt_SCI2 = 0; // SCI通信异常计数
static UINT8 gu8_TxEnable_SCI2 = 0;
static UINT8 gu8_TxFinishFlag_SCI2 = 0;
#endif

#ifdef _COMMOM_UPPER_SCI3
static struct RS485MSG g_stCurrentMsgPtr_SCI3;
static UINT16 gu16_CommuErrCnt_SCI3 = 0; // SCI通信异常计数
static UINT8 gu8_TxEnable_SCI3 = 0;
static UINT8 gu8_TxFinishFlag_SCI3 = 0;
#endif

#define SCI_USART_ERROR_FLAGS ((UINT16)(USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE))

typedef UINT8 (*SCI_PROTOCOL_RX_FEED_FN)(void *pvProtocolCtx, UINT8 u8Data);
typedef void (*SCI_PROTOCOL_PROCESS_FN)(void *pvProtocolCtx);
typedef UINT8 *(*SCI_PROTOCOL_TX_BUFFER_FN)(void *pvProtocolCtx);
typedef UINT16 (*SCI_PROTOCOL_TX_LENGTH_FN)(void *pvProtocolCtx);
typedef UINT8 (*SCI_PROTOCOL_IS_BUSY_FN)(void *pvProtocolCtx);
typedef void (*SCI_PROTOCOL_RESET_FN)(void *pvProtocolCtx);
typedef void (*SCI_PROTOCOL_RX_IDLE_FN)(void *pvProtocolCtx);
typedef void (*SCI_PROTOCOL_TX_COMPLETE_FN)(void *pvProtocolCtx);

struct SCI_PROTOCOL_OPS
{
	SCI_PROTOCOL_RESET_FN pfReset;
	SCI_PROTOCOL_RX_FEED_FN pfRxFeed;
	SCI_PROTOCOL_PROCESS_FN pfProcessFrame;
	SCI_PROTOCOL_TX_BUFFER_FN pfGetTxBuffer;
	SCI_PROTOCOL_TX_LENGTH_FN pfGetTxLength;
	SCI_PROTOCOL_IS_BUSY_FN pfIsBusy;
	SCI_PROTOCOL_RX_IDLE_FN pfOnRxIdle;
	SCI_PROTOCOL_TX_COMPLETE_FN pfOnTxComplete;
};

struct SCI_PORT_RUNTIME
{
	USART_TypeDef *pstUsart;
	void *pvProtocolCtx;
	const struct SCI_PROTOCOL_OPS *pstProtocolOps;
	volatile UINT16 *pu16ErrorCounter;
	volatile UINT8 *pu8TxEnableFlag;
	volatile UINT8 *pu8TxFinishFlag;
	UINT8 * volatile pu8TxBuffer;
	volatile UINT16 u16TxIndex;
	volatile UINT16 u16TxLength;
	volatile UINT8 u8FramePending;
};

static void Sci_ModbusResetMessage(struct RS485MSG *s);
static UINT8 Sci_ModbusProtocolFeed(void *pvProtocolCtx, UINT8 u8Data);
static void Sci_ModbusProcessFrame(void *pvProtocolCtx);
static UINT8 *Sci_ModbusGetTxBuffer(void *pvProtocolCtx);
static UINT16 Sci_ModbusGetTxLength(void *pvProtocolCtx);
static UINT8 Sci_ModbusIsBusy(void *pvProtocolCtx);
static void Sci_ModbusResetProtocol(void *pvProtocolCtx);
static void Sci_ModbusOnRxIdle(void *pvProtocolCtx);
static void Sci_ModbusOnTxComplete(void *pvProtocolCtx);

static void Sci_PortArmReceiver(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortAbortTransfer(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortStartTx(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortFinishTx(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortHandleError(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortIRQHandler(struct SCI_PORT_RUNTIME *pstPort);
static void Sci_PortService(struct SCI_PORT_RUNTIME *pstPort);
static UINT8 Sci_PortIsBusy(const struct SCI_PORT_RUNTIME *pstPort);
static void Sci_InitCommonPort(struct SCI_PORT_RUNTIME *pstPort,
							   IRQn_Type eIrqChannel,
							   UINT8 u8UseApb2Bus,
							   UINT32 u32UsartClock,
							   GPIO_TypeDef *pstTxGpio,
							   UINT16 u16TxPin,
							   GPIO_TypeDef *pstRxGpio,
							   UINT16 u16RxPin,
							   UINT32 u32RemapConfig);

static const struct SCI_PROTOCOL_OPS g_stSciModbusProtocolOps = {
	Sci_ModbusResetProtocol,
	Sci_ModbusProtocolFeed,
	Sci_ModbusProcessFrame,
	Sci_ModbusGetTxBuffer,
	Sci_ModbusGetTxLength,
	Sci_ModbusIsBusy,
	Sci_ModbusOnRxIdle,
	Sci_ModbusOnTxComplete};

static struct SCI_PORT_RUNTIME g_stSciPort1 = {
	USART1,
	&g_stCurrentMsgPtr_SCI1,
	&g_stSciModbusProtocolOps,
	&gu16_CommuErrCnt_SCI1,
	&gu8_TxEnable_SCI1,
	&gu8_TxFinishFlag_SCI1,
	0,
	0,
	0,
	0};

#ifdef _COMMOM_UPPER_SCI2
static struct SCI_PORT_RUNTIME g_stSciPort2 = {
	USART2,
	&g_stCurrentMsgPtr_SCI2,
	&g_stSciModbusProtocolOps,
	&gu16_CommuErrCnt_SCI2,
	&gu8_TxEnable_SCI2,
	&gu8_TxFinishFlag_SCI2,
	0,
	0,
	0,
	0};
#endif

#ifdef _COMMOM_UPPER_SCI3
static struct SCI_PORT_RUNTIME g_stSciPort3 = {
	USART3,
	&g_stCurrentMsgPtr_SCI3,
	&g_stSciModbusProtocolOps,
	&gu16_CommuErrCnt_SCI3,
	&gu8_TxEnable_SCI3,
	&gu8_TxFinishFlag_SCI3,
	0,
	0,
	0,
	0};

#endif


static void Sci_DataInit(struct RS485MSG *s)
{
	UINT16 i;

	s->ptr_no = 0;
	s->csr = RS485_STA_IDLE;
	s->enRs485CmdType = RS485_CMD_READ_REGS;
	for (i = 0; i < RS485_MAX_BUFFER_SIZE; i++)
	{
		s->u16Buffer[i] = 0;
	}
}

static void CRC_verify(struct RS485MSG *s)
{
	UINT16 u16SciVerify;
	UINT16 t_u16FrameLenth;

	t_u16FrameLenth = s->ptr_no - 2;
	u16SciVerify = s->u16Buffer[t_u16FrameLenth] + (s->u16Buffer[t_u16FrameLenth + 1] << 8);
	if (u16SciVerify == Sci_CRC16RTU((UINT8 *)s->u16Buffer, t_u16FrameLenth))
	{
		s->AckType = RS485_ACK_POS;
	}
	else
	{
		s->u16RdRegByteNum = 0;
		s->AckType = RS485_ACK_NEG;
		s->ErrorType = RS485_ERROR_CRC_ERROR;
	}
}

static void Sci_ModbusResetMessage(struct RS485MSG *s)
{
	s->ptr_no = 0;
	s->csr = RS485_STA_IDLE;
	s->u16RdRegStartAddr = 0;
	s->u16RdRegStartAddrActure = 0;
	s->u16RdRegByteNum = 0;
	s->AckLenth = 0;
	s->AckType = RS485_ACK_POS;
	s->ErrorType = RS485_ERROR_NULL;
	s->enRs485CmdType = RS485_CMD_READ_REGS;
	s->u16Buffer[0] = 0;
	s->u16Buffer[1] = 0;
	s->u16Buffer[2] = 0;
	s->u16Buffer[3] = 0;
}

static void Sci_ModbusResetProtocol(void *pvProtocolCtx)
{
	Sci_ModbusResetMessage((struct RS485MSG *)pvProtocolCtx);
}

static UINT8 Sci_ModbusProtocolFeed(void *pvProtocolCtx, UINT8 u8Data)
{
	struct RS485MSG *s = (struct RS485MSG *)pvProtocolCtx;
	UINT16 u16FrameEndIndex;

	if (s->ptr_no >= RS485_MAX_BUFFER_SIZE)
	{
		Sci_ModbusResetMessage(s);
	}

	s->u16Buffer[s->ptr_no] = u8Data;

	if (s->ptr_no == 0)
	{
		if ((u8Data != RS485_SLAVE_ADDR) && (u8Data != RS485_BROADCAST_ADDR))
		{
			Sci_ModbusResetMessage(s);
			return 0;
		}
	}
	else if (s->ptr_no == 1)
	{
		switch (u8Data)
		{
		case RS485_CMD_READ_REGS:
			s->enRs485CmdType = RS485_CMD_READ_REGS;
			break;
		case RS485_CMD_WRITE_REG:
			s->enRs485CmdType = RS485_CMD_WRITE_REG;
			break;
		case RS485_CMD_WRITE_REGS:
			s->enRs485CmdType = RS485_CMD_WRITE_REGS;
			break;
		default:
			Sci_ModbusResetMessage(s);
			return 0;
		}
	}
	else
	{
		switch (s->enRs485CmdType)
		{
		case RS485_CMD_READ_REGS:
		case RS485_CMD_WRITE_REG:
			if (s->ptr_no == 7)
			{
				s->csr = RS485_STA_RX_COMPLETE;
				s->ptr_no++;
				return 1;
			}
			break;
		case RS485_CMD_WRITE_REGS:
			if (s->ptr_no == 6)
			{
				u16FrameEndIndex = (UINT16)s->u16Buffer[6] + 8U;
				if (u16FrameEndIndex >= RS485_MAX_BUFFER_SIZE)
				{
					Sci_ModbusResetMessage(s);
					return 0;
				}
			}
			if (s->ptr_no >= 7)
			{
				u16FrameEndIndex = (UINT16)s->u16Buffer[6] + 8U;
				if (s->ptr_no == u16FrameEndIndex)
				{
					s->csr = RS485_STA_RX_COMPLETE;
					s->ptr_no++;
					return 1;
				}
			}
			break;
		default:
			Sci_ModbusResetMessage(s);
			return 0;
		}
	}

	s->ptr_no++;
	if (s->ptr_no >= RS485_MAX_BUFFER_SIZE)
	{
		Sci_ModbusResetMessage(s);
	}

	return 0;
}

static void Sci_ModbusProcessFrame(void *pvProtocolCtx)
{
	struct RS485MSG *s = (struct RS485MSG *)pvProtocolCtx;

	s->AckType = RS485_ACK_POS;
	s->ErrorType = RS485_ERROR_NULL;

	CRC_verify(s);
	if (s->AckType == RS485_ACK_POS)
	{
		switch (s->enRs485CmdType)
		{
		case RS485_CMD_READ_REGS:
			Sci_Deal_ReadRegs_0x03(s);
			break;
		case RS485_CMD_WRITE_REG:
			Sci_Deal_WrReg_0x06(s);
			break;
		case RS485_CMD_WRITE_REGS:
			Sci_Deal_WrRegs_0x10(s);
			break;
		default:
			s->u16RdRegByteNum = 0;
			s->AckType = RS485_ACK_NEG;
			s->ErrorType = RS485_ERROR_CMD_INVALID;
			break;
		}
	}

	switch (s->enRs485CmdType)
	{
	case RS485_CMD_READ_REGS:
		Sci_ACK_0x03(s);
		break;
	case RS485_CMD_WRITE_REG:
	case RS485_CMD_WRITE_REGS:
		Sci_ACK_0x06_0x10(s);
		break;
	default:
		Sci_ModbusResetMessage(s);
		break;
	}
}

static UINT8 *Sci_ModbusGetTxBuffer(void *pvProtocolCtx)
{
	return ((struct RS485MSG *)pvProtocolCtx)->u16Buffer;
}

static UINT16 Sci_ModbusGetTxLength(void *pvProtocolCtx)
{
	return ((struct RS485MSG *)pvProtocolCtx)->AckLenth;
}

static UINT8 Sci_ModbusIsBusy(void *pvProtocolCtx)
{
	struct RS485MSG *s = (struct RS485MSG *)pvProtocolCtx;

	return (UINT8)((s->ptr_no != 0U) || (s->csr != RS485_STA_IDLE));
}

static void Sci_ModbusOnRxIdle(void *pvProtocolCtx)
{
	struct RS485MSG *s = (struct RS485MSG *)pvProtocolCtx;

	if ((s->ptr_no != 0U) && (s->csr == RS485_STA_IDLE))
	{
		Sci_ModbusResetMessage(s);
	}
}

static void Sci_ModbusOnTxComplete(void *pvProtocolCtx)
{
	Sci_ModbusResetMessage((struct RS485MSG *)pvProtocolCtx);
}

static void Sci_PortArmReceiver(struct SCI_PORT_RUNTIME *pstPort)
{
	volatile UINT16 u16Dummy;

	pstPort->u8FramePending = 0;
	pstPort->u16TxIndex = 0;
	pstPort->u16TxLength = 0;
	pstPort->pu8TxBuffer = 0;
	u16Dummy = pstPort->pstUsart->SR;
	u16Dummy = pstPort->pstUsart->DR;
	(void)u16Dummy;
	pstPort->pstUsart->CR1 |= (USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_IDLEIE);
	pstPort->pstUsart->CR1 &= (UINT16) ~(USART_CR1_TXEIE | USART_CR1_TCIE);
}

static void Sci_PortAbortTransfer(struct SCI_PORT_RUNTIME *pstPort)
{
	pstPort->u8FramePending = 0;
	pstPort->u16TxIndex = 0;
	pstPort->u16TxLength = 0;
	pstPort->pu8TxBuffer = 0;

	if (pstPort->pu8TxEnableFlag != 0)
	{
		*pstPort->pu8TxEnableFlag = 0;
	}
	if (pstPort->pu8TxFinishFlag != 0)
	{
		*pstPort->pu8TxFinishFlag = 0;
	}
	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfReset != 0))
	{
		pstPort->pstProtocolOps->pfReset(pstPort->pvProtocolCtx);
	}
	Sci_PortArmReceiver(pstPort);
}

static void Sci_PortStartTx(struct SCI_PORT_RUNTIME *pstPort)
{
	pstPort->u16TxIndex = 0;

	if (pstPort->pu8TxEnableFlag != 0)
	{
		*pstPort->pu8TxEnableFlag = 1;
	}
	if (pstPort->pu8TxFinishFlag != 0)
	{
		*pstPort->pu8TxFinishFlag = 0;
	}

	pstPort->pstUsart->CR1 &= (UINT16) ~(USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_IDLEIE | USART_CR1_TCIE);
	pstPort->pstUsart->CR1 |= (USART_CR1_TE | USART_CR1_TXEIE);
}

static void Sci_PortFinishTx(struct SCI_PORT_RUNTIME *pstPort)
{
	USART_ClearFlag(pstPort->pstUsart, USART_FLAG_TC);
	pstPort->pstUsart->CR1 &= (UINT16)~USART_CR1_TCIE;

	if (pstPort->pu8TxEnableFlag != 0)
	{
		*pstPort->pu8TxEnableFlag = 0;
	}
	if (pstPort->pu8TxFinishFlag != 0)
	{
		*pstPort->pu8TxFinishFlag = 1;
	}

	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfOnTxComplete != 0))
	{
		pstPort->pstProtocolOps->pfOnTxComplete(pstPort->pvProtocolCtx);
	}

	if (u8FlashUpdateE2PROM != 0U)
	{
		u8FlashUpdateE2PROM = 0;
		u8FlashUpdateFlag = 1;
	}

	Sci_PortArmReceiver(pstPort);
}

static void Sci_PortHandleError(struct SCI_PORT_RUNTIME *pstPort)
{
	volatile UINT16 u16Dummy;

	u16Dummy = pstPort->pstUsart->DR;
	(void)u16Dummy;

	if (pstPort->pu16ErrorCounter != 0)
	{
		(*pstPort->pu16ErrorCounter)++;
	}

	Sci_PortAbortTransfer(pstPort);
}

static void Sci_PortIRQHandler(struct SCI_PORT_RUNTIME *pstPort)
{
	UINT16 u16Status;

	u16Status = pstPort->pstUsart->SR;

	if ((u16Status & SCI_USART_ERROR_FLAGS) != 0U)
	{
		Sci_PortHandleError(pstPort);
		return;
	}

	if (((u16Status & USART_SR_RXNE) != 0U) &&
		((pstPort->pstUsart->CR1 & USART_CR1_RXNEIE) != 0U))
	{
		UINT8 u8RxData;

		Power_RecordComm();
		u8RxData = (UINT8)pstPort->pstUsart->DR;

		if ((pstPort->pstProtocolOps != 0) &&
			(pstPort->pstProtocolOps->pfRxFeed != 0) &&
			(pstPort->pstProtocolOps->pfRxFeed(pstPort->pvProtocolCtx, u8RxData) != 0U))
		{
			pstPort->u8FramePending = 1;
			pstPort->pstUsart->CR1 &= (UINT16) ~(USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_IDLEIE);
		}
	}

	u16Status = pstPort->pstUsart->SR;
	if (((u16Status & USART_SR_IDLE) != 0U) &&
		((pstPort->pstUsart->CR1 & USART_CR1_IDLEIE) != 0U))
	{
		volatile UINT16 u16Dummy;

		u16Dummy = pstPort->pstUsart->DR;
		(void)u16Dummy;

		if ((pstPort->u8FramePending == 0U) &&
			(pstPort->u16TxLength == 0U) &&
			(pstPort->pstProtocolOps != 0) &&
			(pstPort->pstProtocolOps->pfOnRxIdle != 0))
		{
			pstPort->pstProtocolOps->pfOnRxIdle(pstPort->pvProtocolCtx);
		}
	}

	if (((pstPort->pstUsart->SR & USART_SR_TXE) != 0U) &&
		((pstPort->pstUsart->CR1 & USART_CR1_TXEIE) != 0U))
	{
		if ((pstPort->pu8TxBuffer == 0) || (pstPort->u16TxIndex >= pstPort->u16TxLength))
		{
			pstPort->pstUsart->CR1 &= (UINT16)~USART_CR1_TXEIE;
			pstPort->pstUsart->CR1 |= USART_CR1_TCIE;
		}
		else
		{
			pstPort->pstUsart->DR = pstPort->pu8TxBuffer[pstPort->u16TxIndex++];
			if (pstPort->u16TxIndex >= pstPort->u16TxLength)
			{
				pstPort->pstUsart->CR1 &= (UINT16)~USART_CR1_TXEIE;
				pstPort->pstUsart->CR1 |= USART_CR1_TCIE;
			}
		}
	}

	if (((pstPort->pstUsart->SR & USART_SR_TC) != 0U) &&
		((pstPort->pstUsart->CR1 & USART_CR1_TCIE) != 0U))
	{
		Sci_PortFinishTx(pstPort);
	}
}

static void Sci_PortService(struct SCI_PORT_RUNTIME *pstPort)
{
	UINT8 u8FramePending;
	UINT32 primask;

	if (pstPort == 0)
	{
		return;
	}

	/* 原子地取走待处理标志，避免 ISR 在检查和清零之间提交的帧被丢弃。 */
	primask = __get_PRIMASK();
	__disable_irq();
	u8FramePending = pstPort->u8FramePending;
	pstPort->u8FramePending = 0U;
	if (primask == 0U)
	{
		__enable_irq();
	}

	if (u8FramePending == 0U)
	{
		return;
	}

	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfProcessFrame != 0))
	{
		pstPort->pstProtocolOps->pfProcessFrame(pstPort->pvProtocolCtx);
	}

	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfGetTxBuffer != 0))
	{
		pstPort->pu8TxBuffer = pstPort->pstProtocolOps->pfGetTxBuffer(pstPort->pvProtocolCtx);
	}
	else
	{
		pstPort->pu8TxBuffer = 0;
	}

	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfGetTxLength != 0))
	{
		pstPort->u16TxLength = pstPort->pstProtocolOps->pfGetTxLength(pstPort->pvProtocolCtx);
	}
	else
	{
		pstPort->u16TxLength = 0;
	}

	if ((pstPort->pu8TxBuffer != 0) && (pstPort->u16TxLength != 0U))
	{
		Sci_PortStartTx(pstPort);
	}
	else
	{
		Sci_PortAbortTransfer(pstPort);
	}
}

static UINT8 Sci_PortIsBusy(const struct SCI_PORT_RUNTIME *pstPort)
{
	if (pstPort == 0)
	{
		return 0;
	}

	if ((pstPort->u8FramePending != 0U) || (pstPort->u16TxLength != 0U))
	{
		return 1;
	}

	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfIsBusy != 0))
	{
		return pstPort->pstProtocolOps->pfIsBusy(pstPort->pvProtocolCtx);
	}

	return 0;
}

static void Sci_InitCommonPort(struct SCI_PORT_RUNTIME *pstPort,
							   IRQn_Type eIrqChannel,
							   UINT8 u8UseApb2Bus,
							   UINT32 u32UsartClock,
							   GPIO_TypeDef *pstTxGpio,
							   UINT16 u16TxPin,
							   GPIO_TypeDef *pstRxGpio,
							   UINT16 u16RxPin,
							   UINT32 u32RemapConfig)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	USART_InitTypeDef USART_InitStructure;
	NVIC_InitTypeDef NVIC_InitStructure;

	if (u8UseApb2Bus != 0U)
	{
		RCC_APB2PeriphClockCmd(u32UsartClock, ENABLE);
	}
	else
	{
		RCC_APB1PeriphClockCmd(u32UsartClock, ENABLE);
	}

	if (u32RemapConfig != 0U)
	{
		GPIO_PinRemapConfig(u32RemapConfig, ENABLE);
	}

	

	GPIO_InitStructure.GPIO_Pin = u16TxPin;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_10MHz;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
	GPIO_Init(pstTxGpio, &GPIO_InitStructure);

	GPIO_InitStructure.GPIO_Pin = u16RxPin;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
	GPIO_Init(pstRxGpio, &GPIO_InitStructure);

	if(pstPort->pstUsart == USART1)
		USART_InitStructure.USART_BaudRate = UART1_BAUD;
	else if(pstPort->pstUsart == USART2)
		USART_InitStructure.USART_BaudRate = UART2_BAUD;
	
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
	USART_Init(pstPort->pstUsart, &USART_InitStructure);

	pstPort->pstUsart->CR3 |= USART_CR3_EIE;
	USART_ITConfig(pstPort->pstUsart, USART_IT_RXNE, ENABLE);
	USART_ITConfig(pstPort->pstUsart, USART_IT_IDLE, ENABLE);
	USART_ITConfig(pstPort->pstUsart, USART_IT_TXE, DISABLE);
	USART_ITConfig(pstPort->pstUsart, USART_IT_TC, DISABLE);
	
	NVIC_InitStructure.NVIC_IRQChannel = eIrqChannel;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 3;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);

	USART_Cmd(pstPort->pstUsart, ENABLE);

	if (pstPort->pvProtocolCtx != 0)
	{
		Sci_DataInit((struct RS485MSG *)pstPort->pvProtocolCtx);
	}
	if ((pstPort->pstProtocolOps != 0) && (pstPort->pstProtocolOps->pfReset != 0))
	{
		pstPort->pstProtocolOps->pfReset(pstPort->pvProtocolCtx);
	}
	if (pstPort->pu16ErrorCounter != 0)
	{
		*pstPort->pu16ErrorCounter = 0;
	}
	if (pstPort->pu8TxEnableFlag != 0)
	{
		*pstPort->pu8TxEnableFlag = 0;
	}
	if (pstPort->pu8TxFinishFlag != 0)
	{
		*pstPort->pu8TxFinishFlag = 0;
	}

	Sci_PortArmReceiver(pstPort);
}

UINT8 Sci_IsAnyPortBusy(void)
{
	UINT8 busy;

	busy = (UINT8)Sci_PortIsBusy(&g_stSciPort1);
#ifdef _COMMOM_UPPER_SCI2
	busy = (UINT8)(busy || Sci_PortIsBusy(&g_stSciPort2));
#endif
#ifdef _COMMOM_UPPER_SCI3
	busy = (UINT8)(busy || Sci_PortIsBusy(&g_stSciPort3));
#endif
	return busy;
}

void Sci1_CommonUpper_IRQHandler(void)
{
	Sci_PortIRQHandler(&g_stSciPort1);
}

void Sci2_CommonUpper_IRQHandler(void)
{
#ifdef _COMMOM_UPPER_SCI2
	Sci_PortIRQHandler(&g_stSciPort2);
#endif
}

#ifdef _COMMOM_UPPER_SCI3
void Sci3_CommonUpper_IRQHandler(void)
{
	Sci_PortIRQHandler(&g_stSciPort3);
}
#endif

void InitSCI1_CommonUpper(void)
{
	Sci_InitCommonPort(&g_stSciPort1,
					   USART1_IRQn,
					   1U,
					   RCC_APB2Periph_USART1,
					   GPIOB,
					   GPIO_Pin_6,
					   GPIOB,
					   GPIO_Pin_7,
					   GPIO_Remap_USART1);
}

void InitSCI2_CommonUpper(void)
{
#ifdef _COMMOM_UPPER_SCI2
	Sci_InitCommonPort(&g_stSciPort2,
					   USART2_IRQn,
					   0U,
					   RCC_APB1Periph_USART2,
					   GPIOA,
					   GPIO_Pin_2,
					   GPIOA,
					   GPIO_Pin_3,
					   0U);
#endif
}

#ifdef _COMMOM_UPPER_SCI3
void InitSCI3_CommonUpper(void)
{
	Sci_InitCommonPort(&g_stSciPort3,
					   USART3_IRQn,
					   0U,
					   RCC_APB1Periph_USART3,
					   GPIOD,
					   GPIO_Pin_8,
					   GPIOD,
					   GPIO_Pin_9,
					   GPIO_FullRemap_USART3);
}
#endif

void InitUSART_CommonUpper(void)
{
#ifdef _COMMOM_UPPER_SCI1
	InitSCI1_CommonUpper();
#endif

#ifdef _COMMOM_UPPER_SCI2
	InitSCI2_CommonUpper();
#endif

#ifdef _COMMOM_UPPER_SCI3
	InitSCI3_CommonUpper();
#endif
}

void App_CommonUpper(void)
{
#ifdef _COMMOM_UPPER_SCI1
	Sci_PortService(&g_stSciPort1);
#endif

#ifdef _COMMOM_UPPER_SCI2
	Sci_PortService(&g_stSciPort2);
#endif

#ifdef _COMMOM_UPPER_SCI3
	Sci_PortService(&g_stSciPort3);
#endif
}

#if 1
#define debug_uart USART1
#else
#define debug_uart USART2
#endif
#define SCI_DEBUG_UART_TX_WAIT_LOOP ((UINT32)100000U)

int fputc(int ch, FILE *f)
{
	UINT32 wait_loop = SCI_DEBUG_UART_TX_WAIT_LOOP;

	/* 写一�字节到USART1 */
	USART_SendData(debug_uart, (uint8_t)ch);

	/* 等待发�结� */
	while ((USART_GetFlagStatus(debug_uart, USART_FLAG_TC) == RESET) && (wait_loop > 0U))
	{
		Feed_IWatchDog;
		wait_loop--;
	}

	return ch;
}
