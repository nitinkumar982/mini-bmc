#include "minibmc/bmc_state.h"

#include <string.h>

void bmc_state_init(bmc_state_t *st) {
    memset(st, 0, sizeof(*st));
    pthread_mutex_init(&st->mu, NULL);
    st->sel_next_id = 1;
    /* Default thresholds. */
    st->th[SENSOR_TEMP].hi_en = true;
    st->th[SENSOR_TEMP].hi = 60.0;
    st->th[SENSOR_VBUS].lo_en = st->th[SENSOR_VBUS].hi_en = true;
    st->th[SENSOR_VBUS].lo = 4.5;
    st->th[SENSOR_VBUS].hi = 5.5;
    st->th[SENSOR_CURRENT].hi_en = true;
    st->th[SENSOR_CURRENT].hi = 2500.0;
}

void bmc_state_destroy(bmc_state_t *st) { pthread_mutex_destroy(&st->mu); }

static void sel_append(bmc_state_t *st, const sensor_snapshot_t *s, int num, bool asserted, bool lower, double thr) {
    if (st->sel_len == SEL_MAX) { /* ring: drop the oldest */
        memmove(&st->sel[0], &st->sel[1], (SEL_MAX - 1) * sizeof(st->sel[0]));
        st->sel_len--;
    }
    sel_entry_t *e = &st->sel[st->sel_len++];
    e->id = st->sel_next_id++;
    e->ts_ms = s->ts_ms;
    e->wall_ms = s->wall_ms;
    e->sensor = (uint8_t)num;
    e->asserted = asserted;
    e->lower = lower;
    e->value = s->value[num];
    e->threshold = thr;
}

void bmc_state_update(bmc_state_t *st, const sensor_snapshot_t *snap) {
    pthread_mutex_lock(&st->mu);
    st->snap = *snap;
    for (int n = 1; n <= SENSOR_MAX; n++) {
        if (!sensor_valid(snap, n)) continue;
        threshold_t *t = &st->th[n];
        double v = snap->value[n];
        if (t->hi_en) {
            if (v > t->hi && !t->hi_alarm) {
                t->hi_alarm = true;
                sel_append(st, snap, n, true, false, t->hi);
            } else if (v <= t->hi && t->hi_alarm) {
                t->hi_alarm = false;
                sel_append(st, snap, n, false, false, t->hi);
            }
        }
        if (t->lo_en) {
            if (v < t->lo && !t->lo_alarm) {
                t->lo_alarm = true;
                sel_append(st, snap, n, true, true, t->lo);
            } else if (v >= t->lo && t->lo_alarm) {
                t->lo_alarm = false;
                sel_append(st, snap, n, false, true, t->lo);
            }
        }
    }
    pthread_mutex_unlock(&st->mu);
}

void bmc_state_snapshot(bmc_state_t *st, sensor_snapshot_t *out, threshold_t th_out[SENSOR_MAX + 1]) {
    pthread_mutex_lock(&st->mu);
    *out = st->snap;
    if (th_out) memcpy(th_out, st->th, sizeof(st->th));
    pthread_mutex_unlock(&st->mu);
}

size_t bmc_sel_count(bmc_state_t *st) {
    pthread_mutex_lock(&st->mu);
    size_t n = st->sel_len;
    pthread_mutex_unlock(&st->mu);
    return n;
}

bool bmc_sel_get(bmc_state_t *st, size_t idx, sel_entry_t *out) {
    bool ok = false;
    pthread_mutex_lock(&st->mu);
    if (idx < st->sel_len) {
        *out = st->sel[idx];
        ok = true;
    }
    pthread_mutex_unlock(&st->mu);
    return ok;
}

void bmc_sel_clear(bmc_state_t *st) {
    pthread_mutex_lock(&st->mu);
    st->sel_len = 0;
    pthread_mutex_unlock(&st->mu);
}
