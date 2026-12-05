#ifndef MINIBMC_LOG_H
#define MINIBMC_LOG_H
#include <stdio.h>

#define BMC_LOG(fmt, ...) fprintf(stderr, "[minibmc] " fmt "\n", ##__VA_ARGS__)

#endif
