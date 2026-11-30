#include "main.h"

UINT8 SeriesNum = 7U;
static UINT8 s_core_initialized;

void Runtime_Boot(void)
{
    UINT32 reset_cause = RCC->CSR;
    UINT16 sleep_flag = BootFlag_Read();
    UINT8 attempt, cell;

    SystemRuntime_CaptureFaultSnapshot();
    RCC_ClearFlag();
    InitDelay();
    Power_WaitForStopWake(sleep_flag);
    jtag_disableAndConfIO();
    InitNVIC();
    InitIO();
    Power_InitRtc();

    s_core_initialized = 0U;
    for (attempt = 0U; attempt < 3U; ++attempt)
    {
        if (StorageFlash_InitParameters())
        {
            s_core_initialized = 1U;
            break;
        }
        __delay_ms(20U);
    }
    StorageFlash_InitStatistics(reset_cause, sleep_flag);
    LogRecord_Init();
    InitSystemMonitorData_EEPROM();
    if (s_core_initialized)
    {
        InitData_SOC();
        InitAFE1();
        InitADC();
        SystemRuntime_MarkBootReady();
        LogRecord_RequestStartup();
    }
    else
    {
        close_ctlc();
        SystemError_SetActive(ERROR_EEPROM_STORE, 1U);
        for (cell = 0U; cell < sizeof(g_stCellInfoReport.u16VCell) /
            sizeof(g_stCellInfoReport.u16VCell[0]); ++cell)
            g_stCellInfoReport.u16VCell[cell] = 61001U;
    }

    InitTimer();
    InitUSART_CommonUpper();
    __enable_irq();
    SystemRuntime_SetProjectVersion(1U);
    InitProID();
    ClearLowPowerDebug();
    Init_IWDG();
}

void Runtime_RunOnce(void)
{
    if (Power_Mode() == BMS_RUN)
    {
        SysTime_LatchTaskFlags();
        if (s_core_initialized && !SystemError_IsActive(ERROR_STATUS_EEPROM_STORE))
        {
            ADC_Task();
            DataLoad_MosTemperature();
            App_AFEGet();
        }
        else
            close_ctlc();

        App_CommonUpper();
        if (s_core_initialized)
            App_LogRecord();
        App_FlashUpdate();
    }
    Power_Run(s_core_initialized);
    Feed_IWatchDog;
}
