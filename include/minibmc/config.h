/*
 * Threshold configuration.
 *
 * Plain text, one setting per line:
 *     <sensor>.<lo|hi> = <number | off>      e.g.  temperature.hi = 55
 * '#' starts a comment. Sensor names are the Redfish ids, case-insensitive:
 * temperature, pressure, humidity, busvoltage, current, power.
 * Units are the native ones: degC, Pa, %RH, V, mA, mW.
 */
#ifndef MINIBMC_CONFIG_H
#define MINIBMC_CONFIG_H
#include <stddef.h>

#include "minibmc/bmc_state.h"

/* Apply one line. Returns 0, or -1 with a message in err. Blank/comment lines are accepted. */
int bmc_config_parse_line(bmc_state_t *st, const char *line, char *err, size_t errlen);
/* Load a file. All-or-nothing: on error no setting from the file is applied. */
int bmc_config_load(bmc_state_t *st, const char *path, char *err, size_t errlen);

#endif
