/* bmc-cli: talk to minibmcd over its IPMI-style unix socket. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "minibmc/ipmi.h"
#include "minibmc/sensors.h"

static int rd_full(int fd, void *buf, size_t n) {
    uint8_t *p = buf;
    while (n) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int rpc(const char *sock, uint8_t netfn, uint8_t cmd, const uint8_t *data, uint8_t len, ipmi_msg_t *rsp) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (strlen(sock) >= sizeof(a.sun_path)) {
        close(fd);
        return -1;
    }
    strcpy(a.sun_path, sock);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
        fprintf(stderr, "bmc-cli: cannot connect to %s: %s\n", sock, strerror(errno));
        close(fd);
        return -1;
    }
    uint8_t out[3 + IPMI_MAX_DATA] = {netfn, cmd, len};
    if (len) memcpy(&out[3], data, len);
    if (write(fd, out, 3u + len) != (ssize_t)(3u + len)) {
        close(fd);
        return -1;
    }
    uint8_t hdr[4];
    if (rd_full(fd, hdr, 4)) {
        close(fd);
        return -1;
    }
    rsp->netfn = hdr[0];
    rsp->cmd = hdr[1];
    rsp->cc = hdr[2];
    rsp->len = hdr[3];
    int rc = rsp->len ? rd_full(fd, rsp->data, rsp->len) : 0;
    close(fd);
    return rc;
}

static int32_t get_i32(const uint8_t *p) {
    return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}
static uint64_t get_u64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

static int print_sensor(const char *sock, int num) {
    ipmi_msg_t r;
    uint8_t n = (uint8_t)num;
    if (rpc(sock, IPMI_NETFN_SENSOR, IPMI_CMD_GET_SENSOR_READING, &n, 1, &r)) return 1;
    const sensor_info_t *si = sensor_info(num);
    if (r.cc != IPMI_CC_OK || !si) {
        fprintf(stderr, "sensor %d: completion code 0x%02X\n", num, r.cc);
        return 1;
    }
    const char *state = !r.data[5] ? "NO READING" : (r.data[4] ? "ALARM" : "ok");
    printf("%d  %-20s %12.3f %-5s [%s]\n", num, si->name, get_i32(r.data) / 1000.0, si->unit, state);
    return 0;
}

static int cmd_sel(const char *sock) {
    ipmi_msg_t r;
    if (rpc(sock, IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_INFO, NULL, 0, &r) || r.cc) return 1;
    unsigned count = r.data[0] | (r.data[1] << 8);
    printf("SEL entries: %u\n", count);
    for (unsigned i = 0; i < count; i++) {
        uint8_t idx[2] = {(uint8_t)(i & 0xFF), (uint8_t)(i >> 8)};
        if (rpc(sock, IPMI_NETFN_STORAGE, IPMI_CMD_GET_SEL_ENTRY, idx, 2, &r) || r.cc) return 1;
        const sensor_info_t *si = sensor_info(r.data[12]);
        printf("  #%u  t=%.1fs  %-20s %s %s threshold  value=%.3f threshold=%.3f\n",
               (unsigned)get_i32(&r.data[0]), (double)get_u64(&r.data[4]) / 1000.0, si ? si->name : "?",
               (r.data[13] & 2) ? "lower" : "upper", (r.data[13] & 1) ? "ASSERTED" : "deasserted",
               get_i32(&r.data[14]) / 1000.0, get_i32(&r.data[18]) / 1000.0);
    }
    return 0;
}

static void usage(void) {
    fprintf(stderr, "Usage: bmc-cli [-s sock] <device-id | sensors | sensor <1-%d> | sel | sel-clear>\n", SENSOR_MAX);
}

int main(int argc, char **argv) {
    const char *sock = "/tmp/minibmc.sock";
    int i = 1;
    if (i + 1 < argc && strcmp(argv[i], "-s") == 0) {
        sock = argv[i + 1];
        i += 2;
    }
    if (i >= argc) {
        usage();
        return 2;
    }
    const char *cmd = argv[i];
    ipmi_msg_t r;

    if (strcmp(cmd, "device-id") == 0) {
        if (rpc(sock, IPMI_NETFN_APP, IPMI_CMD_GET_DEVICE_ID, NULL, 0, &r)) return 1;
        if (r.cc) {
            fprintf(stderr, "completion code 0x%02X\n", r.cc);
            return 1;
        }
        printf("Device ID: 0x%02X  Revision: %u  Firmware: %x.%02x  IPMI: %x.%x\n", r.data[0], r.data[1], r.data[2],
               r.data[3], r.data[4] & 0x0F, r.data[4] >> 4);
        return 0;
    }
    if (strcmp(cmd, "sensors") == 0) {
        int rc = 0;
        for (int n = 1; n <= SENSOR_MAX; n++) rc |= print_sensor(sock, n);
        return rc;
    }
    if (strcmp(cmd, "sensor") == 0 && i + 1 < argc) return print_sensor(sock, atoi(argv[i + 1]));
    if (strcmp(cmd, "sel") == 0) return cmd_sel(sock);
    if (strcmp(cmd, "sel-clear") == 0) {
        if (rpc(sock, IPMI_NETFN_STORAGE, IPMI_CMD_CLEAR_SEL, NULL, 0, &r) || r.cc) return 1;
        puts("SEL cleared");
        return 0;
    }
    usage();
    return 2;
}
