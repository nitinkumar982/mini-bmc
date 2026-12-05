#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <cmocka.h>

#include "minibmc/redfish.h"

static bmc_state_t st;
static char body[16384];
static int status;

static int setup(void **s) {
    (void)s;
    bmc_state_init(&st);
    sensor_snapshot_t sn;
    memset(&sn, 0, sizeof(sn));
    sn.bme_ok = sn.ina_ok = true;
    sn.value[SENSOR_TEMP] = 25.5;
    sn.value[SENSOR_PRESSURE] = 100653.0;
    sn.value[SENSOR_HUMIDITY] = 45.0;
    sn.value[SENSOR_VBUS] = 5.02;
    sn.value[SENSOR_CURRENT] = 600.0;
    sn.value[SENSOR_POWER] = 3012.0;
    bmc_state_update(&st, &sn);
    return 0;
}
static int teardown(void **s) {
    (void)s;
    bmc_state_destroy(&st);
    return 0;
}

static size_t get(const char *path) { return redfish_route(&st, "GET", path, body, sizeof(body), &status); }

static void test_service_root(void **s) {
    (void)s;
    size_t n = get("/redfish/v1/");
    assert_int_equal(status, 200);
    assert_int_equal(n, strlen(body));
    assert_non_null(strstr(body, "\"#ServiceRoot.v1_5_0.ServiceRoot\""));
    assert_non_null(strstr(body, "\"/redfish/v1/Chassis\""));
}

static void test_trailing_slash_and_query_ignored(void **s) {
    (void)s;
    get("/redfish/v1/Chassis/1/?$select=Id");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"ChassisType\""));
}

static void test_thermal(void **s) {
    (void)s;
    get("/redfish/v1/Chassis/1/Thermal");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"ReadingCelsius\":25.50"));
    assert_non_null(strstr(body, "\"UpperThresholdCritical\":60.000"));
    assert_non_null(strstr(body, "\"Health\":\"OK\""));
}

static void test_power(void **s) {
    (void)s;
    get("/redfish/v1/Chassis/1/Power");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"ReadingVolts\":5.020"));
    assert_non_null(strstr(body, "\"PowerConsumedWatts\":3.012"));
}

static void test_sensor_unit_conversion(void **s) {
    (void)s;
    get("/redfish/v1/Chassis/1/Sensors/Current");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"ReadingUnits\":\"A\""));
    assert_non_null(strstr(body, "\"Reading\":0.6000")); /* 600 mA -> 0.6 A */
}

static void test_sensor_collection(void **s) {
    (void)s;
    get("/redfish/v1/Chassis/1/Sensors");
    assert_non_null(strstr(body, "\"Members@odata.count\":6"));
    assert_non_null(strstr(body, "/Sensors/Humidity"));
}

static void test_critical_health_when_alarmed(void **s) {
    (void)s;
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, NULL);
    sn.value[SENSOR_TEMP] = 75.0;
    bmc_state_update(&st, &sn);
    get("/redfish/v1/Systems/1");
    assert_non_null(strstr(body, "\"Health\":\"Critical\""));
}

static void test_offline_sensor(void **s) {
    (void)s;
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, NULL);
    sn.bme_ok = false;
    bmc_state_update(&st, &sn);
    get("/redfish/v1/Chassis/1/Thermal");
    assert_non_null(strstr(body, "UnavailableOffline"));
    assert_null(strstr(body, "ReadingCelsius")); /* never report a stale value as live */
}

static void test_not_found(void **s) {
    (void)s;
    get("/redfish/v1/Nope");
    assert_int_equal(status, 404);
    assert_non_null(strstr(body, "ResourceMissingAtURI"));
    get("/redfish/v1/Chassis/1/Sensors/Bogus");
    assert_int_equal(status, 404);
    assert_true(body[0] == '{' && strstr(body, "\"error\"") != NULL);
}

static void test_method_not_allowed(void **s) {
    (void)s;
    redfish_route(&st, "POST", "/redfish/v1/", body, sizeof(body), &status);
    assert_int_equal(status, 405);
}

static void test_log_service_tree(void **s) {
    (void)s;
    get("/redfish/v1/Managers/1");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"ManagerType\":\"BMC\""));
    get("/redfish/v1/Managers/1/LogServices/SEL");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"LogEntryType\":\"SEL\""));
    get("/redfish/v1/Managers/1/LogServices/SEL/Entries");
    assert_non_null(strstr(body, "\"Members@odata.count\":0"));
}

static void test_log_entries_after_threshold_crossing(void **s) {
    (void)s;
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, NULL);
    sn.value[SENSOR_TEMP] = 75.0;
    sn.wall_ms = 1700000000000ull; /* 2023-11-14T22:13:20Z */
    bmc_state_update(&st, &sn);

    get("/redfish/v1/Managers/1/LogServices/SEL/Entries");
    assert_non_null(strstr(body, "\"Members@odata.count\":1"));
    assert_non_null(strstr(body, "/SEL/Entries/1\""));

    get("/redfish/v1/Managers/1/LogServices/SEL/Entries/1");
    assert_int_equal(status, 200);
    assert_non_null(strstr(body, "\"Severity\":\"Critical\""));
    assert_non_null(strstr(body, "\"EntryCode\":\"Assert\""));
    assert_non_null(strstr(body, "\"Created\":\"2023-11-14T22:13:20Z\""));
    assert_non_null(strstr(body, "upper critical threshold asserted: reading 75.000 degC, limit 60.000 degC"));
}

static void test_log_entry_not_found(void **s) {
    (void)s;
    get("/redfish/v1/Managers/1/LogServices/SEL/Entries/42");
    assert_int_equal(status, 404);
    get("/redfish/v1/Managers/1/LogServices/SEL/Entries/abc");
    assert_int_equal(status, 404);
    get("/redfish/v1/Managers/1/LogServices/SEL/Entries/");
    assert_int_equal(status, 200); /* trailing slash normalised to the collection */
}

static void test_full_sel_fits_in_response_buffer(void **s) {
    (void)s;
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, NULL);
    for (int i = 0; i < SEL_MAX + 20; i++) { /* flap the threshold to fill (and wrap) the ring */
        sn.value[SENSOR_TEMP] = (i % 2) ? 30.0 : 75.0;
        bmc_state_update(&st, &sn);
    }
    get("/redfish/v1/Managers/1/LogServices/SEL/Entries");
    assert_int_equal(status, 200);
    size_t n = strlen(body);
    assert_true(n > 0 && body[n - 1] == '}' && body[n - 2] == ']'); /* complete, not truncated */
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup_teardown(test_service_root, setup, teardown),
        cmocka_unit_test_setup_teardown(test_trailing_slash_and_query_ignored, setup, teardown),
        cmocka_unit_test_setup_teardown(test_thermal, setup, teardown),
        cmocka_unit_test_setup_teardown(test_power, setup, teardown),
        cmocka_unit_test_setup_teardown(test_sensor_unit_conversion, setup, teardown),
        cmocka_unit_test_setup_teardown(test_sensor_collection, setup, teardown),
        cmocka_unit_test_setup_teardown(test_critical_health_when_alarmed, setup, teardown),
        cmocka_unit_test_setup_teardown(test_offline_sensor, setup, teardown),
        cmocka_unit_test_setup_teardown(test_not_found, setup, teardown),
        cmocka_unit_test_setup_teardown(test_method_not_allowed, setup, teardown),
        cmocka_unit_test_setup_teardown(test_log_service_tree, setup, teardown),
        cmocka_unit_test_setup_teardown(test_log_entries_after_threshold_crossing, setup, teardown),
        cmocka_unit_test_setup_teardown(test_log_entry_not_found, setup, teardown),
        cmocka_unit_test_setup_teardown(test_full_sel_fits_in_response_buffer, setup, teardown),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
