/* Adapted from the user's Second_Task EEPROM port. Propagates bus errors. */
#include "24cxx.h"
#include "iic.h"

#define EEPROM_CAPACITY 256U
#define EEPROM_WRITE_ADDRESS 0xA0U
#define EEPROM_READ_ADDRESS 0xA1U

static bool SendChecked(uint8_t value)
{
    IIC_Send_Byte(value);
    return IIC_Wait_Ack() == 0U;
}

void AT24CXX_Init(void)
{
    IIC_Init();
}

bool AT24CXX_Read(uint16_t address, uint8_t *data, size_t length)
{
    if (data == NULL || address >= EEPROM_CAPACITY ||
        length > EEPROM_CAPACITY - address) {
        return false;
    }
    if (length == 0U) {
        return true;
    }
    IIC_Start();
    if (!SendChecked(EEPROM_WRITE_ADDRESS) || !SendChecked((uint8_t)address)) {
        IIC_Stop();
        return false;
    }
    IIC_Start();
    if (!SendChecked(EEPROM_READ_ADDRESS)) {
        IIC_Stop();
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        data[i] = IIC_Read_Byte(i + 1U < length ? 1U : 0U);
    }
    IIC_Stop();
    return true;
}

bool AT24CXX_WriteOneByte(uint16_t address, uint8_t value)
{
    if (address >= EEPROM_CAPACITY) {
        return false;
    }
    IIC_Start();
    bool ok = SendChecked(EEPROM_WRITE_ADDRESS) &&
              SendChecked((uint8_t)address) && SendChecked(value);
    IIC_Stop();
    return ok;
}
