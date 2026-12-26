#ifndef HT1621_H
#define HT1621_H

#include <stdint.h>

/* 32-nibble shadow buffer (1 byte per HT1621B address 0..31) */
extern uint8_t lcd_buf[32];

/* Render/flush synchronization flag (set 1 while modifying lcd_buf) */
extern volatile uint8_t lcd_busy;

/* Accumulator / right-digit display modes */
#define MODE_E              0   /* Wh */
#define MODE_A              1   /* mAh / Ah */
#define MODE_T              2   /* Time MM.SS / HH.MM */
#define MODE_P              3   /* Power W */
#define MODE_R              4   /* Load Resistance Ohm */
#define MODE_C              5   /* NTC Temperature °C */
#define MODE_CABLE          6   /* Cable Delta-R Ohm */

/* Character codes for unified 7-segment font */
enum {
    CH_0 = 0, CH_1, CH_2, CH_3, CH_4, CH_5, CH_6, CH_7, CH_8, CH_9,
    CH_SPACE,
    CH_DEG,     /* ° */
    CH_S,       /* S (same as 5) */
    CH_L,       /* L */
    CH_o,       /* o */
    CH_n,       /* n */
    CH_C,       /* C */
    CH_A,       /* A */
    CH_r,       /* r */
    CH_d,       /* d */
    CH_y,       /* y */
    CH_t,       /* t */
    CH_F,       /* F */
    CH_E,       /* E */
    CH_h,       /* h */
    CH_P,       /* P */
    CH_b,       /* b */
    CH_c,       /* c */
    CH_a,       /* a */
    CH_DASH,    /* - */
    CH_v        /* v */
};

void lcd_init(void);
void lcd_request_flush(void);
void lcd_service_4ms(void);

/* Zone 1: VBUS voltmeter + UP/DN trend arrows */
void lcd_update_vtrend(uint16_t vbus_mv);
void lcd_render_vbus(uint16_t vbus_mv);
void lcd_render_vbus_text(uint8_t c1, uint8_t c2, uint8_t c3);

/* Zone 2: Current ammeter + periodic integer temperature / Err */
void lcd_render_curr(uint16_t curr_ma, int16_t temp_c10, uint8_t ntc_stat, uint8_t show_temp);
void lcd_render_curr_text(uint8_t c1, uint8_t c2, uint8_t c3);

/* Zone 3: Bottom 5-digit accumulator C1..C5 + mAh + intro marquee */
void lcd_render_acc(uint8_t mode, uint8_t blink_dot);
void lcd_render_acc_text(uint8_t c2, uint8_t c3, uint8_t c4, uint8_t c5);

/* Zone 4: Right single-digit mode indicator (M1) */
void lcd_render_mode(uint8_t mode);

#endif /* HT1621_H */
