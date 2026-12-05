#include "main.h"

typedef void (*pFunction)(void);
pFunction Jump_To_Application;
uint32_t JumpAddress;

/* Keep the installed bootloader flag addresses; reject unsupported geometry. */
#define FLASH_SIZE_KB_ADDR 0x1FFFF7E0u
#define FLASH_BASE_ADDR 0x08000000u

static uint32_t flash_end(void)
{
    uint16_t kb = *(volatile const uint16_t *)FLASH_SIZE_KB_ADDR;
    if (kb < 16u || kb > 1024u)
        return FLASH_BASE_ADDR;
    return FLASH_BASE_ADDR + (uint32_t)kb * 1024u;
}

static bool flash_halfword_valid(uint32_t address)
{
    return !(address & 1u) && address >= FLASH_BASE_ADDR &&
           address < flash_end() && flash_end() - address >= 2u;
}

FLASH_Status FlashWriteOneHalfWord(uint32_t StartAddr, uint16_t Buffer)
{
    FLASH_Status result = FLASH_ERROR_PG;
    uint32_t page_size, page, other, p;
    uint16_t other_value = 0xFFFFu;
    uint16_t previous;

    if (!flash_halfword_valid(StartAddr))
        return FLASH_ERROR_PG;
    if (StartAddr != FLASH_ADDR_UPDATE_FLAG && StartAddr != FLASH_ADDR_SLEEP_FLAG)
        return FLASH_ERROR_PG;

    previous = *(volatile const uint16_t *)StartAddr;
    if (previous == Buffer)
        return FLASH_COMPLETE;

    page_size = (flash_end() - FLASH_BASE_ADDR > 128u * 1024u) ? 2048u : 1024u;
    page = StartAddr & ~(page_size - 1u);
    other = (StartAddr == FLASH_ADDR_UPDATE_FLAG) ? FLASH_ADDR_SLEEP_FLAG : FLASH_ADDR_UPDATE_FLAG;
    if (flash_halfword_valid(other) && (other & ~(page_size - 1u)) == page)
        other_value = *(volatile const uint16_t *)other;

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);

    if ((previous & Buffer) != Buffer)
    {
        /* Do not erase a page containing firmware or unrelated data. */
        for (p = page; p < page + page_size; p += 2u)
            if (p != StartAddr && p != other &&
                *(volatile const uint16_t *)p != 0xFFFFu)
                goto done;

        result = FLASH_ErasePage(page);
        if (result != FLASH_COMPLETE)
            goto done;

        if (other_value != 0xFFFFu)
        {
            result = FLASH_ProgramHalfWord(other, other_value);
            if (result != FLASH_COMPLETE ||
                *(volatile const uint16_t *)other != other_value)
            {
                result = FLASH_ERROR_PG;
                goto done;
            }
        }
    }

    result = FLASH_COMPLETE;
    if (Buffer != 0xFFFFu)
        result = FLASH_ProgramHalfWord(StartAddr, Buffer);
    if (result == FLASH_COMPLETE && *(volatile const uint16_t *)StartAddr != Buffer)
        result = FLASH_ERROR_PG;
done:
    FLASH_Lock();
    return result;
}

/*
	函数功能:	读取指定地址的半字(16位数据)
	输入参数:	faddr:读地址(此地址必须为2的倍数!!)
	返回值: 	对应数据
*/
UINT16 FlashReadOneHalfWord(UINT32 faddr)
{
	return flash_halfword_valid(faddr) ? *(vu16 *)faddr : 0xFFFFu;
}

void FlashTest(void)
{
	/*
	if(FLASH_COMPLETE != FlashWriteOneHalfWord(FLASH_ADDR_UPDATE_FLAG - 1024, FLASH_TO_APP_VALUE -1)) {
		Flash_Faultcnt++;
	}

	g_stCellInfoReport.u16VCell[2] = FlashReadOneHalfWord(FLASH_ADDR_UPDATE_FLAG - 1024);
	*/
	g_stCellInfoReport.u16VCell[2] = FlashReadOneHalfWord(FLASH_ADDR_UPDATE_FLAG);
}

void App_FlashUpdate(void)
{
#ifdef _IAP
	if (1 == u8FlashUpdateFlag)
	{
		SH367309_DriverMos_Ctrl(GPIO_CHG, 0);
		SH367309_DriverMos_Ctrl(GPIO_DSG, 0);
		__delay_ms(10);
		u8FlashUpdateFlag = 0;
		__disable_fault_irq();
		MCU_RESET(); // reset避免了一切中断初始化问题
	}
#endif
}

void APP_To_IAP_Jump(void)
{
	if (((*(__IO uint32_t *)FLASH_ADDR_IAP_START) & 0x2FFE0000) == 0x20000000)
	{ // 判断APP区是否有代码

		JumpAddress = *(__IO uint32_t *)(FLASH_ADDR_IAP_START + 4); // Jump to user application
		Jump_To_Application = (pFunction)JumpAddress;
		__set_MSP(*(__IO uint32_t *)FLASH_ADDR_IAP_START); // Initialize user application's Stack Pointer
		Jump_To_Application();							   // Jump to application
	}
}

void InitAreaSelect(void)
{
	if (FlashReadOneHalfWord(FLASH_ADDR_UPDATE_FLAG) == FLASH_TO_IAP_VALUE)
	{
		APP_To_IAP_Jump(); // 跳回去不能开各种中断或者初始化，也即下面的初始化不能放上来
	}
}
