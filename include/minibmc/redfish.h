/* Redfish-compatible, read-only REST API (subset). */
#ifndef MINIBMC_REDFISH_H
#define MINIBMC_REDFISH_H
#include <stddef.h>
#include <stdint.h>

#include "minibmc/bmc_state.h"

/*
 * Route a request. Writes the JSON body to `out` (always NUL-terminated),
 * sets *status to the HTTP status and returns the body length.
 * Pure function (no I/O) so it is unit-testable.
 */
size_t redfish_route(bmc_state_t *st, const char *method, const char *path, char *out, size_t cap, int *status);

typedef struct redfish_server redfish_server_t;
redfish_server_t *redfish_server_start(bmc_state_t *st, const char *bind_addr, uint16_t port);
void redfish_server_stop(redfish_server_t *srv);

#endif
