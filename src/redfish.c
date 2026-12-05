#include "minibmc/redfish.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char *p;
    size_t cap, len;
} buf_t;

static void app(buf_t *b, const char *fmt, ...) {
    if (b->len + 1 >= b->cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b->p + b->len, b->cap - b->len, fmt, ap);
    va_end(ap);
    if (n > 0) {
        b->len += (size_t)n;
        if (b->len >= b->cap) b->len = b->cap - 1; /* truncated */
    }
}

static const char *health(const sensor_snapshot_t *s, const threshold_t *th, int n) {
    if (!sensor_valid(s, n)) return NULL;
    return (th[n].hi_alarm || th[n].lo_alarm) ? "Critical" : "OK";
}

static void status_obj(buf_t *b, const sensor_snapshot_t *s, const threshold_t *th, int n) {
    const char *h = health(s, th, n);
    if (h) app(b, "\"Status\":{\"State\":\"Enabled\",\"Health\":\"%s\"}", h);
    else app(b, "\"Status\":{\"State\":\"UnavailableOffline\"}");
}

static void thresholds(buf_t *b, const threshold_t *t, double scale) {
    if (t->hi_en) app(b, ",\"UpperThresholdCritical\":%.3f", t->hi * scale);
    if (t->lo_en) app(b, ",\"LowerThresholdCritical\":%.3f", t->lo * scale);
}

static const char *overall_health(const sensor_snapshot_t *s, const threshold_t *th) {
    bool any_valid = false;
    for (int n = 1; n <= SENSOR_MAX; n++) {
        if (!sensor_valid(s, n)) continue;
        any_valid = true;
        if (th[n].hi_alarm || th[n].lo_alarm) return "Critical";
    }
    return any_valid ? "OK" : "Warning";
}

static void odata(buf_t *b, const char *id, const char *type, const char *name) {
    app(b, "\"@odata.id\":\"%s\",\"@odata.type\":\"%s\",\"Name\":\"%s\"", id, type, name);
}

#define SEL_ENTRIES "/redfish/v1/Managers/1/LogServices/SEL/Entries"

static void iso8601(char *out, size_t n, uint64_t wall_ms) {
    time_t t = (time_t)(wall_ms / 1000u);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

static void entry_json(buf_t *b, const sel_entry_t *e) {
    const sensor_info_t *si = sensor_info(e->sensor);
    char created[32];
    iso8601(created, sizeof(created), e->wall_ms);
    app(b, "{\"@odata.id\":\"" SEL_ENTRIES "/%u\",\"@odata.type\":\"#LogEntry.v1_4_0.LogEntry\","
           "\"Id\":\"%u\",\"Name\":\"System Event Log Entry\",\"EntryType\":\"SEL\","
           "\"EntryCode\":\"%s\",\"SensorType\":\"%s\",\"SensorNumber\":%d,\"Severity\":\"%s\","
           "\"Created\":\"%s\","
           "\"Message\":\"%s %s critical threshold %s: reading %.3f %s, limit %.3f %s\"}",
        e->id, e->id, e->asserted ? "Assert" : "Deassert", si->redfish_type, e->sensor,
        e->asserted ? "Critical" : "OK", created, si->name, e->lower ? "lower" : "upper",
        e->asserted ? "asserted" : "deasserted", e->value, si->unit, e->threshold, si->unit);
}

static void error_body(buf_t *b, const char *code, const char *msg) {
    app(b, "{\"error\":{\"code\":\"Base.1.0.%s\",\"message\":\"%s\"}}", code, msg);
}

size_t redfish_route(bmc_state_t *st, const char *method, const char *path_in, char *out, size_t cap, int *status) {
    buf_t b = {out, cap, 0};
    if (cap) out[0] = '\0';
    *status = 200;

    if (strcmp(method, "GET") != 0) {
        *status = 405;
        error_body(&b, "GeneralError", "Only GET is supported");
        return b.len;
    }

    /* Normalise: drop query string and trailing slash. */
    char path[256];
    strncpy(path, path_in, sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    char *q = strchr(path, '?');
    if (q) *q = '\0';
    size_t pl = strlen(path);
    while (pl > 1 && path[pl - 1] == '/') path[--pl] = '\0';

    sensor_snapshot_t snap;
    threshold_t th[SENSOR_MAX + 1];
    bmc_state_snapshot(st, &snap, th);

    if (strcmp(path, "/redfish") == 0) {
        app(&b, "{\"v1\":\"/redfish/v1/\"}");
    } else if (strcmp(path, "/redfish/v1") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/", "#ServiceRoot.v1_5_0.ServiceRoot", "Mini BMC Root Service");
        app(&b, ",\"Id\":\"RootService\",\"RedfishVersion\":\"1.6.0\","
                "\"Systems\":{\"@odata.id\":\"/redfish/v1/Systems\"},"
                "\"Chassis\":{\"@odata.id\":\"/redfish/v1/Chassis\"},"
                "\"Managers\":{\"@odata.id\":\"/redfish/v1/Managers\"}}");
    } else if (strcmp(path, "/redfish/v1/Systems") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Systems", "#ComputerSystemCollection.ComputerSystemCollection", "Computer System Collection");
        app(&b, ",\"Members@odata.count\":1,\"Members\":[{\"@odata.id\":\"/redfish/v1/Systems/1\"}]}");
    } else if (strcmp(path, "/redfish/v1/Systems/1") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Systems/1", "#ComputerSystem.v1_5_0.ComputerSystem", "Raspberry Pi 4");
        app(&b, ",\"Id\":\"1\",\"SystemType\":\"Physical\",\"PowerState\":\"On\","
                "\"Status\":{\"State\":\"Enabled\",\"Health\":\"%s\"},"
                "\"Links\":{\"Chassis\":[{\"@odata.id\":\"/redfish/v1/Chassis/1\"}],"
                "\"ManagedBy\":[{\"@odata.id\":\"/redfish/v1/Managers/1\"}]}}",
            overall_health(&snap, th));
    } else if (strcmp(path, "/redfish/v1/Chassis") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Chassis", "#ChassisCollection.ChassisCollection", "Chassis Collection");
        app(&b, ",\"Members@odata.count\":1,\"Members\":[{\"@odata.id\":\"/redfish/v1/Chassis/1\"}]}");
    } else if (strcmp(path, "/redfish/v1/Chassis/1") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Chassis/1", "#Chassis.v1_8_0.Chassis", "Mini BMC Chassis");
        app(&b, ",\"Id\":\"1\",\"ChassisType\":\"Module\","
                "\"Status\":{\"State\":\"Enabled\",\"Health\":\"%s\"},"
                "\"Thermal\":{\"@odata.id\":\"/redfish/v1/Chassis/1/Thermal\"},"
                "\"Power\":{\"@odata.id\":\"/redfish/v1/Chassis/1/Power\"},"
                "\"Sensors\":{\"@odata.id\":\"/redfish/v1/Chassis/1/Sensors\"}}",
            overall_health(&snap, th));
    } else if (strcmp(path, "/redfish/v1/Chassis/1/Thermal") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Chassis/1/Thermal", "#Thermal.v1_7_1.Thermal", "Thermal");
        app(&b, ",\"Id\":\"Thermal\",\"Temperatures\":[{"
                "\"@odata.id\":\"/redfish/v1/Chassis/1/Thermal#/Temperatures/0\","
                "\"MemberId\":\"0\",\"Name\":\"Ambient Temperature\",\"SensorNumber\":%d,",
            SENSOR_TEMP);
        if (snap.bme_ok) app(&b, "\"ReadingCelsius\":%.2f,", snap.value[SENSOR_TEMP]);
        status_obj(&b, &snap, th, SENSOR_TEMP);
        thresholds(&b, &th[SENSOR_TEMP], 1.0);
        app(&b, "}]}");
    } else if (strcmp(path, "/redfish/v1/Chassis/1/Power") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Chassis/1/Power", "#Power.v1_6_0.Power", "Power");
        app(&b, ",\"Id\":\"Power\",\"Voltages\":[{"
                "\"@odata.id\":\"/redfish/v1/Chassis/1/Power#/Voltages/0\","
                "\"MemberId\":\"0\",\"Name\":\"Supply Voltage\",\"SensorNumber\":%d,",
            SENSOR_VBUS);
        if (snap.ina_ok) app(&b, "\"ReadingVolts\":%.3f,", snap.value[SENSOR_VBUS]);
        status_obj(&b, &snap, th, SENSOR_VBUS);
        thresholds(&b, &th[SENSOR_VBUS], 1.0);
        app(&b, "}],\"PowerControl\":[{"
                "\"@odata.id\":\"/redfish/v1/Chassis/1/Power#/PowerControl/0\","
                "\"MemberId\":\"0\",\"Name\":\"System Power Control\",");
        if (snap.ina_ok) app(&b, "\"PowerConsumedWatts\":%.3f,", snap.value[SENSOR_POWER] / 1000.0);
        status_obj(&b, &snap, th, SENSOR_POWER);
        app(&b, "}]}");
    } else if (strcmp(path, "/redfish/v1/Chassis/1/Sensors") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Chassis/1/Sensors", "#SensorCollection.SensorCollection", "Sensor Collection");
        app(&b, ",\"Members@odata.count\":%d,\"Members\":[", SENSOR_MAX);
        for (int n = 1; n <= SENSOR_MAX; n++)
            app(&b, "%s{\"@odata.id\":\"/redfish/v1/Chassis/1/Sensors/%s\"}", n > 1 ? "," : "", sensor_info(n)->id);
        app(&b, "]}");
    } else if (strncmp(path, "/redfish/v1/Chassis/1/Sensors/", 30) == 0) {
        const char *id = path + 30;
        int found = 0;
        for (int n = 1; n <= SENSOR_MAX; n++) {
            const sensor_info_t *si = sensor_info(n);
            if (strcmp(id, si->id) != 0) continue;
            found = n;
            app(&b, "{\"@odata.id\":\"/redfish/v1/Chassis/1/Sensors/%s\",\"@odata.type\":\"#Sensor.v1_2_0.Sensor\","
                    "\"Id\":\"%s\",\"Name\":\"%s\",\"ReadingType\":\"%s\",\"ReadingUnits\":\"%s\",",
                si->id, si->id, si->name, si->redfish_type, si->redfish_unit);
            if (sensor_valid(&snap, n)) app(&b, "\"Reading\":%.4f,", snap.value[n] * si->redfish_scale);
            status_obj(&b, &snap, th, n);
            thresholds(&b, &th[n], si->redfish_scale);
            app(&b, "}");
            break;
        }
        if (!found) {
            *status = 404;
            b.len = 0;
            out[0] = '\0';
            error_body(&b, "ResourceMissingAtURI", "The requested sensor does not exist");
        }
    } else if (strcmp(path, "/redfish/v1/Managers") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Managers", "#ManagerCollection.ManagerCollection", "Manager Collection");
        app(&b, ",\"Members@odata.count\":1,\"Members\":[{\"@odata.id\":\"/redfish/v1/Managers/1\"}]}");
    } else if (strcmp(path, "/redfish/v1/Managers/1") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Managers/1", "#Manager.v1_3_0.Manager", "Mini BMC");
        app(&b, ",\"Id\":\"1\",\"ManagerType\":\"BMC\",\"FirmwareVersion\":\"1.0.0\","
                "\"Status\":{\"State\":\"Enabled\",\"Health\":\"%s\"},"
                "\"LogServices\":{\"@odata.id\":\"/redfish/v1/Managers/1/LogServices\"}}",
            overall_health(&snap, th));
    } else if (strcmp(path, "/redfish/v1/Managers/1/LogServices") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Managers/1/LogServices", "#LogServiceCollection.LogServiceCollection",
              "Log Service Collection");
        app(&b, ",\"Members@odata.count\":1,\"Members\":[{\"@odata.id\":\"/redfish/v1/Managers/1/LogServices/SEL\"}]}");
    } else if (strcmp(path, "/redfish/v1/Managers/1/LogServices/SEL") == 0) {
        app(&b, "{");
        odata(&b, "/redfish/v1/Managers/1/LogServices/SEL", "#LogService.v1_1_0.LogService", "System Event Log");
        app(&b, ",\"Id\":\"SEL\",\"LogEntryType\":\"SEL\",\"MaxNumberOfRecords\":%d,"
                "\"OverWritePolicy\":\"WrapsWhenFull\",\"ServiceEnabled\":true,"
                "\"Entries\":{\"@odata.id\":\"" SEL_ENTRIES "\"}}",
            SEL_MAX);
    } else if (strcmp(path, SEL_ENTRIES) == 0) {
        size_t count = bmc_sel_count(st);
        app(&b, "{");
        odata(&b, SEL_ENTRIES, "#LogEntryCollection.LogEntryCollection", "System Event Log Entries");
        app(&b, ",\"Members@odata.count\":%zu,\"Members\":[", count);
        for (size_t i = 0; i < count; i++) {
            sel_entry_t e;
            if (!bmc_sel_get(st, i, &e)) break;
            app(&b, "%s{\"@odata.id\":\"" SEL_ENTRIES "/%u\"}", i ? "," : "", e.id);
        }
        app(&b, "]}");
    } else if (strncmp(path, SEL_ENTRIES "/", sizeof(SEL_ENTRIES)) == 0) {
        const char *tail = path + sizeof(SEL_ENTRIES);
        char *end;
        unsigned long id = strtoul(tail, &end, 10);
        bool found = false;
        if (*tail && !*end) {
            size_t count = bmc_sel_count(st);
            for (size_t i = 0; i < count && !found; i++) {
                sel_entry_t e;
                if (bmc_sel_get(st, i, &e) && e.id == id) {
                    entry_json(&b, &e);
                    found = true;
                }
            }
        }
        if (!found) {
            *status = 404;
            error_body(&b, "ResourceMissingAtURI", "The requested log entry does not exist");
        }
    } else {
        *status = 404;
        error_body(&b, "ResourceMissingAtURI", "The requested resource does not exist");
    }
    return b.len;
}
