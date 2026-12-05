/*
 * I2C hardware abstraction layer.
 *
 * Drivers talk to an i2c_bus_t, never to /dev/i2c-* directly. Two backends:
 *   - i2c_linux_open(): real hardware through the Linux i2c-dev interface
 *   - i2c_sim_create(): register-level simulation of a BME280 and INA219,
 *     so the whole stack runs and is testable without hardware.
 */
#ifndef MINIBMC_HAL_I2C_H
#define MINIBMC_HAL_I2C_H
#include <stddef.h>
#include <stdint.h>

typedef struct i2c_bus i2c_bus_t;

struct i2c_bus {
    /* Write `reg`, repeated-start, read `len` bytes. Returns 0 or -errno. */
    int (*read)(i2c_bus_t *bus, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
    /* Write `reg` followed by `len` bytes. Returns 0 or -errno. */
    int (*write)(i2c_bus_t *bus, uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
    void (*destroy)(i2c_bus_t *bus);
};

i2c_bus_t *i2c_linux_open(const char *dev_path);

/* Simulated bus: BME280 @0x76, INA219 @0x40. */
i2c_bus_t *i2c_sim_create(unsigned seed);
/* Pin raw ADC values (disables the random walk) - used by tests/fault injection. */
void i2c_sim_force_bme(i2c_bus_t *bus, int32_t adc_t, int32_t adc_p, int32_t adc_h);
void i2c_sim_force_ina(i2c_bus_t *bus, double bus_v, double current_ma);
/* Resume the random walk. */
void i2c_sim_release(i2c_bus_t *bus);

static inline void i2c_destroy(i2c_bus_t *bus) {
    if (bus && bus->destroy) bus->destroy(bus);
}

#endif
