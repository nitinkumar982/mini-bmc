#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

#include "minibmc/config.h"

static bmc_state_t st;
static char err[160];

static int setup(void **s) {
    (void)s;
    bmc_state_init(&st);
    err[0] = '\0';
    return 0;
}
static int teardown(void **s) {
    (void)s;
    bmc_state_destroy(&st);
    return 0;
}

static threshold_t th(int n) {
    threshold_t t[SENSOR_MAX + 1];
    sensor_snapshot_t sn;
    bmc_state_snapshot(&st, &sn, t);
    return t[n];
}

static void test_defaults(void **s) {
    (void)s;
    assert_true(th(SENSOR_TEMP).hi_en && th(SENSOR_TEMP).hi == 60.0);
    assert_true(th(SENSOR_VBUS).lo_en && th(SENSOR_VBUS).lo == 4.5);
    assert_false(th(SENSOR_HUMIDITY).hi_en);
}

static void test_set_and_disable(void **s) {
    (void)s;
    assert_int_equal(bmc_config_parse_line(&st, "temperature.hi = 55.5   # tighter", err, sizeof(err)), 0);
    assert_true(th(SENSOR_TEMP).hi == 55.5);
    assert_int_equal(bmc_config_parse_line(&st, "Humidity.HI=85", err, sizeof(err)), 0); /* case-insensitive */
    assert_true(th(SENSOR_HUMIDITY).hi_en && th(SENSOR_HUMIDITY).hi == 85.0);
    assert_int_equal(bmc_config_parse_line(&st, "temperature.hi = off", err, sizeof(err)), 0);
    assert_false(th(SENSOR_TEMP).hi_en);
}

static void test_blank_and_comment_lines(void **s) {
    (void)s;
    assert_int_equal(bmc_config_parse_line(&st, "", err, sizeof(err)), 0);
    assert_int_equal(bmc_config_parse_line(&st, "   # just a comment", err, sizeof(err)), 0);
}

static void test_rejects_bad_input(void **s) {
    (void)s;
    assert_int_not_equal(bmc_config_parse_line(&st, "bogus.hi = 1", err, sizeof(err)), 0);
    assert_non_null(strstr(err, "unknown sensor"));
    assert_int_not_equal(bmc_config_parse_line(&st, "temperature.mid = 1", err, sizeof(err)), 0);
    assert_int_not_equal(bmc_config_parse_line(&st, "temperature.hi = hot", err, sizeof(err)), 0);
    assert_int_not_equal(bmc_config_parse_line(&st, "temperature.hi 60", err, sizeof(err)), 0);
    assert_int_not_equal(bmc_config_parse_line(&st, "temperature = 60", err, sizeof(err)), 0);
    assert_true(th(SENSOR_TEMP).hi == 60.0); /* nothing applied */
}

static void test_rejects_inverted_range(void **s) {
    (void)s;
    assert_int_not_equal(bmc_config_parse_line(&st, "busvoltage.lo = 6.0", err, sizeof(err)), 0); /* hi is 5.5 */
    assert_non_null(strstr(err, "lower threshold must be below"));
    assert_true(th(SENSOR_VBUS).lo == 4.5);
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert_non_null(f);
    fputs(text, f);
    fclose(f);
}

static void test_load_file(void **s) {
    (void)s;
    char path[] = "/tmp/minibmc-test-XXXXXX";
    int fd = mkstemp(path);
    assert_true(fd >= 0);
    close(fd);
    write_file(path, "# comment\ntemperature.hi = 50\nhumidity.lo = 10\nhumidity.hi = 90\n");
    assert_int_equal(bmc_config_load(&st, path, err, sizeof(err)), 0);
    assert_true(th(SENSOR_TEMP).hi == 50.0);
    assert_true(th(SENSOR_HUMIDITY).lo == 10.0 && th(SENSOR_HUMIDITY).hi == 90.0);
    unlink(path);
}

static void test_load_is_all_or_nothing_and_reports_line(void **s) {
    (void)s;
    char path[] = "/tmp/minibmc-test-XXXXXX";
    int fd = mkstemp(path);
    assert_true(fd >= 0);
    close(fd);
    write_file(path, "temperature.hi = 50\ncurrent.hi = lots\n");
    assert_int_not_equal(bmc_config_load(&st, path, err, sizeof(err)), 0);
    assert_non_null(strstr(err, ":2:")); /* line number reported */
    assert_true(th(SENSOR_TEMP).hi == 60.0); /* line 1 was not applied */
    unlink(path);
}

static void test_missing_file(void **s) {
    (void)s;
    assert_int_not_equal(bmc_config_load(&st, "/nonexistent/minibmc.conf", err, sizeof(err)), 0);
    assert_non_null(strstr(err, "cannot open"));
}

static void test_new_limit_takes_effect_and_logs_event(void **s) {
    (void)s;
    sensor_snapshot_t sn;
    memset(&sn, 0, sizeof(sn));
    sn.bme_ok = sn.ina_ok = true;
    sn.value[SENSOR_TEMP] = 25.0;
    sn.value[SENSOR_VBUS] = 5.0;
    bmc_state_update(&st, &sn);
    assert_int_equal(bmc_sel_count(&st), 0);
    assert_int_equal(bmc_config_parse_line(&st, "temperature.hi = 20", err, sizeof(err)), 0);
    bmc_state_update(&st, &sn);
    assert_int_equal(bmc_sel_count(&st), 1);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup_teardown(test_defaults, setup, teardown),
        cmocka_unit_test_setup_teardown(test_set_and_disable, setup, teardown),
        cmocka_unit_test_setup_teardown(test_blank_and_comment_lines, setup, teardown),
        cmocka_unit_test_setup_teardown(test_rejects_bad_input, setup, teardown),
        cmocka_unit_test_setup_teardown(test_rejects_inverted_range, setup, teardown),
        cmocka_unit_test_setup_teardown(test_load_file, setup, teardown),
        cmocka_unit_test_setup_teardown(test_load_is_all_or_nothing_and_reports_line, setup, teardown),
        cmocka_unit_test_setup_teardown(test_missing_file, setup, teardown),
        cmocka_unit_test_setup_teardown(test_new_limit_takes_effect_and_logs_event, setup, teardown),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
