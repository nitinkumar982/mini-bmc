/*
 * Register-level simulation of a BME280 (0x76) and INA219 (0x40).
 *
 * The simulated chips expose real register maps and real calibration data, so
 * the production drivers (calibration parsing + compensation math) run
 * unmodified against them. Raw ADC values follow a bounded random walk.
 */
#include "minibmc/hal_i2c.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define BME_ADDR 0x76
#define INA_ADDR 0x40

/* Raw ADC operating point: ~25 degC, ~1006 hPa, ~45 %RH with the calibration below. */
#define BASE_ADC_T 519888
#define BASE_ADC_P 415148
#define BASE_ADC_H 28500

struct sim_bus {
    i2c_bus_t base;
    pthread_mutex_t mu;
    uint8_t bme[256];
    uint16_t ina[6];
    uint32_t rng;
    int32_t t_off, p_off, h_off;
    double v_off, i_off;
    bool forced_bme, forced_ina;
    int32_t f_t, f_p, f_h;
    double f_v, f_i;
};

static int32_t rnd_step(struct sim_bus *s, int32_t range) {
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return (int32_t)(s->rng % (uint32_t)(2 * range + 1)) - range;
}

static int32_t clamp_i32(int32_t v, int32_t lim) { return v > lim ? lim : (v < -lim ? -lim : v); }

static void put_le16(uint8_t *regs, int reg, uint16_t v) {
    regs[reg] = (uint8_t)(v & 0xFF);
    regs[reg + 1] = (uint8_t)(v >> 8);
}

static void bme_load_calibration(struct sim_bus *s) {
    s->bme[0xD0] = 0x60; /* chip id */
    /* Temperature / pressure calibration (Bosch datasheet example values). */
    put_le16(s->bme, 0x88, 27504);            /* T1 */
    put_le16(s->bme, 0x8A, (uint16_t)26435);  /* T2 */
    put_le16(s->bme, 0x8C, (uint16_t)-1000);  /* T3 */
    put_le16(s->bme, 0x8E, 36477);            /* P1 */
    put_le16(s->bme, 0x90, (uint16_t)-10685); /* P2 */
    put_le16(s->bme, 0x92, 3024);             /* P3 */
    put_le16(s->bme, 0x94, 2855);             /* P4 */
    put_le16(s->bme, 0x96, 140);              /* P5 */
    put_le16(s->bme, 0x98, (uint16_t)-7);     /* P6 */
    put_le16(s->bme, 0x9A, 15500);            /* P7 */
    put_le16(s->bme, 0x9C, (uint16_t)-14600); /* P8 */
    put_le16(s->bme, 0x9E, 6000);             /* P9 */
    s->bme[0xA1] = 75;                        /* H1 */
    put_le16(s->bme, 0xE1, 362);              /* H2 */
    s->bme[0xE3] = 0;                         /* H3 */
    s->bme[0xE4] = 0x13;                      /* H4[11:4] */
    s->bme[0xE5] = 0x22;                      /* H5[3:0] | H4[3:0] */
    s->bme[0xE6] = 0x03;                      /* H5[11:4] */
    s->bme[0xE7] = 30;                        /* H6 */
}

static void bme_refresh(struct sim_bus *s) {
    int32_t t, p, h;
    if (s->forced_bme) {
        t = s->f_t;
        p = s->f_p;
        h = s->f_h;
    } else {
        s->t_off = clamp_i32(s->t_off + rnd_step(s, 150), 2000);
        s->p_off = clamp_i32(s->p_off + rnd_step(s, 60), 600);
        s->h_off = clamp_i32(s->h_off + rnd_step(s, 100), 1500);
        t = BASE_ADC_T + s->t_off;
        p = BASE_ADC_P + s->p_off;
        h = BASE_ADC_H + s->h_off;
    }
    s->bme[0xF7] = (uint8_t)(p >> 12);
    s->bme[0xF8] = (uint8_t)(p >> 4);
    s->bme[0xF9] = (uint8_t)((p & 0x0F) << 4);
    s->bme[0xFA] = (uint8_t)(t >> 12);
    s->bme[0xFB] = (uint8_t)(t >> 4);
    s->bme[0xFC] = (uint8_t)((t & 0x0F) << 4);
    s->bme[0xFD] = (uint8_t)(h >> 8);
    s->bme[0xFE] = (uint8_t)(h & 0xFF);
}

static void ina_refresh(struct sim_bus *s) {
    double v, i;
    if (s->forced_ina) {
        v = s->f_v;
        i = s->f_i;
    } else {
        s->v_off += (double)rnd_step(s, 10) / 1000.0; /* +-10 mV step */
        if (s->v_off > 0.05) s->v_off = 0.05;
        if (s->v_off < -0.05) s->v_off = -0.05;
        s->i_off += (double)rnd_step(s, 10);          /* +-10 mA step */
        if (s->i_off > 80.0) s->i_off = 80.0;
        if (s->i_off < -80.0) s->i_off = -80.0;
        v = 5.0 + s->v_off;
        i = 600.0 + s->i_off;
    }
    /* Shunt: 0.1 ohm, 10 uV LSB -> reg = I[mA] * 10 */
    int32_t shunt = (int32_t)lround(i * 10.0);
    int32_t bus_raw = (int32_t)lround(v * 1000.0 / 4.0); /* 4 mV LSB */
    int32_t cur = (int32_t)(((int64_t)shunt * s->ina[5]) >> 12);
    int32_t pwr = (int32_t)(((int64_t)cur * bus_raw) / 5000);
    s->ina[1] = (uint16_t)(int16_t)shunt;
    s->ina[2] = (uint16_t)(bus_raw << 3);
    s->ina[3] = (uint16_t)pwr;
    s->ina[4] = (uint16_t)(int16_t)cur;
}

static int sim_read(i2c_bus_t *b, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    struct sim_bus *s = (struct sim_bus *)b;
    int rc = 0;
    pthread_mutex_lock(&s->mu);
    if (addr == BME_ADDR) {
        if ((size_t)reg + len > 256) rc = -EINVAL;
        else memcpy(buf, &s->bme[reg], len);
    } else if (addr == INA_ADDR) {
        if (len != 2 || reg > 5) {
            rc = -EINVAL;
        } else {
            if (reg == 0x02) ina_refresh(s); /* model advances once per measurement cycle */
            buf[0] = (uint8_t)(s->ina[reg] >> 8);
            buf[1] = (uint8_t)(s->ina[reg] & 0xFF);
        }
    } else {
        rc = -ENODEV;
    }
    pthread_mutex_unlock(&s->mu);
    return rc;
}

static int sim_write(i2c_bus_t *b, uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len) {
    struct sim_bus *s = (struct sim_bus *)b;
    int rc = 0;
    pthread_mutex_lock(&s->mu);
    if (addr == BME_ADDR) {
        if ((size_t)reg + len > 256) {
            rc = -EINVAL;
        } else if (reg == 0xE0 && len == 1 && buf[0] == 0xB6) {
            /* soft reset: keep calibration, clear control registers */
            s->bme[0xF2] = s->bme[0xF4] = s->bme[0xF5] = 0;
        } else {
            memcpy(&s->bme[reg], buf, len);
            if (reg == 0xF4 && len == 1 && (buf[0] & 0x03) != 0) bme_refresh(s); /* measurement triggered */
        }
    } else if (addr == INA_ADDR) {
        if (len != 2 || (reg != 0x00 && reg != 0x05)) {
            rc = -EINVAL;
        } else {
            s->ina[reg] = (uint16_t)((buf[0] << 8) | buf[1]);
        }
    } else {
        rc = -ENODEV;
    }
    pthread_mutex_unlock(&s->mu);
    return rc;
}

static void sim_destroy(i2c_bus_t *b) {
    struct sim_bus *s = (struct sim_bus *)b;
    pthread_mutex_destroy(&s->mu);
    free(s);
}

i2c_bus_t *i2c_sim_create(unsigned seed) {
    struct sim_bus *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    pthread_mutex_init(&s->mu, NULL);
    s->rng = seed ? seed : 0x2545F491u;
    s->base.read = sim_read;
    s->base.write = sim_write;
    s->base.destroy = sim_destroy;
    bme_load_calibration(s);
    bme_refresh(s);
    s->ina[0] = 0x399F; /* power-on config */
    return &s->base;
}

void i2c_sim_force_bme(i2c_bus_t *bus, int32_t adc_t, int32_t adc_p, int32_t adc_h) {
    struct sim_bus *s = (struct sim_bus *)bus;
    pthread_mutex_lock(&s->mu);
    s->forced_bme = true;
    s->f_t = adc_t;
    s->f_p = adc_p;
    s->f_h = adc_h;
    pthread_mutex_unlock(&s->mu);
}

void i2c_sim_force_ina(i2c_bus_t *bus, double bus_v, double current_ma) {
    struct sim_bus *s = (struct sim_bus *)bus;
    pthread_mutex_lock(&s->mu);
    s->forced_ina = true;
    s->f_v = bus_v;
    s->f_i = current_ma;
    pthread_mutex_unlock(&s->mu);
}

void i2c_sim_release(i2c_bus_t *bus) {
    struct sim_bus *s = (struct sim_bus *)bus;
    pthread_mutex_lock(&s->mu);
    s->forced_bme = s->forced_ina = false;
    pthread_mutex_unlock(&s->mu);
}
