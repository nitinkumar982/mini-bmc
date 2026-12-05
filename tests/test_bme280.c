#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <cmocka.h>

#include "minibmc/bme280.h"

/* Calibration + vectors from the Bosch BME280 datasheet (section 4.2.3 / appendix). */
static const bme280_calib_t DS_CAL = {.T1 = 27504, .T2 = 26435, .T3 = -1000,
                                      .P1 = 36477, .P2 = -10685, .P3 = 3024, .P4 = 2855, .P5 = 140,
                                      .P6 = -7, .P7 = 15500, .P8 = -14600, .P9 = 6000};

static void test_temperature_datasheet_vector(void **s) {
    (void)s;
    int32_t t_fine;
    assert_int_equal(bme280_compensate_temp(&DS_CAL, 519888, &t_fine), 2508); /* 25.08 degC */
}

static void test_pressure_datasheet_vector(void **s) {
    (void)s;
    int32_t t_fine;
    bme280_compensate_temp(&DS_CAL, 519888, &t_fine);
    /* Datasheet quotes 100653.27 Pa (= 25767237 in Q24.8); allow 8 LSB (0.03 Pa) for integer rounding. */
    int32_t p = (int32_t)bme280_compensate_pressure(&DS_CAL, 415148, t_fine);
    assert_in_range(p, 25767237 - 8, 25767237 + 8);
}

static void test_pressure_zero_divisor_guard(void **s) {
    (void)s;
    bme280_calib_t c = DS_CAL;
    c.P1 = 0; /* would divide by zero */
    assert_int_equal(bme280_compensate_pressure(&c, 415148, 128000), 0);
}

static void test_init_and_read_on_sim(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    bme280_t dev;
    bme280_reading_t r;
    assert_int_equal(bme280_init(&dev, bus, BME280_DEFAULT_ADDR), 0);
    /* calibration read back through the register map must match what was loaded */
    assert_int_equal(dev.cal.T1, 27504);
    assert_int_equal(dev.cal.T3, -1000);
    assert_int_equal(dev.cal.P9, 6000);
    assert_int_equal(bme280_read(&dev, &r), 0);
    assert_in_range((int)r.temp_c, 20, 30);
    assert_in_range((int)r.pressure_pa, 99000, 102000);
    assert_in_range((int)r.humidity_pct, 20, 80);
    i2c_destroy(bus);
}

static void test_init_fails_without_device(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    bme280_t dev;
    assert_int_not_equal(bme280_init(&dev, bus, 0x77), 0); /* nothing at 0x77 */
    i2c_destroy(bus);
}

static void test_forced_value_is_reported(void **s) {
    (void)s;
    i2c_bus_t *bus = i2c_sim_create(1);
    bme280_t dev;
    bme280_reading_t r;
    assert_int_equal(bme280_init(&dev, bus, BME280_DEFAULT_ADDR), 0);
    i2c_sim_force_bme(bus, 519888, 415148, 28500);
    assert_int_equal(bme280_read(&dev, &r), 0);
    assert_true(r.temp_c > 25.07 && r.temp_c < 25.09);
    assert_true(r.pressure_pa > 100653.0 && r.pressure_pa < 100654.0);
    i2c_destroy(bus);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_temperature_datasheet_vector),
        cmocka_unit_test(test_pressure_datasheet_vector),
        cmocka_unit_test(test_pressure_zero_divisor_guard),
        cmocka_unit_test(test_init_and_read_on_sim),
        cmocka_unit_test(test_init_fails_without_device),
        cmocka_unit_test(test_forced_value_is_reported),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
