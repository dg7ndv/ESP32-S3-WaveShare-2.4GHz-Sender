#pragma once
/* Modulator-Teile des Waveshare-Senders (DG7NDV) auf dem Funkteil der IZ7PDX-Bake (rf_s3.c, GPL-3.0) */
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
#include <stdint.h>
void ws_tx_begin(bool exit_critical);
void ws_tx_end(bool in_critical);
void ws_dac_word(uint32_t w);
void ws_lut_build(int amp);
/* mode 0 = SSB (I = a, Q = +-h), 1 = FM; A/H = Audio/Hilbert 8 kHz (PSRAM), hochgerechnet auf 192 kS/s */
uint32_t ws_play(int mode, const int16_t *A, const int16_t *H, uint32_t N, bool loop, int amp, int32_t dev_step, int qsign,
                 uint32_t max_samples, volatile bool *stop, volatile uint32_t *pos_out);
extern volatile uint32_t ws_lag_max, ws_late;
void **ws_phyfuns(void);
#ifdef __cplusplus
}
#endif
