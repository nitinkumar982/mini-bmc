/* Register-level BME280 driver (temperature, pressure, humidity). */
#ifndef MINIBMC_BME280_H
#define MINIBMC_BME280_H
#include "minibmc/hal_i2c.h"

#define BME280_DEFAULT_ADDR 0x76

typedef struct {
    uint16_t T1;
    int16_t T2, T3;
    uint16_t P1;
    int16_t P2, P3, P4, P5, P6, P7, P8, P9;
    uint8_t H1, H3;
    int16_t H2, H4, H5;
    int8_t H6;
} bme280_calib_t;

typedef struct {
    i2c_bus_t *bus;
    uint8_t addr;
    bme280_calib_t cal;
} bme280_t;

typedef struct {
    double temp_c;
    double pressure_pa;
    double humidity_pct;
} bme280_reading_t;

/* Compensation formulas from the Bosch datasheet (section 4.2.3). Pure functions. */
int32_t bme280_compensate_temp(const bme280_calib_t *c, int32_t adc_t, int32_t *t_fine); /* 0.01 degC */
uint32_t bme280_compensate_pressure(const bme280_calib_t *c, int32_t adc_p, int32_t t_fine); /* Pa * 256 */
uint32_t bme280_compensate_humidity(const bme280_calib_t *c, int32_t adc_h, int32_t t_fine); /* %RH * 1024 */

int bme280_init(bme280_t *dev, i2c_bus_t *bus, uint8_t addr);
int bme280_read(bme280_t *dev, bme280_reading_t *out);

#endif
