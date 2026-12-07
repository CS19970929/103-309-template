#ifndef BMS_REGISTERS_H
#define BMS_REGISTERS_H
struct RS485MSG;
void Sci_Deal_ReadRegs_0x03(struct RS485MSG *s);
void Sci_Deal_WrReg_0x06(struct RS485MSG *s);
void Sci_Deal_WrRegs_0x10(struct RS485MSG *s);
void Sci_ACK_0x03(struct RS485MSG *s);
void Sci_ACK_0x06_0x10(struct RS485MSG *s);
#endif
