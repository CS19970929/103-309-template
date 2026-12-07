#include "main.h"

#define LOG_COUNT FLASH_STORAGE_LOG_RECORD_COUNT

static UINT8 records[LOG_COUNT][2], point, pending;
static UINT8 recent[Record_len], recent_point;
static UINT8 system_active;
static UINT32 interval_seconds;

void LogRecord_AddSeconds(UINT32 seconds)
{
    if (seconds>0xFFFFFFFFUL-interval_seconds) interval_seconds=0xFFFFFFFFUL;
    else interval_seconds+=seconds;
}

static void queue(LogEventArray event)
{
    UINT8 delta;
    if (event<=BMS_EVENT_NULL1 || event>=EVENT_NUM) return;
    if (event==BMS_START_UP) delta=0U;
    else if (interval_seconds<=60U) delta=171U;
    else if (interval_seconds<=3600UL*168U)
        delta=(UINT8)((interval_seconds+3599U)/3600U);
    else delta=170U;
    interval_seconds=0U;
    records[point][0]=(UINT8)event;
    records[point][1]=delta;
    point=(UINT8)((point+1U)%LOG_COUNT);
    if (pending<LOG_COUNT) ++pending;
}

void LogRecord_RequestStartup(void) { queue(BMS_START_UP); }
void LogRecord_RequestSleep(void) { queue(BMS_SLEEP); }

void FaultWarnRecord2(enum FaultFlag num)
{
    /* Preserve the existing fault codes in the recent-alarm protocol.
     * The persistent event window keeps its original event-number mapping. */
    static const UINT8 events[PROT_COUNT]={
        VCELL_OVP,VCELL_UVP,VBUS_OVP,VBUS_UVP,CHG_OCP,DSG_OCP,
        CHG_OTP,CHG_UTP,DSG_OTP,DSG_UTP,0U,VDELTA_OP,0U
    };
    if (num<CellOvp_First || num>CellSocUp_Third) return;
    recent[recent_point]=(UINT8)num;
    recent_point=(UINT8)((recent_point+1U)%Record_len);
    if (num>=CellOvp_Third) queue((LogEventArray)events[num-CellOvp_Third]);
}

UINT8 LogRecord_RecentFault(UINT16 back)
{
    if (back>=Record_len) return 0U;
    return recent[(recent_point+Record_len-1U-back)%Record_len];
}

void LogRecord_ClearRecentFaults(void)
{
    memset(recent,0,sizeof(recent));
    recent_point=0U;
}

void App_LogRecord(void)
{
    UINT8 active=0U, rising;
    if (g_st_SysTimeFlag.bits.b1Sys1000msFlag) LogRecord_AddSeconds(1U);
    if (System_ERROR_UserCallback(ERROR_STATUS_AFE1)) active|=1U;
    if (System_ERROR_UserCallback(ERROR_STATUS_EEPROM_STORE) ||
        System_ERROR_UserCallback(ERROR_STATUS_EEPROM_COM)) active|=2U;
    if (System_ERROR_UserCallback(ERROR_STATUS_CBC_DSG)) active|=4U;
    rising=active & (UINT8)~system_active;
    system_active=active;
    if (rising&1U) queue(AFE1_ERR);
    if (rising&2U) queue(EEPROM_ERR);
    if (rising&4U) queue(CBC_ERR);
}

UINT8 LogRecord_Flush(void)
{
    UINT8 start=(UINT8)((point+LOG_COUNT-pending)%LOG_COUNT);
    UINT8 written=StorageFlash_AppendLogs(records,start,pending);
    pending-=written;
    return pending==0U;
}

void LogRecord_Init(void)
{
    if (!StorageFlash_LoadLogData(&point,records)) {
        System_ERROR_UserCallback(ERROR_EEPROM_STORE);
        memset(records,0,sizeof(records));
        point=0U;
    }
    pending=0U;
}

void Sci_ACK_0x03_ReadRegs_EventRecord(UINT8 buff[])
{
    UINT16 j;
    for (j=0U;j<LOG_COUNT;++j) {
        UINT8 k=(UINT8)((point+LOG_COUNT-1U-j)%LOG_COUNT);
        buff[2U*j]=records[k][0];
        buff[2U*j+1U]=records[k][1];
    }
}

void Sci_WrReg_0x06_Reset_EventRecord(struct RS485MSG *s)
{
    UINT16 value=s->u16Buffer[5]+(s->u16Buffer[4]<<8);
    if (!value) return;
    if (value!=1U) {
        s->AckType=RS485_ACK_NEG;
        s->ErrorType=RS485_ERROR_DATA_INVALID;
    } else if (!StorageFlash_ClearLog()) {
        s->AckType=RS485_ACK_NEG;
        s->ErrorType=RS485_ERROR_CMD_INVALID;
    } else {
        memset(records,0,sizeof(records));
        point=pending=0U;
    }
}
