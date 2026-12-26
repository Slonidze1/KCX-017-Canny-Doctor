#ifndef MEAS_H
#define MEAS_H

#include <stdint.h>
#include "config.h"

/* Sensor status codes */
#define NTC_STAT_OK         0
#define NTC_STAT_SHORT      1
#define NTC_STAT_OPEN       2

/* Live telemetry & accumulators */
extern uint16_t tel_vbus_mv;
extern uint16_t tel_curr_ma;
extern uint32_t tel_pwr_mw;
extern int16_t  tel_temp_c10;
extern uint8_t  ntc_status;

extern uint32_t acc_mwh;
extern uint32_t acc_mah;
extern uint32_t acc_sec;

/* Cable resistance delta-test state (RAM only) */
extern uint8_t  cable_mode;
extern uint8_t  cable_ref_set;
extern uint32_t cable_ref_mohm;

void meas_init(void);
void meas_process_4ms(void);
void meas_calibrate_zero(void);
void meas_reset_counters(void);
void meas_save_ring_if_dirty(void);
void meas_set_ntc_support(uint8_t en);
void meas_set_save_mode_en(uint8_t en);
void meas_notify_mode_changed(void);
void meas_save_mode_if_dirty(uint8_t mode);
uint8_t meas_capture_cable_ref(void);
void meas_exit_cable_mode(void);

#endif /* MEAS_H */
