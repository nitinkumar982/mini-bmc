#include <getopt.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "minibmc/bmc_state.h"
#include "minibmc/config.h"
#include "minibmc/hal_i2c.h"
#include "minibmc/ipmi.h"
#include "minibmc/log.h"
#include "minibmc/redfish.h"
#include "minibmc/sensors.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  --sim               use the simulated BME280/INA219 (default if --i2c not given)\n"
            "  --i2c <dev>         use real hardware, e.g. /dev/i2c-1\n"
            "  --sock <path>       IPMI unix socket   (default /tmp/minibmc.sock)\n"
            "  --bind <addr>       Redfish bind addr  (default 127.0.0.1)\n"
            "  --port <n>          Redfish port       (default 8000)\n"
            "  --interval <ms>     sensor poll period (default 1000)\n"
            "  --config <file>     threshold configuration (see config/minibmc.conf)\n"
            "  -h, --help\n",
            prog);
}

int main(int argc, char **argv) {
    const char *i2c_dev = NULL, *sock = "/tmp/minibmc.sock", *bind_addr = "127.0.0.1";
    const char *config_path = NULL;
    int port = 8000;
    unsigned interval = 1000;

    static const struct option opts[] = {
        {"sim", no_argument, 0, 's'},      {"i2c", required_argument, 0, 'i'},
        {"sock", required_argument, 0, 'k'}, {"bind", required_argument, 0, 'b'},
        {"port", required_argument, 0, 'p'}, {"interval", required_argument, 0, 't'},
        {"config", required_argument, 0, 'c'}, {"help", no_argument, 0, 'h'},     {0, 0, 0, 0},
    };
    int c;
    while ((c = getopt_long(argc, argv, "h", opts, NULL)) != -1) {
        switch (c) {
        case 's': i2c_dev = NULL; break;
        case 'i': i2c_dev = optarg; break;
        case 'k': sock = optarg; break;
        case 'b': bind_addr = optarg; break;
        case 'p': port = atoi(optarg); break;
        case 't': interval = (unsigned)atoi(optarg); break;
        case 'c': config_path = optarg; break;
        default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    if (port < 1 || port > 65535) {
        usage(argv[0]);
        return 2;
    }

    struct sigaction sa = {.sa_handler = on_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    i2c_bus_t *bus = i2c_dev ? i2c_linux_open(i2c_dev) : i2c_sim_create(0);
    if (!bus) {
        BMC_LOG("cannot open I2C bus %s", i2c_dev ? i2c_dev : "(sim)");
        return 1;
    }
    BMC_LOG("I2C backend: %s", i2c_dev ? i2c_dev : "simulated");

    bmc_state_t st;
    bmc_state_init(&st);
    if (config_path) {
        char err[160];
        if (bmc_config_load(&st, config_path, err, sizeof(err)) != 0) {
            BMC_LOG("config error: %s", err);
            bmc_state_destroy(&st);
            i2c_destroy(bus);
            return 2;
        }
        BMC_LOG("loaded thresholds from %s", config_path);
    }

    sensor_poller_t *poller = sensor_poller_start(bus, &st, interval);
    ipmi_server_t *ipmi = ipmi_server_start(&st, sock);
    redfish_server_t *rf = redfish_server_start(&st, bind_addr, (uint16_t)port);
    if (!poller || !ipmi || !rf) {
        BMC_LOG("startup failed");
        redfish_server_stop(rf);
        ipmi_server_stop(ipmi);
        sensor_poller_stop(poller);
        bmc_state_destroy(&st);
        i2c_destroy(bus);
        return 1;
    }

    while (!g_stop) pause();

    BMC_LOG("shutting down");
    redfish_server_stop(rf);
    ipmi_server_stop(ipmi);
    sensor_poller_stop(poller);
    bmc_state_destroy(&st);
    i2c_destroy(bus);
    return 0;
}
