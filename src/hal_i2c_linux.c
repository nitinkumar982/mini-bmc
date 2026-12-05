#include "minibmc/hal_i2c.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct lx_bus {
    i2c_bus_t base;
    int fd;
};

static int lx_read(i2c_bus_t *b, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    struct lx_bus *l = (struct lx_bus *)b;
    struct i2c_msg msgs[2] = {
        {.addr = addr, .flags = 0, .len = 1, .buf = &reg},
        {.addr = addr, .flags = I2C_M_RD, .len = (uint16_t)len, .buf = buf},
    };
    struct i2c_rdwr_ioctl_data xfer = {.msgs = msgs, .nmsgs = 2};
    return ioctl(l->fd, I2C_RDWR, &xfer) < 0 ? -errno : 0;
}

static int lx_write(i2c_bus_t *b, uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len) {
    struct lx_bus *l = (struct lx_bus *)b;
    uint8_t tmp[33];
    if (len > sizeof(tmp) - 1) return -EINVAL;
    tmp[0] = reg;
    if (len) memcpy(tmp + 1, buf, len);
    struct i2c_msg msg = {.addr = addr, .flags = 0, .len = (uint16_t)(len + 1), .buf = tmp};
    struct i2c_rdwr_ioctl_data xfer = {.msgs = &msg, .nmsgs = 1};
    return ioctl(l->fd, I2C_RDWR, &xfer) < 0 ? -errno : 0;
}

static void lx_destroy(i2c_bus_t *b) {
    struct lx_bus *l = (struct lx_bus *)b;
    close(l->fd);
    free(l);
}

i2c_bus_t *i2c_linux_open(const char *dev_path) {
    int fd = open(dev_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct lx_bus *l = calloc(1, sizeof(*l));
    if (!l) {
        close(fd);
        return NULL;
    }
    l->fd = fd;
    l->base.read = lx_read;
    l->base.write = lx_write;
    l->base.destroy = lx_destroy;
    return &l->base;
}
