#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <cmocka.h>

#include "minibmc/ipmi.h"

static bmc_state_t st;

static int setup(void **s) {
    (void)s;
    bmc_state_init(&st);
    return 0;
}
static int teardown(void **s) {
    (void)s;
    bmc_state_destroy(&st);
    return 0;
}

static sensor_snapshot_t snap(double temp, double vbus) {
    sensor_snapshot_t s;
    memset(&s, 0, sizeof(s));
    s.bme_ok = s.ina_ok = true;
    s.value[SENSOR_TEMP] = temp;
    s.value[SENSOR_VBUS] = vbus;
    s.value[SENSOR_CURRENT] = 600.0;
    s.ts_ms = 1000;
    return s;
}

static ipmi_msg_t call(uint8_t netfn, uint8_t cmd, const uint8_t *data, uint8_t len) {
    ipmi_msg_t req = {.netfn = netfn, .cmd = cmd, .len = len}, rsp;
    if (len) memcpy(req.data, data, len);
    ipmi_handle(&st, &req, &rsp);
    return rsp;
}

static int32_t le32s(const uint8_t *p) {
    return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static void test_device_id(void **s) {
    (void)s;
    ipmi_msg_t r = call(IPMI_NETFN_APP, IPMI_CMD_GET_DEVICE_ID, NULL, 0);
    assert_int_equal(r.cc, IPMI_CC_OK);
    assert_int_equal(r.len, 11);
    assert_int_equal(r.netfn, IPMI_NETFN_APP | 1);
    assert_int_equal(r.data[4], 0x02); /* IPMI 2.0 */
}

static void test_sensor_reading(void **s) {
    (void)s;
    sensor_snapshot_t sn = snap(25.5, 5.0);
    bmc_state_update(&st, &sn);
    uint8_t n = SENSOR_TEMP;
    ipmi_msg_t r = call(IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, &n, 1);
    assert_int_equal(r.cc, IPMI_CC_OK);
    assert_int_equal(le32s(r.data), 25500);
    assert_int_equal(r.data[4], 0); /* no alarm */
    assert_int_equal(r.data[5], 1); /* valid */
}

static void test_sensor_errors(void **s) {
    (void)s;
    uint8_t bad = 0, big = 99;
    assert_int_equal(call(IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, &bad, 1).cc, IPMI_CC_NOT_PRESENT);
    assert_int_equal(call(IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, &big, 1).cc, IPMI_CC_NOT_PRESENT);
    assert_int_equal(call(IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, NULL, 0).cc, IPMI_CC_INVALID_LEN);
}

static void test_invalid_command(void **s) {
    (void)s;
    assert_int_equal(call(IPMI_NETFN_APP, 0x7E, NULL, 0).cc, IPMI_CC_INVALID_CMD);
    assert_int_equal(call(0x2E, 0x01, NULL, 0).cc, IPMI_CC_INVALID_CMD);
}

static void test_sel_threshold_assert_and_deassert(void **s) {
    (void)s;
    bmc_sel_clear(&st);
    sensor_snapshot_t hot = snap(70.0, 5.0), ok = snap(30.0, 5.0);
    bmc_state_update(&st, &hot);
    bmc_state_update(&st, &hot); /* still hot: no duplicate event */
    ipmi_msg_t info = call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_INFO, NULL, 0);
    assert_int_equal(info.data[0], 1);

    uint8_t idx[2] = {0, 0};
    ipmi_msg_t e = call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_ENTRY, idx, 2);
    assert_int_equal(e.cc, IPMI_CC_OK);
    assert_int_equal(e.data[12], SENSOR_TEMP);
    assert_int_equal(e.data[13], 1); /* asserted, upper */
    assert_int_equal(le32s(&e.data[14]), 70000);
    assert_int_equal(le32s(&e.data[18]), 60000);

    bmc_state_update(&st, &ok);
    assert_int_equal(call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_INFO, NULL, 0).data[0], 2);
    idx[0] = 1;
    e = call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_ENTRY, idx, 2);
    assert_int_equal(e.data[13], 0); /* deasserted */

    idx[0] = 9;
    assert_int_equal(call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_ENTRY, idx, 2).cc, IPMI_CC_OUT_OF_RANGE);
}

static void test_lower_threshold_and_alarm_flag(void **s) {
    (void)s;
    bmc_sel_clear(&st);
    sensor_snapshot_t brownout = snap(25.0, 4.2);
    bmc_state_update(&st, &brownout);
    uint8_t n = SENSOR_VBUS;
    ipmi_msg_t r = call(IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, &n, 1);
    assert_int_equal(r.data[4], 2); /* lower alarm */
    uint8_t idx[2] = {0, 0};
    ipmi_msg_t e = call(IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_ENTRY, idx, 2);
    assert_int_equal(e.data[13], 3); /* asserted + lower */
}

static void test_clear_sel(void **s) {
    (void)s;
    sensor_snapshot_t hot = snap(80.0, 5.0), ok = snap(25.0, 5.0);
    bmc_state_update(&st, &hot);
    assert_true(bmc_sel_count(&st) > 0);
    assert_int_equal(call(IPMI_NETFN_STORAGE, IPMI_CMD_CLEAR_SEL, NULL, 0).cc, IPMI_CC_OK);
    assert_int_equal(bmc_sel_count(&st), 0);
    bmc_state_update(&st, &ok);
}

static void test_invalid_sensor_not_evaluated(void **s) {
    (void)s;
    bmc_sel_clear(&st);
    sensor_snapshot_t bad = snap(99.0, 5.0);
    bad.bme_ok = false; /* sensor offline: stale 99 degC must not raise an event */
    bmc_state_update(&st, &bad);
    assert_int_equal(bmc_sel_count(&st), 0);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup_teardown(test_device_id, setup, teardown),
        cmocka_unit_test_setup_teardown(test_sensor_reading, setup, teardown),
        cmocka_unit_test_setup_teardown(test_sensor_errors, setup, teardown),
        cmocka_unit_test_setup_teardown(test_invalid_command, setup, teardown),
        cmocka_unit_test_setup_teardown(test_sel_threshold_assert_and_deassert, setup, teardown),
        cmocka_unit_test_setup_teardown(test_lower_threshold_and_alarm_flag, setup, teardown),
        cmocka_unit_test_setup_teardown(test_clear_sel, setup, teardown),
        cmocka_unit_test_setup_teardown(test_invalid_sensor_not_evaluated, setup, teardown),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
