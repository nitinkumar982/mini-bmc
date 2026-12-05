/* Sensor table, shared snapshot type and the background poller. */
#ifndef MINIBMC_SENSORS_H
#define MINIBMC_SENSORS_H
#include <stdbool.h>
#include <stdint.h>

#include "minibmc/hal_i2c.h"

enum { SENSOR_TEMP = 1, SENSOR_PRESSURE, SENSOR_HUMIDITY, SENSOR_VBUS, SENSOR_CURRENT, SENSOR_POWER };
#define SENSOR_MAX 6

typedef struct {
    const char *id;           /* Redfish resource id */
    const char *name;
    const char *unit;         /* native unit used on IPMI / CLI */
    const char *redfish_unit; /* unit exposed over Redfish */
    const char *redfish_type;
    double redfish_scale;     /* native -> Redfish unit */
} sensor_info_t;

/* Native units: degC, Pa, %RH, V, mA, mW. Returns NULL for an invalid number. */
const sensor_info_t *sensor_info(int num);

typedef struct {
    double value[SENSOR_MAX + 1]; /* index = sensor number */
    bool bme_ok, ina_ok;
    uint64_t ts_ms;   /* monotonic (uptime) */
    uint64_t wall_ms; /* Unix epoch, for log timestamps */
    uint32_t seq;
} sensor_snapshot_t;

bool sensor_valid(const sensor_snapshot_t *s, int num);
uint64_t bmc_now_ms(void);
uint64_t bmc_wall_ms(void);

struct bmc_state;
typedef struct sensor_poller sensor_poller_t;

sensor_poller_t *sensor_poller_start(i2c_bus_t *bus, struct bmc_state *st, unsigned interval_ms);
void sensor_poller_stop(sensor_poller_t *p);

#endif
