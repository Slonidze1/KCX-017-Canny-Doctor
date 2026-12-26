#include <iostm8s903f3.h>
#include <intrinsics.h>
#include "ht1621.h"
#include "meas.h"

/* HT1621B pins on Port C (PC4..PC7) */
#define HT_CS_MASK          (1 << 4)
#define HT_RD_MASK          (1 << 5)
#define HT_WR_MASK          (1 << 6)
#define HT_DATA_MASK        (1 << 7)

#define HT_CS_LOW()         (PC_ODR &= ~HT_CS_MASK)
#define HT_CS_HIGH()        (PC_ODR |=  HT_CS_MASK)
#define HT_WR_LOW()         (PC_ODR &= ~HT_WR_MASK)
#define HT_WR_HIGH()        (PC_ODR |=  HT_WR_MASK)
#define HT_DATA_LOW()       (PC_ODR &= ~HT_DATA_MASK)
#define HT_DATA_HIGH()      (PC_ODR |=  HT_DATA_MASK)

/* HT1621B commands */
#define HT_CMD_SYS_EN       0x01
#define HT_CMD_LCD_ON       0x03
#define HT_CMD_RC_256K      0x18
#define HT_CMD_BIAS_1_3     0x29    /* 1/3 bias, 4 commons */

/* 250 ms refresh period in 4 ms ticks (62 * 4 ms = 248 ms) */
#define LCD_FLUSH_TICKS     62

/* Voltage trend hysteresis (mV) */
#define VTREND_HYST_MV      20

uint8_t lcd_buf[32];
volatile uint8_t lcd_busy = 0;

static volatile uint8_t lcd_due     = 0;
static uint8_t          flush_cnt   = 0;
static uint8_t          vtrend_bits = 0;    /* seg 19: bit1 = DN, bit2 = UP */

/* Unified 7-segment font in canonical bottom-half bit order (bit0..3):
 * Low nibble  (bit0..3): a, f, e, d
 * High nibble (bit4..7): b, g, c, 0 (h is added separately) */
#define SEG_A   0x01
#define SEG_F   0x02
#define SEG_E   0x04
#define SEG_D   0x08
#define SEG_B   0x10
#define SEG_G   0x20
#define SEG_C   0x40

static const uint8_t font_7seg[] = {
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,          /* CH_0 */
    SEG_B | SEG_C,                                          /* CH_1 */
    SEG_A | SEG_B | SEG_D | SEG_E | SEG_G,                  /* CH_2 */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_G,                  /* CH_3 */
    SEG_B | SEG_C | SEG_F | SEG_G,                          /* CH_4 */
    SEG_A | SEG_C | SEG_D | SEG_F | SEG_G,                  /* CH_5 */
    SEG_A | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,          /* CH_6 */
    SEG_A | SEG_B | SEG_C,                                  /* CH_7 */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,  /* CH_8 */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,          /* CH_9 */
    0,                                                      /* CH_SPACE */
    SEG_A | SEG_B | SEG_F | SEG_G,                          /* CH_DEG */
    SEG_A | SEG_C | SEG_D | SEG_F | SEG_G,                  /* CH_S */
    SEG_D | SEG_E | SEG_F,                                  /* CH_L */
    SEG_C | SEG_D | SEG_E | SEG_G,                          /* CH_o */
    SEG_C | SEG_E | SEG_G,                                  /* CH_n */
    SEG_A | SEG_D | SEG_E | SEG_F,                          /* CH_C */
    SEG_A | SEG_B | SEG_C | SEG_E | SEG_F | SEG_G,          /* CH_A */
    SEG_E | SEG_G,                                          /* CH_r */
    SEG_B | SEG_C | SEG_D | SEG_E | SEG_G,                  /* CH_d */
    SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,                  /* CH_y */
    SEG_D | SEG_E | SEG_F | SEG_G,                          /* CH_t */
    SEG_A | SEG_E | SEG_F | SEG_G,                          /* CH_F */
    SEG_A | SEG_D | SEG_E | SEG_F | SEG_G,                  /* CH_E */
    SEG_C | SEG_E | SEG_F | SEG_G,                          /* CH_h */
    SEG_A | SEG_B | SEG_E | SEG_F | SEG_G,                          /* CH_P */
    SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,                  /* CH_b */
    SEG_D | SEG_E | SEG_G,                                  /* CH_c */
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_G,          /* CH_a */
    SEG_G,                                                  /* CH_DASH */
    SEG_C | SEG_D | SEG_E                                   /* CH_v */
};

/* Reverse 4 bits: canonical (0,1,2,3) -> top half (3,2,1,0) */
static uint8_t rev4(uint8_t n) {
    uint8_t r = 0;
    if (n & 0x01) r |= 0x08;
    if (n & 0x02) r |= 0x04;
    if (n & 0x04) r |= 0x02;
    if (n & 0x08) r |= 0x01;
    return r;
}

/* Write one digit into TOP half of LCD:
 * seg_bgch: bit3=b, bit2=g, bit1=c, bit0=h
 * seg_afed: bit3=a, bit2=f, bit1=e, bit0=d */
static void put_digit_top(uint8_t seg_bgch, uint8_t seg_afed, uint8_t ch, uint8_t h_on) {
    uint8_t g = font_7seg[ch];
    uint8_t nib_afed = rev4(g & 0x0F);
    uint8_t nib_bgch = rev4((g >> 4) & 0x0F);
    if (h_on) {
        nib_bgch |= 0x01;   /* bit0 is 'h' (dot or unit symbol) in top half */
    }
    lcd_buf[seg_bgch] = nib_bgch;
    lcd_buf[seg_afed] = nib_afed;
}

/* Write one digit into BOTTOM half of LCD (mirrored bit order 0,1,2,3):
 * seg_bgch: bit0=b, bit1=g, bit2=c, bit3=h
 * seg_afed: bit0=a, bit1=f, bit2=e, bit3=d */
static void put_digit_bot(uint8_t seg_bgch, uint8_t seg_afed, uint8_t ch, uint8_t h_on) {
    uint8_t g = font_7seg[ch];
    uint8_t nib_afed = g & 0x0F;
    uint8_t nib_bgch = (g >> 4) & 0x0F;
    if (h_on) {
        nib_bgch |= 0x08;   /* bit3 is 'h' in bottom half */
    }
    lcd_buf[seg_bgch] = nib_bgch;
    lcd_buf[seg_afed] = nib_afed;
}

static void ht_pulse_delay(void) {
    __no_operation();
    __no_operation();
}

static void ht_write_bits_msb(uint16_t data, uint8_t len) {
    while (len--) {
        HT_WR_LOW();
        if (data & (1U << len)) {
            HT_DATA_HIGH();
        } else {
            HT_DATA_LOW();
        }
        ht_pulse_delay();
        HT_WR_HIGH();
        ht_pulse_delay();
    }
}

static void ht_write_nibble_lsb(uint8_t nib) {
    for (uint8_t i = 0; i < 4; i++) {
        HT_WR_LOW();
        if (nib & (1 << i)) {
            HT_DATA_HIGH();
        } else {
            HT_DATA_LOW();
        }
        ht_pulse_delay();
        HT_WR_HIGH();
        ht_pulse_delay();
    }
}

static void ht_send_cmd(uint8_t cmd) {
    HT_CS_LOW();
    ht_pulse_delay();
    ht_write_bits_msb(0x04, 3);
    ht_write_bits_msb(cmd, 8);
    ht_write_bits_msb(0, 1);
    HT_CS_HIGH();
    ht_pulse_delay();
}

static void ht_flush_buffer(void) {
    HT_CS_LOW();
    ht_pulse_delay();
    ht_write_bits_msb(0x05, 3);
    ht_write_bits_msb(0, 6);
    for (uint8_t i = 0; i < 32; i++) {
        ht_write_nibble_lsb(*(lcd_buf + i));
    }
    HT_CS_HIGH();
    ht_pulse_delay();
}

void lcd_init(void) {
    PC_ODR |=  (HT_CS_MASK | HT_RD_MASK | HT_WR_MASK | HT_DATA_MASK);
    PC_DDR |=  (HT_CS_MASK | HT_RD_MASK | HT_WR_MASK | HT_DATA_MASK);
    PC_CR1 |=  (HT_CS_MASK | HT_RD_MASK | HT_WR_MASK | HT_DATA_MASK);

    for (uint8_t i = 0; i < 32; i++) {
        *(lcd_buf + i) = 0x00;
    }

    ht_send_cmd(HT_CMD_SYS_EN);
    ht_send_cmd(HT_CMD_RC_256K);
    ht_send_cmd(HT_CMD_BIAS_1_3);
    ht_send_cmd(HT_CMD_LCD_ON);

    ht_flush_buffer();
}

void lcd_request_flush(void) {
    flush_cnt = 0;
    lcd_due = 1;
}

void lcd_service_4ms(void) {
    if (++flush_cnt >= LCD_FLUSH_TICKS) {
        flush_cnt = 0;
        lcd_due = 1;
    }

    if (lcd_due && !lcd_busy) {
        lcd_due = 0;
        ht_flush_buffer();
    }
}
/* ========================================================================= */
/* ZONE 1: VBUS VOLTMETER (V1=30/31, V2=28/29, V3=26/27) & ARROWS (seg 19)    */
/* ========================================================================= */

void lcd_update_vtrend(uint16_t vbus_mv) {
    static uint16_t ref_mv    = 0;
    static uint8_t  init_done = 0;

    if (!init_done) {
        ref_mv = vbus_mv;
        init_done = 1;
        vtrend_bits = 0;
        return;
    }

    if (vbus_mv >= (ref_mv + VTREND_HYST_MV)) {
        vtrend_bits = (1 << 2);     /* UP arrow (seg 19 bit 2) */
        ref_mv = vbus_mv;
    } else if ((vbus_mv + VTREND_HYST_MV) <= ref_mv) {
        vtrend_bits = (1 << 1);     /* DN arrow (seg 19 bit 1) */
        ref_mv = vbus_mv;
    } else {
        vtrend_bits = 0;            /* Stable within +/- 20 mV */
    }
}

void lcd_render_vbus(uint16_t vbus_mv) {
    uint16_t val;
    uint8_t  dp1 = 0;
    uint8_t  dp2 = 0;

    if (vbus_mv < 10000U) {
        val = (vbus_mv + 5U) / 10U;
        if (val > 999U) val = 999U;
        dp1 = 1;
    } else {
        val = (vbus_mv + 50U) / 100U;
        if (val > 999U) val = 999U;
        dp2 = 1;
    }

    uint8_t d1 = (uint8_t)(val / 100U);
    uint8_t d2 = (uint8_t)((val / 10U) % 10U);
    uint8_t d3 = (uint8_t)(val % 10U);

    lcd_busy = 1;
    put_digit_top(30, 31, d1, dp1);     /* V1 + DP_V1 */
    put_digit_top(28, 29, d2, dp2);     /* V2 + DP_V2 */
    put_digit_top(26, 27, d3, 1);       /* V3 + 'V' symbol */

    lcd_buf[19] = (lcd_buf[19] & ~0x06U) | vtrend_bits;
    lcd_busy = 0;
}

void lcd_render_vbus_text(uint8_t c1, uint8_t c2, uint8_t c3) {
    lcd_busy = 1;
    put_digit_top(30, 31, c1, 0);
    put_digit_top(28, 29, c2, 0);
    put_digit_top(26, 27, c3, 0);
    lcd_buf[19] &= ~0x06U;
    lcd_busy = 0;
}

/* ========================================================================= */
/* ZONE 2: CURRENT AMMETER (A1=24/25+dp, A2=22/23+'A', A3=20/21+'°C')        */
/* ========================================================================= */

void lcd_render_curr(uint16_t curr_ma, int16_t temp_c10, uint8_t ntc_stat, uint8_t show_temp) {
    lcd_busy = 1;

    if (show_temp) {
        if (ntc_stat != NTC_STAT_OK) {
            put_digit_top(24, 25, CH_E, 0);
            put_digit_top(22, 23, CH_r, 0);
            put_digit_top(20, 21, CH_r, 0);
        } else {
            int16_t deg = (temp_c10 + 5) / 10;
            if (deg < 0)   deg = 0;
            if (deg > 999) deg = 999;

            uint16_t udeg = (uint16_t)deg;
            uint8_t d1 = (udeg >= 100U) ? (uint8_t)(udeg / 100U) : CH_SPACE;
            uint8_t d2 = (udeg >= 10U)  ? (uint8_t)((udeg / 10U) % 10U) : CH_SPACE;
            uint8_t d3 = (uint8_t)(udeg % 10U);

            put_digit_top(24, 25, d1, 0);   /* A1 (no dot) */
            put_digit_top(22, 23, d2, 0);   /* A2 ('A' off) */
            put_digit_top(20, 21, d3, 1);   /* A3 + '°C' symbol */
        }
    } else {
        uint16_t val = (curr_ma + 5U) / 10U;
        if (val > 999U) val = 999U;

        uint8_t d1 = (uint8_t)(val / 100U);
        uint8_t d2 = (uint8_t)((val / 10U) % 10U);
        uint8_t d3 = (uint8_t)(val % 10U);

        put_digit_top(24, 25, d1, 1);       /* A1 + DP_A1 */
        put_digit_top(22, 23, d2, 1);       /* A2 + 'A' symbol */
        put_digit_top(20, 21, d3, 0);       /* A3 ('°C' off) */
    }

    lcd_busy = 0;
}

void lcd_render_curr_text(uint8_t c1, uint8_t c2, uint8_t c3) {
    lcd_busy = 1;
    put_digit_top(24, 25, c1, 0);
    put_digit_top(22, 23, c2, 0);
    put_digit_top(20, 21, c3, 0);
    lcd_busy = 0;
}

/* ========================================================================= */
/* ZONE 4: RIGHT SINGLE-DIGIT MODE INDICATOR M1 (seg 5 = bgc0, seg 6 = afed) */
/* ========================================================================= */

void lcd_render_mode(uint8_t mode) {
    uint8_t ch = CH_E;

    if (mode == MODE_A)          ch = CH_A;
    else if (mode == MODE_T)     ch = CH_t;
    else if (mode == MODE_P)     ch = CH_P;
    else if (mode == MODE_R)     ch = CH_r;
    else if (mode == MODE_C)     ch = CH_DEG;
    else if (mode == MODE_CABLE) ch = CH_C;

    lcd_busy = 1;
    put_digit_bot(5, 6, ch, 0);
    lcd_busy = 0;
}
/* ========================================================================= */
/* ZONE 3: BOTTOM 5-DIGIT ACCUMULATOR                                        */
/* C1('1')=seg19 bit0, C2=17/18, C3=1/0(+dp), C4=3/2(+dp), C5=7/4(+'mAh')    */
/* ========================================================================= */

static void set_c1_one(uint8_t on) {
    if (on) lcd_buf[19] |=  0x01U;
    else    lcd_buf[19] &= ~0x01U;
}

void lcd_render_acc_text(uint8_t c2, uint8_t c3, uint8_t c4, uint8_t c5) {
    lcd_busy = 1;
    set_c1_one(0);
    put_digit_bot(17, 18, c2, 0);
    put_digit_bot(1,  0,  c3, 0);
    put_digit_bot(3,  2,  c4, 0);
    put_digit_bot(7,  4,  c5, 0);
    lcd_busy = 0;
}

/* Helper to format 0..19999 into C1..C5 with optional leading zero blanking */
static void put_acc_5dig(uint32_t val, uint8_t blank_zeros, uint8_t dp3, uint8_t dp4, uint8_t mah_on) {
    if (val > 19999UL) val = 19999UL;

    uint8_t c1 = (val >= 10000UL) ? 1 : 0;
    uint16_t rem = (uint16_t)(val % 10000UL);

    uint8_t d2 = (uint8_t)(rem / 1000U);
    uint8_t d3 = (uint8_t)((rem / 100U) % 10U);
    uint8_t d4 = (uint8_t)((rem / 10U) % 10U);
    uint8_t d5 = (uint8_t)(rem % 10U);

    if (blank_zeros && !c1) {
        if (d2 == 0) {
            d2 = CH_SPACE;
            if (d3 == 0 && !dp3) {
                d3 = CH_SPACE;
                if (d4 == 0 && !dp4) {
                    d4 = CH_SPACE;
                }
            }
        }
    }

    set_c1_one(c1);
    put_digit_bot(17, 18, d2, 0);
    put_digit_bot(1,  0,  d3, dp3);
    put_digit_bot(3,  2,  d4, dp4);
    put_digit_bot(7,  4,  d5, mah_on);
}

void lcd_render_acc(uint8_t mode, uint8_t blink_dot) {
    lcd_busy = 1;

    if (mode == MODE_E) {
        /* Energy Wh: < 200.00 Wh -> 1XX.XX (dp3), >= 200.0 Wh -> 1XXX.X (dp4) */
        if (acc_mwh < 200000UL) {
            uint32_t cwh = (acc_mwh + 5UL) / 10UL;
            put_acc_5dig(cwh, 1, 1, 0, 0);
        } else {
            uint32_t dwh = (acc_mwh + 50UL) / 100UL;
            put_acc_5dig(dwh, 1, 0, 1, 0);
        }
    } else if (mode == MODE_A) {
        /* Charge: <= 19999 mAh -> integer mAh + 'mAh', >= 20000 -> Ah (no 'mAh') */
        if (acc_mah <= 19999UL) {
            put_acc_5dig(acc_mah, 1, 0, 0, 1);
        } else if (acc_mah < 200000UL) {
            uint32_t cah = (acc_mah + 5UL) / 10UL;
            put_acc_5dig(cah, 1, 1, 0, 0);
        } else {
            uint32_t dah = (acc_mah + 50UL) / 100UL;
            put_acc_5dig(dah, 1, 0, 1, 0);
        }
    } else if (mode == MODE_T) {
        /* Time: < 3600s -> MM.SS, >= 3600s -> HH.MM (blinking dp3) */
        uint32_t hi, lo;
        if (acc_sec < 3600UL) {
            hi = acc_sec / 60UL;
            lo = acc_sec % 60UL;
        } else {
            hi = acc_sec / 3600UL;
            lo = (acc_sec % 3600UL) / 60UL;
        }
        put_acc_5dig(hi * 100UL + lo, 0, blink_dot ? 1 : 0, 0, 0);
    } else if (mode == MODE_P) {
        /* Power W (physically <= 60 W): fixed XX.XX (dp3) */
        uint32_t cw = (tel_pwr_mw + 5UL) / 10UL;
        put_acc_5dig(cw, 1, 1, 0, 0);
    } else if (mode == MODE_R) {
        /* Load Resistance Ohm: < 200.00 -> 1XX.XX (dp3), < 2000.0 -> 1XXX.X (dp4), >= 2000 -> ---- */
        if (tel_curr_ma == 0U) {
            set_c1_one(0);
            put_digit_bot(17, 18, CH_DASH, 0);
            put_digit_bot(1,  0,  CH_DASH, 0);
            put_digit_bot(3,  2,  CH_DASH, 0);
            put_digit_bot(7,  4,  CH_DASH, 0);
        } else {
            uint32_t r_mohm = ((uint32_t)tel_vbus_mv * 1000UL + (tel_curr_ma >> 1)) / tel_curr_ma;
            if (r_mohm < 200000UL) {
                uint32_t cohm = (r_mohm + 5UL) / 10UL;
                put_acc_5dig(cohm, 1, 1, 0, 0);
            } else if (r_mohm < 2000000UL) {
                uint32_t dohm = (r_mohm + 50UL) / 100UL;
                put_acc_5dig(dohm, 1, 0, 1, 0);
            } else {
                set_c1_one(0);
                put_digit_bot(17, 18, CH_DASH, 0);
                put_digit_bot(1,  0,  CH_DASH, 0);
                put_digit_bot(3,  2,  CH_DASH, 0);
                put_digit_bot(7,  4,  CH_DASH, 0);
            }
        }
    } else if (mode == MODE_CABLE) {
        /* Cable test mode: shows raw R until reference captured, then delta R = R - R_ref */
        if (tel_curr_ma == 0U) {
            set_c1_one(0);
            put_digit_bot(17, 18, CH_DASH, 0);
            put_digit_bot(1,  0,  CH_DASH, 0);
            put_digit_bot(3,  2,  CH_DASH, 0);
            put_digit_bot(7,  4,  CH_DASH, 0);
        } else {
            uint32_t r_mohm = ((uint32_t)tel_vbus_mv * 1000UL + (tel_curr_ma >> 1)) / tel_curr_ma;
            if (!cable_ref_set) {
                if (r_mohm < 200000UL) {
                    uint32_t cohm = (r_mohm + 5UL) / 10UL;
                    put_acc_5dig(cohm, 1, 1, 0, 0);
                } else if (r_mohm < 2000000UL) {
                    uint32_t dohm = (r_mohm + 50UL) / 100UL;
                    put_acc_5dig(dohm, 1, 0, 1, 0);
                } else {
                    set_c1_one(0);
                    put_digit_bot(17, 18, CH_DASH, 0);
                    put_digit_bot(1,  0,  CH_DASH, 0);
                    put_digit_bot(3,  2,  CH_DASH, 0);
                    put_digit_bot(7,  4,  CH_DASH, 0);
                }
            } else {
                int32_t diff_mohm = (int32_t)r_mohm - (int32_t)cable_ref_mohm;
                if (diff_mohm >= 0L) {
                    uint32_t udiff = (uint32_t)diff_mohm;
                    if (udiff < 200000UL) {
                        uint32_t cohm = (udiff + 5UL) / 10UL;
                        put_acc_5dig(cohm, 1, 1, 0, 0);
                    } else if (udiff < 2000000UL) {
                        uint32_t dohm = (udiff + 50UL) / 100UL;
                        put_acc_5dig(dohm, 1, 0, 1, 0);
                    } else {
                        set_c1_one(0);
                        put_digit_bot(17, 18, CH_DASH, 0);
                        put_digit_bot(1,  0,  CH_DASH, 0);
                        put_digit_bot(3,  2,  CH_DASH, 0);
                        put_digit_bot(7,  4,  CH_DASH, 0);
                    }
                } else {
                    uint32_t udiff = (uint32_t)(-diff_mohm);
                    uint32_t cohm = (udiff + 5UL) / 10UL;
                    if (cohm > 999UL) cohm = 999UL;
                    set_c1_one(0);
                    put_digit_bot(17, 18, CH_DASH, 0);
                    put_digit_bot(1,  0,  (uint8_t)(cohm / 100U), 1);
                    put_digit_bot(3,  2,  (uint8_t)((cohm / 10U) % 10U), 0);
                    put_digit_bot(7,  4,  (uint8_t)(cohm % 10U), 0);
                }
            }
        }
    } else {
        /* Mode C: NTC Temperature with 0.1 °C (e.g. 25.4°) or Shrt / OPen */
        if (ntc_status == NTC_STAT_SHORT) {
            set_c1_one(0);
            put_digit_bot(17, 18, CH_S, 0);
            put_digit_bot(1,  0,  CH_h, 0);
            put_digit_bot(3,  2,  CH_r, 0);
            put_digit_bot(7,  4,  CH_t, 0);
        } else if (ntc_status == NTC_STAT_OPEN) {
            set_c1_one(0);
            put_digit_bot(17, 18, CH_0, 0);
            put_digit_bot(1,  0,  CH_P, 0);
            put_digit_bot(3,  2,  CH_E, 0);
            put_digit_bot(7,  4,  CH_n, 0);
        } else {
            int16_t t = tel_temp_c10;
            if (t < 0)    t = 0;
            if (t > 1999) t = 1999;

            uint16_t ut = (uint16_t)t;
            uint8_t c1 = (ut >= 1000U) ? 1 : 0;
            uint16_t rem = ut % 1000U;
            uint8_t d2 = (uint8_t)(rem / 100U);
            uint8_t d3 = (uint8_t)((rem / 10U) % 10U);
            uint8_t d4 = (uint8_t)(rem % 10U);

            if (!c1 && d2 == 0) d2 = CH_SPACE;

            set_c1_one(c1);
            put_digit_bot(17, 18, d2, 0);
            put_digit_bot(1,  0,  d3, 1);       /* dp3 between integer and tenths */
            put_digit_bot(3,  2,  d4, 0);       /* tenths */
            put_digit_bot(7,  4,  CH_DEG, 0);   /* '°' symbol in C5 */
        }
    }

    lcd_busy = 0;
}
