#ifndef BH1750_H
#define BH1750_H

#include <stdint.h>

/* Call from Sensor_Task with I2C1MutexHandle held.
 * Returns illuminance in 0.1 lx, or INT32_MIN while starting or on error. */
int32_t BH1750_SampleLuxX10(void);

#endif
