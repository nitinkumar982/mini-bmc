#include "minibmc/ipmi.h"

#include <math.h>
#include <string.h>

static void put_le32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static void put_le64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static int32_t to_milli(double v) { return (int32_t)lround(v * 1000.0); }

static void cmd_device_id(ipmi_msg_t *rsp) {
    static const uint8_t id[11] = {
        0x20,             /* device id */
        0x01,             /* device revision */
        0x01, 0x00,       /* firmware 1.00 (BCD) */
        0x02,             /* IPMI version 2.0 */
        0x00,             /* additional device support */
        0x00, 0x00, 0x00, /* manufacturer id (unassigned) */
        0x00, 0x01,       /* product id */
    };
    memcpy(rsp->data, id, sizeof(id));
    rsp->len = sizeof(id);
}

static void cmd_sensor_reading(bmc_state_t *st, const ipmi_msg_t *req, ipmi_msg_t *rsp) {
    if (req->len != 1) {
        rsp->cc = IPMI_CC_INVALID_LEN;
        return;
    }
    int num = req->data[0];
    if (!sensor_info(num)) {
        rsp->cc = IPMI_CC_NOT_PRESENT;
        return;
    }
    sensor_snapshot_t snap;
    threshold_t th[SENSOR_MAX + 1];
    bmc_state_snapshot(st, &snap, th);
    /* data: [value milli-units, int32 LE][flags][valid]; flags bit0 = upper alarm, bit1 = lower alarm */
    put_le32(rsp->data, (uint32_t)to_milli(snap.value[num]));
    rsp->data[4] = (uint8_t)((th[num].hi_alarm ? 1 : 0) | (th[num].lo_alarm ? 2 : 0));
    rsp->data[5] = sensor_valid(&snap, num) ? 1 : 0;
    rsp->len = 6;
}

static void cmd_sel_info(bmc_state_t *st, const ipmi_msg_t *req, ipmi_msg_t *rsp) {
    if (req->len != 0) {
        rsp->cc = IPMI_CC_INVALID_LEN;
        return;
    }
    size_t n = bmc_sel_count(st);
    rsp->data[0] = (uint8_t)(n & 0xFF);
    rsp->data[1] = (uint8_t)(n >> 8);
    rsp->len = 2;
}

static void cmd_sel_entry(bmc_state_t *st, const ipmi_msg_t *req, ipmi_msg_t *rsp) {
    if (req->len != 2) {
        rsp->cc = IPMI_CC_INVALID_LEN;
        return;
    }
    size_t idx = (size_t)(req->data[0] | (req->data[1] << 8));
    sel_entry_t e;
    if (!bmc_sel_get(st, idx, &e)) {
        rsp->cc = IPMI_CC_OUT_OF_RANGE;
        return;
    }
    /* [id u32][ts_ms u64][sensor][flags][value i32 milli][threshold i32 milli]; flags bit0 asserted, bit1 lower */
    put_le32(&rsp->data[0], e.id);
    put_le64(&rsp->data[4], e.ts_ms);
    rsp->data[12] = e.sensor;
    rsp->data[13] = (uint8_t)((e.asserted ? 1 : 0) | (e.lower ? 2 : 0));
    put_le32(&rsp->data[14], (uint32_t)to_milli(e.value));
    put_le32(&rsp->data[18], (uint32_t)to_milli(e.threshold));
    rsp->len = 22;
}

void ipmi_handle(bmc_state_t *st, const ipmi_msg_t *req, ipmi_msg_t *rsp) {
    memset(rsp, 0, sizeof(*rsp));
    rsp->netfn = (uint8_t)(req->netfn | 1);
    rsp->cmd = req->cmd;
    rsp->cc = IPMI_CC_OK;

    switch (req->netfn) {
    case IPMI_NETFN_APP:
        if (req->cmd == IPMI_CMD_GET_DEVICE_ID) cmd_device_id(rsp);
        else rsp->cc = IPMI_CC_INVALID_CMD;
        break;
    case IPMI_NETFN_SENSOR:
        if (req->cmd == IPMI_CMD_GET_SENSOR_READING) cmd_sensor_reading(st, req, rsp);
        else rsp->cc = IPMI_CC_INVALID_CMD;
        break;
    case IPMI_NETFN_STORAGE:
        if (req->cmd == IPMI_CMD_GET_SEL_INFO) cmd_sel_info(st, req, rsp);
        else if (req->cmd == IPMI_CMD_GET_SEL_ENTRY) cmd_sel_entry(st, req, rsp);
        else if (req->cmd == IPMI_CMD_CLEAR_SEL) bmc_sel_clear(st);
        else rsp->cc = IPMI_CC_INVALID_CMD;
        break;
    default:
        rsp->cc = IPMI_CC_INVALID_CMD;
    }
    if (rsp->cc != IPMI_CC_OK) rsp->len = 0;
}
