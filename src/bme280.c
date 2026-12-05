#include "minibmc/bme280.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

#define REG_CALIB_A 0x88 /* 0x88..0x9F (T1..P9) */
#define REG_H1 0xA1
#define REG_ID 0xD0
#define REG_RESET 0xE0
#define REG_CALIB_B 0xE1 /* 0xE1..0xE7 (H2..H6) */
#define REG_CTRL_HUM 0xF2
#define REG_STATUS 0xF3
#define REG_CTRL_MEAS 0xF4
#define REG_DATA 0xF7

#define CHIP_ID_BME280 0x60
#define CMD_SOFT_RESET 0xB6
#define CTRL_HUM_X1 0x01
#define CTRL_MEAS_FORCED_X1 0x25 /* osrs_t x1, osrs_p x1, forced mode */
#define STATUS_MEASURING 0x08

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int32_t bme280_compensate_temp(const bme280_calib_t *c, int32_t adc_t, int32_t *t_fine) {
    int32_t var1 = (((adc_t >> 3) - ((int32_t)c->T1 * 2)) * (int32_t)c->T2) >> 11;
    int32_t var2 = (((((adc_t >> 4) - (int32_t)c->T1) * ((adc_t >> 4) - (int32_t)c->T1)) >> 12) * (int32_t)c->T3) >> 14;
    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) >> 8;
}

uint32_t bme280_compensate_pressure(const bme280_calib_t *c, int32_t adc_p, int32_t t_fine) {
    int64_t var1 = (int64_t)t_fine - 128000;
    int64_t var2 = var1 * var1 * (int64_t)c->P6;
    var2 += (var1 * (int64_t)c->P5) * 131072; /* << 17 */
    var2 += (int64_t)c->P4 * 34359738368LL; /* << 35 */
    var1 = ((var1 * var1 * (int64_t)c->P3) >> 8) + ((var1 * (int64_t)c->P2) * 4096);
    var1 = ((((int64_t)1 << 47) + var1) * (int64_t)c->P1) >> 33;
    if (var1 == 0) return 0; /* avoid division by zero */
    int64_t p = 1048576 - adc_p;
    p = ((p * 2147483648LL - var2) * 3125) / var1; /* p << 31 */
    var1 = ((int64_t)c->P9 * (p >> 13) * (p >> 13)) >> 25;
    var2 = ((int64_t)c->P8 * p) >> 19;
    p = ((p + var1 + var2) >> 8) + ((int64_t)c->P7 * 16);
    return (uint32_t)p;
}

uint32_t bme280_compensate_humidity(const bme280_calib_t *c, int32_t adc_h, int32_t t_fine) {
    int32_t v = t_fine - 76800;
    v = (((((adc_h << 14) - ((int32_t)c->H4 * 1048576) - ((int32_t)c->H5 * v)) + 16384) >> 15) *
         (((((((v * (int32_t)c->H6) >> 10) * (((v * (int32_t)c->H3) >> 11) + 32768)) >> 10) + 2097152) *
               (int32_t)c->H2 + 8192) >> 14));
    v = v - (((((v >> 15) * (v >> 15)) >> 7) * (int32_t)c->H1) >> 4);
    if (v < 0) v = 0;
    if (v > 419430400) v = 419430400;
    return (uint32_t)(v >> 12);
}

static int load_calibration(bme280_t *dev) {
    uint8_t a[24], h1, b[7];
    int rc;
    if ((rc = dev->bus->read(dev->bus, dev->addr, REG_CALIB_A, a, sizeof(a)))) return rc;
    if ((rc = dev->bus->read(dev->bus, dev->addr, REG_H1, &h1, 1))) return rc;
    if ((rc = dev->bus->read(dev->bus, dev->addr, REG_CALIB_B, b, sizeof(b)))) return rc;

    bme280_calib_t *c = &dev->cal;
    c->T1 = le16(&a[0]);
    c->T2 = (int16_t)le16(&a[2]);
    c->T3 = (int16_t)le16(&a[4]);
    c->P1 = le16(&a[6]);
    c->P2 = (int16_t)le16(&a[8]);
    c->P3 = (int16_t)le16(&a[10]);
    c->P4 = (int16_t)le16(&a[12]);
    c->P5 = (int16_t)le16(&a[14]);
    c->P6 = (int16_t)le16(&a[16]);
    c->P7 = (int16_t)le16(&a[18]);
    c->P8 = (int16_t)le16(&a[20]);
    c->P9 = (int16_t)le16(&a[22]);
    c->H1 = h1;
    c->H2 = (int16_t)le16(&b[0]);
    c->H3 = b[2];
    c->H4 = (int16_t)(((int8_t)b[3] * 16) | (b[4] & 0x0F));
    c->H5 = (int16_t)(((int8_t)b[5] * 16) | (b[4] >> 4));
    c->H6 = (int8_t)b[6];
    return 0;
}

int bme280_init(bme280_t *dev, i2c_bus_t *bus, uint8_t addr) {
    int rc;
    uint8_t id, cmd = CMD_SOFT_RESET;
    memset(dev, 0, sizeof(*dev));
    dev->bus = bus;
    dev->addr = addr;

    if ((rc = bus->read(bus, addr, REG_ID, &id, 1))) return rc;
    if (id != CHIP_ID_BME280) return -ENODEV; /* 0x58 would be a BMP280 (no humidity) */
    if ((rc = bus->write(bus, addr, REG_RESET, &cmd, 1))) return rc;
    usleep(3000); /* power-on-reset / startup time */
    return load_calibration(dev);
}

int bme280_read(bme280_t *dev, bme280_reading_t *out) {
    int rc;
    uint8_t hum = CTRL_HUM_X1, meas = CTRL_MEAS_FORCED_X1, st = STATUS_MEASURING, d[8];

    /* ctrl_hum only takes effect after a write to ctrl_meas. */
    if ((rc = dev->bus->write(dev->bus, dev->addr, REG_CTRL_HUM, &hum, 1))) return rc;
    if ((rc = dev->bus->write(dev->bus, dev->addr, REG_CTRL_MEAS, &meas, 1))) return rc;

    for (int i = 0; i < 20 && (st & STATUS_MEASURING); i++) { /* forced conversion takes ~8 ms */
        usleep(1000);
        if ((rc = dev->bus->read(dev->bus, dev->addr, REG_STATUS, &st, 1))) return rc;
    }
    if (st & STATUS_MEASURING) return -ETIMEDOUT;

    if ((rc = dev->bus->read(dev->bus, dev->addr, REG_DATA, d, sizeof(d)))) return rc;
    int32_t adc_p = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
    int32_t adc_t = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);
    int32_t adc_h = ((int32_t)d[6] << 8) | d[7];

    int32_t t_fine;
    out->temp_c = bme280_compensate_temp(&dev->cal, adc_t, &t_fine) / 100.0;
    out->pressure_pa = bme280_compensate_pressure(&dev->cal, adc_p, t_fine) / 256.0;
    out->humidity_pct = bme280_compensate_humidity(&dev->cal, adc_h, t_fine) / 1024.0;
    return 0;
}
