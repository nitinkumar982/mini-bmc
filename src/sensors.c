#include "minibmc/sensors.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "minibmc/bme280.h"
#include "minibmc/bmc_state.h"
#include "minibmc/ina219.h"
#include "minibmc/log.h"

static const sensor_info_t TABLE[SENSOR_MAX + 1] = {
    [SENSOR_TEMP] = {"Temperature", "Ambient Temperature", "degC", "Cel", "Temperature", 1.0},
    [SENSOR_PRESSURE] = {"Pressure", "Barometric Pressure", "Pa", "Pa", "Pressure", 1.0},
    [SENSOR_HUMIDITY] = {"Humidity", "Relative Humidity", "%RH", "%", "Humidity", 1.0},
    [SENSOR_VBUS] = {"BusVoltage", "Supply Voltage", "V", "V", "Voltage", 1.0},
    [SENSOR_CURRENT] = {"Current", "Supply Current", "mA", "A", "Current", 0.001},
    [SENSOR_POWER] = {"Power", "Supply Power", "mW", "W", "Power", 0.001},
};

const sensor_info_t *sensor_info(int num) {
    return (num >= 1 && num <= SENSOR_MAX) ? &TABLE[num] : NULL;
}

bool sensor_valid(const sensor_snapshot_t *s, int num) {
    if (num >= SENSOR_TEMP && num <= SENSOR_HUMIDITY) return s->bme_ok;
    if (num >= SENSOR_VBUS && num <= SENSOR_POWER) return s->ina_ok;
    return false;
}

uint64_t bmc_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

uint64_t bmc_wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

struct sensor_poller {
    pthread_t thread;
    atomic_bool stop;
    i2c_bus_t *bus;
    bmc_state_t *st;
    unsigned interval_ms;
    bme280_t bme;
    ina219_t ina;
    bool bme_ready, ina_ready;
    sensor_snapshot_t snap;
};

static void poll_once(struct sensor_poller *p) {
    sensor_snapshot_t *s = &p->snap;

    if (!p->bme_ready) {
        int rc = bme280_init(&p->bme, p->bus, BME280_DEFAULT_ADDR);
        p->bme_ready = (rc == 0);
        if (rc) BMC_LOG("BME280 init failed: %s (will retry)", strerror(-rc));
    }
    if (!p->ina_ready) {
        int rc = ina219_init(&p->ina, p->bus, INA219_DEFAULT_ADDR);
        p->ina_ready = (rc == 0);
        if (rc) BMC_LOG("INA219 init failed: %s (will retry)", strerror(-rc));
    }

    s->bme_ok = false;
    if (p->bme_ready) {
        bme280_reading_t r;
        int rc = bme280_read(&p->bme, &r);
        if (rc == 0) {
            s->value[SENSOR_TEMP] = r.temp_c;
            s->value[SENSOR_PRESSURE] = r.pressure_pa;
            s->value[SENSOR_HUMIDITY] = r.humidity_pct;
            s->bme_ok = true;
        } else {
            BMC_LOG("BME280 read failed: %s", strerror(-rc));
            p->bme_ready = false; /* re-init on next cycle */
        }
    }

    s->ina_ok = false;
    if (p->ina_ready) {
        ina219_reading_t r;
        int rc = ina219_read(&p->ina, &r);
        if (rc == 0) {
            s->value[SENSOR_VBUS] = r.bus_v;
            s->value[SENSOR_CURRENT] = r.current_ma;
            s->value[SENSOR_POWER] = r.power_mw;
            s->ina_ok = true;
        } else {
            BMC_LOG("INA219 read failed: %s", strerror(-rc));
            p->ina_ready = false;
        }
    }

    s->ts_ms = bmc_now_ms();
    s->wall_ms = bmc_wall_ms();
    s->seq++;
    bmc_state_update(p->st, s);
}

static void *poller_main(void *arg) {
    struct sensor_poller *p = arg;
    while (!atomic_load(&p->stop)) {
        poll_once(p);
        for (unsigned waited = 0; waited < p->interval_ms && !atomic_load(&p->stop); waited += 20) usleep(20000);
    }
    return NULL;
}

sensor_poller_t *sensor_poller_start(i2c_bus_t *bus, bmc_state_t *st, unsigned interval_ms) {
    struct sensor_poller *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->bus = bus;
    p->st = st;
    p->interval_ms = interval_ms ? interval_ms : 1000;
    atomic_init(&p->stop, false);
    if (pthread_create(&p->thread, NULL, poller_main, p) != 0) {
        free(p);
        return NULL;
    }
    return p;
}

void sensor_poller_stop(sensor_poller_t *p) {
    if (!p) return;
    atomic_store(&p->stop, true);
    pthread_join(p->thread, NULL);
    free(p);
}
