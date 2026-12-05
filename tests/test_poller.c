#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <unistd.h>
#include <cmocka.h>

#include "minibmc/bmc_state.h"
#include "minibmc/sensors.h"

static void test_poller_populates_state_on_sim(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(7);
    bmc_state_t st;
    bmc_state_init(&st);
    sensor_poller_t *p = sensor_poller_start(bus, &st, 20);
    assert_non_null(p);
    usleep(300000);
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, NULL);
    assert_true(sn.seq >= 3);
    assert_true(sn.bme_ok && sn.ina_ok);
    assert_in_range((int)sn.value[SENSOR_TEMP], 20, 30);
    assert_in_range((int)sn.value[SENSOR_VBUS], 4, 5);
    sensor_poller_stop(p);
    bmc_state_destroy(&st);
    i2c_destroy(bus);
}

static void test_injected_overtemp_raises_sel_event(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(7);
    bmc_state_t st;
    bmc_state_init(&st);
    i2c_sim_force_bme(bus, 660000, 415148, 28500); /* far above the 60 degC limit */
    sensor_poller_t *p = sensor_poller_start(bus, &st, 20);
    usleep(200000);
    sensor_poller_stop(p);
    assert_true(bmc_sel_count(&st) >= 1);
    sel_entry_t e;
    assert_true(bmc_sel_get(&st, 0, &e));
    assert_int_equal(e.sensor, SENSOR_TEMP);
    assert_true(e.asserted && !e.lower);
    bmc_state_destroy(&st);
    i2c_destroy(bus);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_poller_populates_state_on_sim),
        cmocka_unit_test(test_injected_overtemp_raises_sel_event),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
