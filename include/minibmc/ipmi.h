/*
 * IPMI-style command layer.
 *
 * Not wire-compatible with real IPMI (no LAN/KCS framing, checksums or sessions);
 * it borrows the NetFn / command / completion-code model and a few standard
 * command numbers.
 *
 * Request  : [netfn][cmd][len][data...]
 * Response : [netfn|1][cmd][completion][len][data...]
 */
#ifndef MINIBMC_IPMI_H
#define MINIBMC_IPMI_H
#include <stddef.h>
#include <stdint.h>

#include "minibmc/bmc_state.h"

#define IPMI_NETFN_SENSOR 0x04
#define IPMI_NETFN_APP 0x06
#define IPMI_NETFN_STORAGE 0x0A

#define IPMI_CMD_GET_DEVICE_ID 0x01      /* APP */
#define IPMI_CMD_GET_SENSOR_READING 0x2D /* SENSOR */
#define IPMI_CMD_GET_SEL_INFO 0x40       /* STORAGE */
#define IPMI_CMD_GET_SEL_ENTRY 0x43      /* STORAGE (by index, not record id) */
#define IPMI_CMD_CLEAR_SEL 0x47          /* STORAGE */

#define IPMI_CC_OK 0x00
#define IPMI_CC_INVALID_CMD 0xC1
#define IPMI_CC_INVALID_LEN 0xC7
#define IPMI_CC_OUT_OF_RANGE 0xC9
#define IPMI_CC_NOT_PRESENT 0xCB
#define IPMI_CC_UNSPECIFIED 0xFF

#define IPMI_MAX_DATA 255

typedef struct {
    uint8_t netfn;
    uint8_t cmd;
    uint8_t cc; /* responses only */
    uint8_t len;
    uint8_t data[IPMI_MAX_DATA];
} ipmi_msg_t;

/* Pure request -> response handler (no I/O), so it is directly unit-testable. */
void ipmi_handle(bmc_state_t *st, const ipmi_msg_t *req, ipmi_msg_t *rsp);

/* Unix-socket server. */
typedef struct ipmi_server ipmi_server_t;
ipmi_server_t *ipmi_server_start(bmc_state_t *st, const char *sock_path);
void ipmi_server_stop(ipmi_server_t *srv);

#endif
