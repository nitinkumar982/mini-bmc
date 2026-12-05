#include "minibmc/config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void seterr(char *err, size_t errlen, const char *fmt, const char *a) {
    if (err && errlen) snprintf(err, errlen, fmt, a);
}

/* Parse into `th` (a scratch copy), leaving st untouched. */
static int parse_into(threshold_t *th, const char *line_in, char *err, size_t errlen) {
    char line[256];
    if (strlen(line_in) >= sizeof(line)) {
        seterr(err, errlen, "%s", "line too long");
        return -1;
    }
    strcpy(line, line_in);
    char *hash = strchr(line, '#');
    if (hash) *hash = '\0';
    char *s = trim(line);
    if (!*s) return 0;

    char *eq = strchr(s, '=');
    if (!eq) {
        seterr(err, errlen, "expected '<sensor>.<lo|hi> = <value>': %s", s);
        return -1;
    }
    *eq = '\0';
    char *key = trim(s), *val = trim(eq + 1);
    char *dot = strchr(key, '.');
    if (!dot) {
        seterr(err, errlen, "key must look like <sensor>.lo or <sensor>.hi: %s", key);
        return -1;
    }
    *dot = '\0';
    const char *name = trim(key), *bound = trim(dot + 1);

    int num = 0;
    for (int n = 1; n <= SENSOR_MAX; n++)
        if (strcasecmp(name, sensor_info(n)->id) == 0) num = n;
    if (!num) {
        seterr(err, errlen, "unknown sensor '%s'", name);
        return -1;
    }
    bool is_hi;
    if (strcasecmp(bound, "hi") == 0) is_hi = true;
    else if (strcasecmp(bound, "lo") == 0) is_hi = false;
    else {
        seterr(err, errlen, "bound must be 'lo' or 'hi', got '%s'", bound);
        return -1;
    }

    bool enabled = true;
    double v = 0;
    if (strcasecmp(val, "off") == 0) {
        enabled = false;
    } else {
        char *end;
        errno = 0;
        v = strtod(val, &end);
        if (end == val || *end != '\0' || errno) {
            seterr(err, errlen, "invalid number '%s'", val);
            return -1;
        }
    }
    threshold_t *t = &th[num];
    if (is_hi) {
        t->hi_en = enabled;
        t->hi = v;
    } else {
        t->lo_en = enabled;
        t->lo = v;
    }
    if (t->hi_en && t->lo_en && t->lo >= t->hi) {
        seterr(err, errlen, "%s: lower threshold must be below upper threshold", sensor_info(num)->id);
        return -1;
    }
    return 0;
}

static void commit(bmc_state_t *st, const threshold_t *scratch) {
    pthread_mutex_lock(&st->mu);
    for (int n = 1; n <= SENSOR_MAX; n++) {
        threshold_t *t = &st->th[n];
        /* Keep alarm state only where the limit itself is unchanged. */
        bool hi_same = t->hi_en == scratch[n].hi_en && (!t->hi_en || t->hi == scratch[n].hi);
        bool lo_same = t->lo_en == scratch[n].lo_en && (!t->lo_en || t->lo == scratch[n].lo);
        bool hi_alarm = hi_same && t->hi_alarm, lo_alarm = lo_same && t->lo_alarm;
        *t = scratch[n];
        t->hi_alarm = hi_alarm;
        t->lo_alarm = lo_alarm;
    }
    pthread_mutex_unlock(&st->mu);
}

int bmc_config_parse_line(bmc_state_t *st, const char *line, char *err, size_t errlen) {
    threshold_t scratch[SENSOR_MAX + 1];
    bmc_state_snapshot(st, &(sensor_snapshot_t){0}, scratch);
    if (parse_into(scratch, line, err, errlen) != 0) return -1;
    commit(st, scratch);
    return 0;
}

int bmc_config_load(bmc_state_t *st, const char *path, char *err, size_t errlen) {
    FILE *f = fopen(path, "r");
    if (!f) {
        if (err && errlen) snprintf(err, errlen, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    threshold_t scratch[SENSOR_MAX + 1];
    bmc_state_snapshot(st, &(sensor_snapshot_t){0}, scratch);

    char line[256], msg[128];
    int lineno = 0, rc = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        if (!strchr(line, '\n') && !feof(f)) { /* over-long line */
            if (err && errlen) snprintf(err, errlen, "%s:%d: line too long", path, lineno);
            rc = -1;
            break;
        }
        if (parse_into(scratch, line, msg, sizeof(msg)) != 0) {
            if (err && errlen) snprintf(err, errlen, "%s:%d: %s", path, lineno, msg);
            rc = -1;
            break;
        }
    }
    fclose(f);
    if (rc == 0) commit(st, scratch);
    return rc;
}
