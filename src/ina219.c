#include "minibmc/ina219.h"

#include <errno.h>

#define REG_CONFIG 0x00
#define REG_BUS_V 0x02
#define REG_POWER 0x03
#define REG_CURRENT 0x04
#define REG_CAL 0x05

static int wr16(ina219_t *d, uint8_t reg, uint16_t v) {
    uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)(v & 0xFF)};
    return d->bus->write(d->bus, d->addr, reg, b, 2);
}

static int rd16(ina219_t *d, uint8_t reg, uint16_t *v) {
    uint8_t b[2];
    int rc = d->bus->read(d->bus, d->addr, reg, b, 2);
    if (rc) return rc;
    *v = (uint16_t)((b[0] << 8) | b[1]);
    return 0;
}

int ina219_init(ina219_t *dev, i2c_bus_t *bus, uint8_t addr) {
    uint16_t cfg;
    int rc;
    dev->bus = bus;
    dev->addr = addr;
    if ((rc = wr16(dev, REG_CONFIG, INA219_CONFIG_VALUE))) return rc;
    if ((rc = wr16(dev, REG_CAL, INA219_CAL_VALUE))) return rc;
    if ((rc = rd16(dev, REG_CONFIG, &cfg))) return rc;
    return cfg == INA219_CONFIG_VALUE ? 0 : -EIO; /* readback check */
}

int ina219_read(ina219_t *dev, ina219_reading_t *out) {
    uint16_t bus, cur, pwr;
    int rc;
    if ((rc = rd16(dev, REG_BUS_V, &bus))) return rc;
    if ((rc = rd16(dev, REG_CURRENT, &cur))) return rc;
    if ((rc = rd16(dev, REG_POWER, &pwr))) return rc;
    out->bus_v = (double)(bus >> 3) * 0.004; /* bits 15:3, 4 mV LSB */
    out->current_ma = (double)(int16_t)cur * INA219_CURRENT_LSB_MA;
    out->power_mw = (double)pwr * INA219_POWER_LSB_MW;
    return 0;
}
