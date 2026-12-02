#include "bh1750.h"
#include "i2c.h"

#define BH1750_ADDR_LOW   (0x23U << 1)
#define BH1750_ADDR_HIGH  (0x5CU << 1)
#define BH1750_IO_TIMEOUT 20U
#define BH1750_FIRST_MEASUREMENT_MS 200U

// 获取光照强度
int32_t BH1750_SampleLuxX10(void)
{
    static uint16_t address;
    static uint32_t started_at;

    if (address == 0U)
    {
        uint8_t command = 0x10U;  /* Continuous high-resolution measurement. */

        if (HAL_I2C_Master_Transmit(&hi2c1, BH1750_ADDR_LOW, &command, 1U,
                                    BH1750_IO_TIMEOUT) == HAL_OK)
        {
            address = BH1750_ADDR_LOW;
        }
        else if (HAL_I2C_Master_Transmit(&hi2c1, BH1750_ADDR_HIGH, &command, 1U,
                                         BH1750_IO_TIMEOUT) == HAL_OK)
        {
            address = BH1750_ADDR_HIGH;
        }
        started_at = HAL_GetTick();
        return INT32_MIN;
    }

    if ((uint32_t)(HAL_GetTick() - started_at) < BH1750_FIRST_MEASUREMENT_MS)
    {
        return INT32_MIN;
    }

    uint8_t data[2];
    if (HAL_I2C_Master_Receive(&hi2c1, address, data, sizeof(data),
                               BH1750_IO_TIMEOUT) != HAL_OK)
    {
        address = 0U;
        return INT32_MIN;
    }

    const uint32_t raw = ((uint32_t)data[0] << 8) | data[1];
    /* Default measurement time. Convert raw / 1.2 lx to tenths of a lux. */
    return (int32_t)((raw * 25U + 1U) / 3U);
}
