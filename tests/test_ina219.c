#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <cmocka.h>

#include "minibmc/ina219.h"

static void test_init_ok_on_sim(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    ina219_t dev;
    assert_int_equal(ina219_init(&dev, bus, INA219_DEFAULT_ADDR), 0);
    i2c_destroy(bus);
}

static void test_init_fails_without_device(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    ina219_t dev;
    assert_int_not_equal(ina219_init(&dev, bus, 0x41), 0);
    i2c_destroy(bus);
}

static void test_known_voltage_current_power(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    ina219_t dev;
    ina219_reading_t r;
    assert_int_equal(ina219_init(&dev, bus, INA219_DEFAULT_ADDR), 0);
    i2c_sim_force_ina(bus, 5.0, 600.0);
    assert_int_equal(ina219_read(&dev, &r), 0);
    assert_true(r.bus_v > 4.99 && r.bus_v < 5.01);
    assert_true(r.current_ma > 599.0 && r.current_ma < 601.0);
    assert_true(r.power_mw > 2990.0 && r.power_mw < 3010.0); /* 5 V * 0.6 A = 3 W */
    i2c_destroy(bus);
}

static void test_negative_current(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    ina219_t dev;
    ina219_reading_t r;
    assert_int_equal(ina219_init(&dev, bus, INA219_DEFAULT_ADDR), 0);
    i2c_sim_force_ina(bus, 5.0, -250.0); /* current flowing the other way */
    assert_int_equal(ina219_read(&dev, &r), 0);
    assert_true(r.current_ma > -251.0 && r.current_ma < -249.0);
    i2c_destroy(bus);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_init_ok_on_sim),
        cmocka_unit_test(test_init_fails_without_device),
        cmocka_unit_test(test_known_voltage_current_power),
        cmocka_unit_test(test_negative_current),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
