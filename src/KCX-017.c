#include <iostm8s903f3.h>
#include <intrinsics.h>
#include <stdint.h>
#include "config.h"
#include "ht1621.h"
#include "meas.h"

#define BTN_PRESSED()       (!(PB_IDR & (1 << 5)))

#define BTN_NONE            0
#define BTN_SHORT           1
#define BTN_LONG            2
#define BTN_TRIPLE          3

#define BL_STATE_HIGH       0
#define BL_STATE_MED        1
#define BL_STATE_LOW        2

static volatile uint8_t flag_4ms   = 0;
static uint8_t          bl_state   = BL_STATE_HIGH;
static uint16_t         idle_sec   = 0;
static uint8_t          prev_load  = 0;
static uint8_t          acc_mode   = MODE_E;
static uint8_t          temp_cycle = 0;
static uint8_t          sec_blink  = 1;

/* Marquee: "    CAnnY doctor bY Slon 2026    " (33 chars -> 30 frames of 4 digits) */
static const uint8_t intro_msg[] = {
    CH_SPACE, CH_SPACE, CH_SPACE, CH_SPACE,
    CH_C, CH_A, CH_n, CH_n, CH_y, CH_SPACE,
    CH_d, CH_o, CH_c, CH_t, CH_o, CH_r, CH_SPACE,
    CH_b, CH_y, CH_SPACE,
    CH_S, CH_L, CH_o, CH_n, CH_SPACE,
    CH_2, CH_0, CH_2, CH_6,
    CH_SPACE, CH_SPACE, CH_SPACE, CH_SPACE
};

static void clk_init(void) {
    CLK_CKDIVR = 0x10;              /* HSI 16 MHz / 4 = 4.000 MHz */
}

static void gpio_init(void) {
    PB_DDR_DDR5 = 0;                /* PB5 floating input */
    PB_CR1_C15  = 0;
}

static void bl_pwm_init(void) {
    PA_DDR_DDR3  = 1;
    PA_CR1_C13   = 1;

    TIM5_PSCR    = 0x04;            /* /16 -> 250 kHz */
    TIM5_ARRH    = 0;
    TIM5_ARRL    = 249;             /* 1.000 kHz PWM */
    TIM5_CCMR3   = 0x68;
    TIM5_CCER2   = 0x01;
    TIM5_CCR3H   = 0;
    TIM5_CCR3L   = BL_PWM_HIGH;
    TIM5_EGR_UG  = 1;
    TIM5_CR1_CEN = 1;
}

static void bl_set_pwm(uint8_t duty) {
    TIM5_CCR3H = 0;
    TIM5_CCR3L = duty;
}

static void bl_wake(void) {
    idle_sec = 0;
    if (bl_state != BL_STATE_HIGH) {
        bl_state = BL_STATE_HIGH;
        bl_set_pwm(BL_PWM_HIGH);
    }
}

static void tim6_init(void) {
    TIM6_PSCR    = 0x06;            /* /64 -> 62.5 kHz */
    TIM6_ARR     = 249;             /* 4.000 ms tick */
    TIM6_IER_UIE = 1;
    TIM6_CR1_CEN = 1;
}

#pragma vector = TIM6_OVR_UIF_vector
__interrupt void tim6_isr(void) {
    TIM6_SR_UIF = 0;
    flag_4ms = 1;
    lcd_service_4ms();
}

static uint8_t scan_button(void) {
    static uint8_t  deb_cnt    = 0;
    static uint8_t  last_raw   = 0;
    static uint8_t  pressed    = 0;
    static uint16_t hold_cnt   = 0;
    static uint8_t  long_sent  = 0;
    static uint8_t  click_cnt  = 0;
    static uint8_t  click_win  = 0;

    if (click_win > 0) {
        click_win--;
        if (click_win == 0) {
            click_cnt = 0;
        }
    }

    uint8_t raw = BTN_PRESSED() ? 1 : 0;

    if (raw != last_raw) {
        last_raw = raw;
        deb_cnt = 0;
        return BTN_NONE;
    }

    if (deb_cnt < 6) {
        deb_cnt++;
        return BTN_NONE;
    }

    if (raw) {
        pressed = 1;
        if (hold_cnt < 1000) hold_cnt++;
        if (hold_cnt == 250 && !long_sent) {
            long_sent = 1;
            click_cnt = 0;
            click_win = 0;
            return BTN_LONG;
        }
    } else if (pressed) {
        uint8_t ev = BTN_NONE;
        if (!long_sent) {
            click_cnt++;
            click_win = 150;        /* 150 * 4 ms = 600 ms window for multi-click */
            if (click_cnt >= 3) {
                click_cnt = 0;
                click_win = 0;
                ev = BTN_TRIPLE;
            } else {
                ev = BTN_SHORT;
            }
        }
        pressed = 0;
        hold_cnt = 0;
        long_sent = 0;
        return ev;
    }

    return BTN_NONE;
}

static uint8_t is_temp_slot_active(void) {
    return (NTC_SUPPORT && !cable_mode && (acc_mode != MODE_C) && (temp_cycle >= 8)) ? 1 : 0;
}

static void refresh_all_zones(void) {
    uint8_t disp_mode = cable_mode ? MODE_CABLE : acc_mode;
    lcd_render_vbus(tel_vbus_mv);
    lcd_render_curr(tel_curr_ma, tel_temp_c10, ntc_status, is_temp_slot_active());
    lcd_render_acc(disp_mode, sec_blink);
    lcd_render_mode(disp_mode);
}

static void run_intro_marquee(void) {
    uint8_t step_ticks = INTRO_STEP_4MS;
    if (step_ticks == 0) return;

    uint8_t pos = 0;
    uint8_t cnt = step_ticks;

    while (pos <= (sizeof(intro_msg) - 4)) {
        if (flag_4ms) {
            flag_4ms = 0;
            if (scan_button() == BTN_SHORT) break;

            if (++cnt >= step_ticks) {
                cnt = 0;
                lcd_render_acc_text(intro_msg[pos], intro_msg[pos + 1],
                                    intro_msg[pos + 2], intro_msg[pos + 3]);
                lcd_request_flush();
                pos++;
            }
        }
    }
}

static void wait_button_release(void) {
    while (BTN_PRESSED()) {
        if (flag_4ms) flag_4ms = 0;
    }

    for (uint8_t i = 0; i < 10; i++) {
        while (!flag_4ms);
        flag_4ms = 0;
        (void)scan_button();
    }
}
static void run_service_menu(void) {
    uint16_t ticks = 0;
    uint8_t  blink = 0;
    uint8_t  ntc_en = NTC_SUPPORT ? 1 : 0;
    uint8_t  save_en = SAVE_MODE_EN ? 1 : 0;

    /* Stage 1: "CAL" + blinking "bSy" for 3.5s warm-up -> zero cal -> steady "rdy" */
    lcd_render_vbus_text(CH_C, CH_A, CH_L);

    while (ticks < 875) {
        if (flag_4ms) {
            flag_4ms = 0;
            if ((ticks % 62) == 0) {
                blink ^= 1;
                if (blink) lcd_render_curr_text(CH_b, CH_S, CH_y);
                else       lcd_render_curr_text(CH_SPACE, CH_SPACE, CH_SPACE);
                lcd_request_flush();
            }
            ticks++;
        }
    }

    meas_calibrate_zero();
    lcd_render_curr_text(CH_r, CH_d, CH_y);
    lcd_request_flush();
    wait_button_release();

    /* Stage 2: "t°C" + "0n"/"0FF" (short click toggles, 1.0s long press saves & advances) */
    lcd_render_vbus_text(CH_t, CH_DEG, CH_C);
    if (ntc_en) lcd_render_curr_text(CH_0, CH_n, CH_SPACE);
    else        lcd_render_curr_text(CH_0, CH_F, CH_F);
    lcd_request_flush();

    while (1) {
        if (flag_4ms) {
            flag_4ms = 0;
            uint8_t btn = scan_button();

            if (btn == BTN_SHORT) {
                ntc_en ^= 1;
                if (ntc_en) lcd_render_curr_text(CH_0, CH_n, CH_SPACE);
                else        lcd_render_curr_text(CH_0, CH_F, CH_F);
                lcd_request_flush();
            } else if (btn == BTN_LONG) {
                meas_set_ntc_support(ntc_en);
                break;
            }
        }
    }

    /* Immediately switch display to Stage 3 BEFORE waiting for button release */
    lcd_render_vbus_text(CH_P, CH_A, CH_r);
    lcd_render_acc_text(CH_S, CH_A, CH_v, CH_E);
    if (save_en) lcd_render_curr_text(CH_0, CH_n, CH_SPACE);
    else         lcd_render_curr_text(CH_0, CH_F, CH_F);
    lcd_request_flush();
    wait_button_release();

    /* Stage 3: Top "PAr" + "0n"/"0FF", Bottom "SAvE" (mode persistence across power cycles) */
    while (1) {
        if (flag_4ms) {
            flag_4ms = 0;
            uint8_t btn = scan_button();

            if (btn == BTN_SHORT) {
                save_en ^= 1;
                if (save_en) lcd_render_curr_text(CH_0, CH_n, CH_SPACE);
                else         lcd_render_curr_text(CH_0, CH_F, CH_F);
                lcd_request_flush();
            } else if (btn == BTN_LONG) {
                meas_set_save_mode_en(save_en);
                break;
            }
        }
    }

    if (!ntc_en && acc_mode == MODE_C) {
        acc_mode = MODE_E;
    }

    /* Immediately switch to live telemetry so user sees settings are saved */
    refresh_all_zones();
    lcd_request_flush();
    wait_button_release();
}


static void handle_button(uint8_t btn) {
    if (btn == BTN_NONE) return;

    if (bl_state != BL_STATE_HIGH) {
        bl_wake();
        return;
    }
    idle_sec = 0;

    if (cable_mode) {
        if (btn == BTN_SHORT) {
            if (!cable_ref_set) {
                (void)meas_capture_cable_ref();
            } else {
                meas_exit_cable_mode();
            }
        } else if (btn == BTN_LONG || btn == BTN_TRIPLE) {
            meas_exit_cable_mode();
        }
        refresh_all_zones();
        lcd_request_flush();
        return;
    }

    uint8_t max_modes = NTC_SUPPORT ? 6 : 5;

    if (btn == BTN_TRIPLE) {
        /* Undo the 2 mode steps made by the first two clicks of the triple-click */
        acc_mode = (acc_mode + max_modes - (2 % max_modes)) % max_modes;
        cable_mode = 1;
        cable_ref_set = 0;
        cable_ref_mohm = 0;
        meas_notify_mode_changed();
        refresh_all_zones();
        lcd_request_flush();
    } else if (btn == BTN_SHORT) {
        acc_mode++;
        if (acc_mode >= max_modes) acc_mode = MODE_E;
        meas_notify_mode_changed();
        temp_cycle = 0;
        refresh_all_zones();
        lcd_request_flush();
    } else if (btn == BTN_LONG) {
        meas_reset_counters();
        refresh_all_zones();
        lcd_request_flush();
    }
}

void main(void) {
    uint8_t tick_64ms = 0;
    uint8_t tick_250  = 0;
    uint8_t trend_sec = 0;
    uint8_t save_sec  = 0;

    clk_init();
    gpio_init();
    bl_pwm_init();
    lcd_init();
    meas_init();
    tim6_init();

    if (SAVE_MODE_EN) {
        uint8_t max_modes = NTC_SUPPORT ? 6 : 5;
        if (SAVED_MODE < max_modes) {
            acc_mode = SAVED_MODE;
        }
    }

    __enable_interrupt();

    if (BTN_PRESSED()) {
        run_service_menu();
    } else {
        run_intro_marquee();
    }

    refresh_all_zones();
    lcd_request_flush();

    while (1) {
        if (flag_4ms) {
            flag_4ms = 0;
            meas_process_4ms();

            if (++tick_64ms >= 16) {
                tick_64ms = 0;
                refresh_all_zones();
            }

            uint8_t btn = scan_button();
            if (btn != BTN_NONE) handle_button(btn);

            if (++tick_250 >= 250) {
                tick_250 = 0;
                sec_blink ^= 1;

                if (++temp_cycle >= 10) temp_cycle = 0;

                if (++save_sec >= 10) {
                    save_sec = 0;
                    meas_save_ring_if_dirty();
                    meas_save_mode_if_dirty(acc_mode);
                }

                if (++trend_sec >= 2) {
                    trend_sec = 0;
                    lcd_update_vtrend(tel_vbus_mv);
                }

                uint8_t has_load = (tel_curr_ma > 0) ? 1 : 0;
                if (has_load != prev_load) bl_wake();
                prev_load = has_load;

                if (idle_sec < 0xFFFF) idle_sec++;

                if (idle_sec >= BL_SLEEP_SEC && bl_state != BL_STATE_LOW) {
                    bl_state = BL_STATE_LOW;
                    bl_set_pwm(BL_PWM_LOW);
                } else if (idle_sec >= BL_DIM_SEC && bl_state == BL_STATE_HIGH) {
                    bl_state = BL_STATE_MED;
                    bl_set_pwm(BL_PWM_MED);
                }
            }
        }
    }
}
