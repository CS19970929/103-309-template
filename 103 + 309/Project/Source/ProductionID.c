#include "main.h"

PRODUCTION_ID_INFO ProductionInfor;

static void load_default(UINT8 *dest, const char *source, UINT16 *length)
{
    UINT16 n = (UINT16)strlen(source);
    if (n > PRODUCT_ID_LENGTH_MAX) n = PRODUCT_ID_LENGTH_MAX;
    memset(dest, 0, PRODUCT_ID_LENGTH_MAX);
    memcpy(dest, source, n);
    *length = n;
}

static UINT16 serial_length(const UINT8 *data)
{
    UINT16 n = 0U;
    while (n < PRODUCT_ID_LENGTH_MAX && data[n]) ++n;
    return n;
}

void InitProID(void)
{
    memset(&ProductionInfor, 0, sizeof(ProductionInfor));
    load_default(ProductionInfor.BMS_HardWareVersion, BMS_HARDWARE_VERDION_DEFAULT,
                 &ProductionInfor.BMS_HardWareVersionLength);
    load_default(ProductionInfor.BMS_SoftWareVersion, BMS_SOFTWARE_VERDION_DEFAULT,
                 &ProductionInfor.BMS_SoftWareVersionLength);
    if (StorageFlash_LoadSerial(ProductionInfor.BMS_SerialNumber, PRODUCT_ID_LENGTH_MAX))
        ProductionInfor.BMS_SerialNumberLength = serial_length(ProductionInfor.BMS_SerialNumber);
    else
        load_default(ProductionInfor.BMS_SerialNumber, BMS_SERIAL_NUMBER_DEFAULT,
                     &ProductionInfor.BMS_SerialNumberLength);
}

UINT8 ProductionID_SetSerial(const UINT8 *data)
{
    if (!data || !StorageFlash_SaveSerial(data, PRODUCT_ID_LENGTH_MAX)) return 0U;
    memcpy(ProductionInfor.BMS_SerialNumber, data, PRODUCT_ID_LENGTH_MAX);
    ProductionInfor.BMS_SerialNumberLength = serial_length(data);
    return 1U;
}

void WriteProID_Default(void)
{
    UINT8 serial[PRODUCT_ID_LENGTH_MAX];
    UINT16 length;
    load_default(serial, BMS_SERIAL_NUMBER_DEFAULT, &length);
    (void)ProductionID_SetSerial(serial);
}
