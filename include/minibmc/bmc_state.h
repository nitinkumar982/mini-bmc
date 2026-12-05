/* Shared, mutex-protected BMC state: latest readings, thresholds and the event log. */
#ifndef MINIBMC_BMC_STATE_H
#define MINIBMC_BMC_STATE_H
#include <pthread.h>
#include <stddef.h>

#include "minibmc/sensors.h"

#define SEL_MAX 128

typedef struct {
    uint32_t id;
    uint64_t ts_ms;   /* uptime */
    uint64_t wall_ms; /* Unix epoch */
    uint8_t sensor;
    bool asserted; /* true = threshold crossed, false = back in range */
    bool lower;    /* true = lower threshold, false = upper */
    double value;
    double threshold;
} sel_entry_t;

typedef struct {
    bool lo_en, hi_en;
    double lo, hi;
    bool lo_alarm, hi_alarm;
} threshold_t;

typedef struct bmc_state {
    pthread_mutex_t mu;
    sensor_snapshot_t snap;
    threshold_t th[SENSOR_MAX + 1];
    sel_entry_t sel[SEL_MAX];
    size_t sel_len;
    uint32_t sel_next_id;
} bmc_state_t;

void bmc_state_init(bmc_state_t *st);
void bmc_state_destroy(bmc_state_t *st);
/* Store a new snapshot and evaluate thresholds (appends SEL entries on edges). */
void bmc_state_update(bmc_state_t *st, const sensor_snapshot_t *snap);
/* th_out may be NULL. */
void bmc_state_snapshot(bmc_state_t *st, sensor_snapshot_t *out, threshold_t th_out[SENSOR_MAX + 1]);

size_t bmc_sel_count(bmc_state_t *st);
bool bmc_sel_get(bmc_state_t *st, size_t idx, sel_entry_t *out);
void bmc_sel_clear(bmc_state_t *st);

#endif
