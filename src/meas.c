#include <iostm8s903f3.h>
#include <intrinsics.h>
#include "meas.h"

/* ADC channels on Port D:
 * AIN3 (PD2, pin 19) -> Current (LM358 OUT)
 * AIN4 (PD3, pin 20) -> Voltage (VBUS divider 100k / 15k)
 * AIN5 (PD5, pin 2)  -> NTC 10k thermistor with 10k pull-up to 3.0V */
#define ADC_CH_CURR         3
#define ADC_CH_VBUS         4
#define ADC_CH_NTC          5

/* Deadband below 7 mA to mask LM358 bottom saturation (~2.1 mV) */
#define CURR_DEADBAND_MA    7

/* Wear-leveled EEPROM ring buffer: 0x4020..0x427F (608 bytes = 38 slots x 16 bytes) */
#define RING_BASE_ADDR      0x4020U
#define RING_SLOTS          38

typedef struct {
    uint32_t seq;
    uint32_t mwh;
    uint32_t mah;
    uint32_t sec;
} ring_rec_t;

/* Live telemetry & accumulators */
uint16_t tel_vbus_mv  = 5000;
uint16_t tel_curr_ma  = 0;
uint32_t tel_pwr_mw   = 0;
int16_t  tel_temp_c10 = 250;
uint8_t  ntc_status   = NTC_STAT_OPEN;

uint32_t acc_mwh      = 0;
uint32_t acc_mah      = 0;
uint32_t acc_sec      = 0;

/* Cable resistance delta-test state (RAM only) */
uint8_t  cable_mode     = 0;
uint8_t  cable_ref_set  = 0;
uint32_t cable_ref_mohm = 0;

/* Ring buffer state */
static uint32_t ring_seq    = 0;
static uint8_t  ring_slot   = 0;
static uint32_t saved_mwh   = 0;
static uint32_t saved_mah   = 0;
static uint32_t saved_sec   = 0;

/* Delayed mode persistence counter (incremented in 10s save tick) */
static uint8_t  mode_save_cnt = 0;

/* Oversampling x64 accumulators (16 ticks x 4 samples = 64 samples / 64 ms) */
static uint16_t sum_vbus   = 0;
static uint16_t sum_curr   = 0;
static uint16_t sum_ntc    = 0;
static uint8_t  os_cnt     = 0;

/* Sub-second fractional accumulators for exact mWh and mAh integration */
static uint32_t rem_mws    = 0;
static uint32_t rem_mas    = 0;
static uint16_t ms_acc     = 0;

static void eeprom_unlock(void) {
    if (!FLASH_IAPSR_DUL) {
        FLASH_DUKR = 0xAE;
        FLASH_DUKR = 0x56;
        while (!FLASH_IAPSR_DUL);
    }
}

static void eeprom_lock(void) {
    FLASH_IAPSR_DUL = 0;
}

static void ee_write_u8(void *addr, uint8_t val) {
    *(volatile uint8_t *)addr = val;
    while (!FLASH_IAPSR_EOP);
}

static void ee_write_u16(void *addr, uint16_t val) {
    volatile uint8_t *p = (volatile uint8_t *)addr;
    *p++ = (uint8_t)(val >> 8);
    while (!FLASH_IAPSR_EOP);
    *p   = (uint8_t)(val & 0xFF);
    while (!FLASH_IAPSR_EOP);
}

static void ee_write_u32(void *addr, uint32_t val) {
    volatile uint8_t *p = (volatile uint8_t *)addr;
    *p++ = (uint8_t)(val >> 24);
    while (!FLASH_IAPSR_EOP);
    *p++ = (uint8_t)(val >> 16);
    while (!FLASH_IAPSR_EOP);
    *p++ = (uint8_t)(val >> 8);
    while (!FLASH_IAPSR_EOP);
    *p   = (uint8_t)(val & 0xFF);
    while (!FLASH_IAPSR_EOP);
}

static void ring_load_latest(void) {
    const ring_rec_t *recs = (const ring_rec_t *)RING_BASE_ADDR;
    uint32_t best_seq  = 0;
    uint8_t  best_slot = RING_SLOTS - 1;

    for (uint8_t i = 0; i < RING_SLOTS; i++) {
        uint32_t s = recs[i].seq;
        if (s != 0UL && s != 0xFFFFFFFFUL && s > best_seq) {
            best_seq  = s;
            best_slot = i;
        }
    }

    ring_seq  = best_seq;
    ring_slot = best_slot;

    if (best_seq > 0UL) {
        acc_mwh = recs[best_slot].mwh;
        acc_mah = recs[best_slot].mah;
        acc_sec = recs[best_slot].sec;
    } else {
        acc_mwh = 0;
        acc_mah = 0;
        acc_sec = 0;
    }

    saved_mwh = acc_mwh;
    saved_mah = acc_mah;
    saved_sec = acc_sec;
}

static void ring_commit_next(void) {
    ring_slot++;
    if (ring_slot >= RING_SLOTS) {
        ring_slot = 0;
    }
    ring_seq++;

    ring_rec_t *dst = (ring_rec_t *)(RING_BASE_ADDR + (uint16_t)ring_slot * sizeof(ring_rec_t));

    eeprom_unlock();
    ee_write_u32(&dst->mwh, acc_mwh);
    ee_write_u32(&dst->mah, acc_mah);
    ee_write_u32(&dst->sec, acc_sec);
    ee_write_u32(&dst->seq, ring_seq);      /* Commit sequence number last */
    eeprom_lock();

    saved_mwh = acc_mwh;
    saved_mah = acc_mah;
    saved_sec = acc_sec;
}

/* Single blocking 10-bit ADC read (right-aligned) */
static uint16_t adc_read_ch(uint8_t ch) {
    ADC_CSR = ch;
    ADC_CR1_ADON = 1;           /* Start conversion */
    while (!ADC_CSR_EOC);
    ADC_CSR_EOC = 0;

    uint8_t low  = ADC_DRL;     /* Read DRL first in right-aligned mode */
    uint8_t high = ADC_DRH;
    return ((uint16_t)high << 8) | low;
}

/* ========================================================================= */
/* FAST LOGARITHM: Computes ln(x) * 1024 via binary lead-bit interpolation  */
/* ========================================================================= */
static uint16_t int_ln(uint16_t x) {
    uint8_t  lead_bit;
    uint32_t mantissa;

    if (x == 0) return 0;
    if (x >= 1023) x = 1022;

    if (x & 0x0200)      { lead_bit = 9;  mantissa = x & 0x01FF; }
    else if (x & 0x0100) { lead_bit = 8;  mantissa = (uint32_t)(x & 0x00FF) << 1; }
    else if (x & 0x0080) { lead_bit = 7;  mantissa = (uint32_t)(x & 0x007F) << 2; }
    else if (x & 0x0040) { lead_bit = 6;  mantissa = (uint32_t)(x & 0x003F) << 3; }
    else if (x & 0x0020) { lead_bit = 5;  mantissa = (uint32_t)(x & 0x001F) << 4; }
    else if (x & 0x0010) { lead_bit = 4;  mantissa = (uint32_t)(x & 0x000F) << 5; }
    else if (x & 0x0008) { lead_bit = 3;  mantissa = (uint32_t)(x & 0x0007) << 6; }
    else if (x & 0x0004) { lead_bit = 2;  mantissa = (uint32_t)(x & 0x0003) << 7; }
    else if (x & 0x0002) { lead_bit = 1;  mantissa = (uint32_t)(x & 0x0001) << 8; }
    else                 { lead_bit = 0;  mantissa = 0; }

    return (uint16_t)((((uint32_t)lead_bit << 9) + mantissa) * 710L >> 9);
}

/* ========================================================================= */
/* BETA ENGINE: Pure integer temperature calculation in 0.1 °C               */
/* ========================================================================= */
static int16_t ntc_calculate(uint16_t adc_val, uint16_t beta_val) {
    int16_t  ln_ratio;
    uint32_t numerator;
    int32_t  denominator;

    if (adc_val <= 15) {
        ntc_status = NTC_STAT_SHORT;
        return 0;
    }
    if (adc_val >= 1000) {
        ntc_status = NTC_STAT_OPEN;
        return 0;
    }

    ntc_status = NTC_STAT_OK;
    ln_ratio = (int16_t)int_ln(adc_val) - (int16_t)int_ln(1023 - adc_val);

    numerator   = (uint32_t)beta_val * 29815UL;
    denominator = ((int32_t)beta_val * 10) + (((int32_t)ln_ratio * 5963L) >> 11);

    return (int16_t)(numerator / (uint32_t)denominator) - 2732;
}

void meas_init(void) {
    /* PD2 (AIN3), PD3 (AIN4), PD5 (AIN5): Floating analog inputs */
    PD_DDR &= ~((1 << 2) | (1 << 3) | (1 << 5));
    PD_CR1 &= ~((1 << 2) | (1 << 3) | (1 << 5));

    /* Disable Schmitt triggers on AIN3, AIN4, AIN5 */
    ADC_TDRL |= ((1 << 3) | (1 << 4) | (1 << 5));

    /* ADC clock = fMASTER / 4 = 1 MHz, Right-aligned data (ALIGN = 1) */
    ADC_CR1 = 0x20;
    ADC_CR2 = 0x08;
    ADC_CR1_ADON = 1;           /* Wake up ADC from power-down */

    /* Restore latest accumulators from EEPROM ring buffer */
    ring_load_latest();
}
/* Called every 4 ms from main loop */
void meas_process_4ms(void) {
    /* 1. Sample VBUS (4x) and CURR (4x) */
    for (uint8_t i = 0; i < 4; i++) {
        sum_vbus += adc_read_ch(ADC_CH_VBUS);
        sum_curr += adc_read_ch(ADC_CH_CURR);
    }

    /* 2. Sample NTC right after low-impedance LM358 output on AIN3 */
    sum_ntc += adc_read_ch(ADC_CH_NTC);

    if (++os_cnt >= 16) {       /* 16 * 4 = 64 samples (every 64 ms) */
        uint32_t raw_v   = sum_vbus;
        uint32_t raw_i   = sum_curr;
        uint16_t avg_ntc = (uint16_t)(sum_ntc >> 4);

        sum_vbus = 0;
        sum_curr = 0;
        sum_ntc  = 0;
        os_cnt   = 0;

        /* Calculate VBUS (mV) */
        tel_vbus_mv = (uint16_t)((raw_v * cal_v_mul16) >> 15);

        /* Subtract calibrated zero offset and calculate Current (mA) */
        if (raw_i > cal_i_offset64) {
            uint16_t ma = (uint16_t)(((raw_i - cal_i_offset64) * cal_i_mul16) >> 15);
            tel_curr_ma = (ma < CURR_DEADBAND_MA) ? 0 : ma;
        } else {
            tel_curr_ma = 0;
        }

        /* Instant Power (mW) */
        tel_pwr_mw = ((uint32_t)tel_vbus_mv * tel_curr_ma + 500UL) / 1000UL;

        /* NTC temperature calculation (runs regardless of NTC_SUPPORT display flag) */
        tel_temp_c10 = ntc_calculate(avg_ntc, NTC_BETA);

        /* Integrate mWh, mAh and active time over 64 ms window (frozen in cable test mode) */
        if (tel_curr_ma > 0 && !cable_mode) {
            rem_mws += tel_pwr_mw * 64UL;
            while (rem_mws >= 3600000UL) {
                rem_mws -= 3600000UL;
                acc_mwh++;
            }

            rem_mas += (uint32_t)tel_curr_ma * 64UL;
            while (rem_mas >= 3600000UL) {
                rem_mas -= 3600000UL;
                acc_mah++;
            }

            ms_acc += 64;
            if (ms_acc >= 1000) {
                ms_acc -= 1000;
                acc_sec++;
            }
        }
    }
}

/* Measure 64 samples of zero-load current and save offset to EEPROM */
void meas_calibrate_zero(void) {
    uint16_t acc0 = 0;

    /* Dummy reads to settle input capacitor */
    for (uint8_t i = 0; i < 16; i++) {
        (void)adc_read_ch(ADC_CH_CURR);
    }

    for (uint8_t i = 0; i < 64; i++) {
        acc0 += adc_read_ch(ADC_CH_CURR);
    }

    eeprom_unlock();
    ee_write_u16((void *)&cal_i_offset64, acc0);
    eeprom_lock();
}

void meas_reset_counters(void) {
    acc_mwh = 0;
    acc_mah = 0;
    acc_sec = 0;
    rem_mws = 0;
    rem_mas = 0;
    ms_acc  = 0;

    /* Immediately commit zero record to next ring slot */
    ring_commit_next();
}

void meas_save_ring_if_dirty(void) {
    if (acc_mwh != saved_mwh || acc_mah != saved_mah || acc_sec != saved_sec) {
        ring_commit_next();
    }
}

void meas_set_ntc_support(uint8_t en) {
    eeprom_unlock();
    ee_write_u8((void *)&NTC_SUPPORT, en ? 1 : 0);
    eeprom_lock();
}

void meas_set_save_mode_en(uint8_t en) {
    eeprom_unlock();
    ee_write_u8((void *)&SAVE_MODE_EN, en ? 1 : 0);
    eeprom_lock();
}

void meas_notify_mode_changed(void) {
    mode_save_cnt = 0;
}

void meas_save_mode_if_dirty(uint8_t mode) {
    if (!SAVE_MODE_EN) {
        mode_save_cnt = 0;
        return;
    }

    if (mode != SAVED_MODE) {
        if (++mode_save_cnt > 1) {
            eeprom_unlock();
            ee_write_u8((void *)&SAVED_MODE, mode);
            eeprom_lock();
            mode_save_cnt = 0;
        }
    } else {
        mode_save_cnt = 0;
    }
}

uint8_t meas_capture_cable_ref(void) {
    if (tel_curr_ma == 0U) return 0;
    uint32_t r_mohm = ((uint32_t)tel_vbus_mv * 1000UL + (tel_curr_ma >> 1)) / tel_curr_ma;
    if (r_mohm >= 2000000UL) return 0;
    cable_ref_mohm = r_mohm;
    cable_ref_set  = 1;
    return 1;
}

void meas_exit_cable_mode(void) {
    cable_mode     = 0;
    cable_ref_set  = 0;
    cable_ref_mohm = 0;
}
