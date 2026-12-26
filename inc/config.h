#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

/* === EEPROM Configuration & Calibration Pool === */
extern __eeprom uint8_t  NTC_SUPPORT;       /* 0 = Disabled, 1 = Enabled */
extern __eeprom uint16_t NTC_BETA;          /* NTC 10k thermistor Beta (e.g. 3435, 3950) */

extern __eeprom uint16_t cal_v_mul16;       /* VBUS scale multiplier */
extern __eeprom uint16_t cal_i_mul16;       /* Current scale multiplier */
extern __eeprom uint16_t cal_i_offset64;    /* LM358 zero offset x64 */

extern __eeprom uint8_t  BL_PWM_HIGH;       /* Active backlight PWM (0..250) */
extern __eeprom uint8_t  BL_PWM_MED;        /* Dimmed backlight PWM (0..250) */
extern __eeprom uint8_t  BL_PWM_LOW;        /* Minimum backlight PWM (0..250) */
extern __eeprom uint16_t BL_DIM_SEC;        /* High -> Med timeout (sec) */
extern __eeprom uint16_t BL_SLEEP_SEC;      /* Med -> Low timeout (sec) */

extern __eeprom uint8_t  INTRO_STEP_4MS;    /* Intro marquee step in 4ms ticks (0 = off) */

extern __eeprom uint8_t  SAVE_MODE_EN;      /* 0 = Always boot to E, 1 = Remember mode */
extern __eeprom uint8_t  SAVED_MODE;        /* Last persisted bottom-row mode */

#endif /* CONFIG_H */
