/* Register-level INA219 driver (bus voltage, current, power). */
#ifndef MINIBMC_INA219_H
#define MINIBMC_INA219_H
#include "minibmc/hal_i2c.h"

#define INA219_DEFAULT_ADDR 0x40

/* Assumes the common 0.1 ohm shunt. Cal = 0.04096 / (current_lsb * r_shunt) = 4096. */
#define INA219_CURRENT_LSB_MA 0.1
#define INA219_POWER_LSB_MW (20.0 * INA219_CURRENT_LSB_MA)
#define INA219_CAL_VALUE 4096
#define INA219_CONFIG_VALUE 0x399F /* 32 V range, /8 gain (320 mV), 12-bit, continuous */

typedef struct {
    i2c_bus_t *bus;
    uint8_t addr;
} ina219_t;

typedef struct {
    double bus_v;
    double current_ma;
    double power_mw;
} ina219_reading_t;

int ina219_init(ina219_t *dev, i2c_bus_t *bus, uint8_t addr);
int ina219_read(ina219_t *dev, ina219_reading_t *out);

#endif
