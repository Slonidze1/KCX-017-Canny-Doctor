#include "config.h"

/* Lined up sequentially starting at EEPROM 0x4000 by IAR linker */
__root __eeprom uint8_t  NTC_SUPPORT    = 0;        /* 0 = Disabled, 1 = Enabled */
__root __eeprom uint16_t NTC_BETA       = 3950;     /* NTC Beta parameter */

//__root __eeprom uint16_t cal_v_mul16    = 11511;    /* 3.0V ref, 7.6667 divider */

__root __eeprom uint16_t cal_v_mul16    = 11606;    /* Calibrated: 5026 mV actual vs 4985 mV raw */
__root __eeprom uint16_t cal_i_mul16    = 2709;     /* Calibrated: 540 mA actual vs 570 mA raw */

//__root __eeprom uint16_t cal_i_mul16    = 2860;     /* 3.0V ref, 25 mOhm, Ku=21 */
__root __eeprom uint16_t cal_i_offset64 = 46;       /* ~2.1 mV LM358 zero offset x64 */

__root __eeprom uint8_t  BL_PWM_HIGH    = 250;      /* Active backlight PWM (0..250) */
__root __eeprom uint8_t  BL_PWM_MED     = 100;      /* Dimmed backlight PWM (0..250) */
__root __eeprom uint8_t  BL_PWM_LOW     = 25;       /* Minimum backlight PWM (0..250) */
__root __eeprom uint16_t BL_DIM_SEC     = 60;       /* High -> Med timeout (sec) */
__root __eeprom uint16_t BL_SLEEP_SEC   = 660;      /* Med -> Low timeout (sec) */

__root __eeprom uint8_t  INTRO_STEP_4MS = 40;       /* 40 * 4 ms = 160 ms per step */

__root __eeprom uint8_t  SAVE_MODE_EN   = 1;        /* 0x4011: 1 = Remember active mode */
__root __eeprom uint8_t  SAVED_MODE     = 0;        /* 0x4012: Default MODE_E (0) */
