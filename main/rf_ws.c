/* Modulator-Teile des Waveshare-Senders (DG7NDV). Funkteil (init/tune) aus rf_s3.c der IZ7PDX-Bake, GPL-3.0.
 * Register und Ablauf wie in rf_s3.c: Sender fest ein (g_phyFuns[47]), I/Q-DAC 0x60033D64, Bank 0x3FCD0000, Bankzuordnung 0x600C101C. */
#include <math.h>
#include "esp_cpu.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rf_s3.h"
#include "rf_ws.h"

extern void rom_pbus_workmode(void);
extern void rom_pbus_xpd_rx_on(unsigned);
extern void rom_pbus_xpd_tx_off(void);
extern void rom_set_rxclk_en(unsigned);
extern void force_rx_gain(unsigned, unsigned, unsigned);
extern void txcal_work_mode(void);
extern void **g_phyFuns;

#define DAC_CTRL   0x60033D64u
#define DAC_BUF    ((volatile uint32_t *)0x3fcd0000)
#define SRAM_OWNER 0x600c101cu
#define CPU_HZ     240000000u
#define FS         192000u

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t owner0;
volatile uint32_t ws_lag_max, ws_late;

static inline uint32_t rd(uint32_t a) { return *(volatile uint32_t *)a; }
static inline void wr(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static void phy_txforce(int on) { ((void (*)(int))g_phyFuns[47])(on); }
void **ws_phyfuns(void) { return g_phyFuns; }
void ws_dac_word(uint32_t w) { DAC_BUF[0] = w; }

static void rx_idle(void)
{
    rom_pbus_workmode();
    rom_pbus_xpd_tx_off();
    rom_pbus_xpd_rx_on(1);
    rom_set_rxclk_en(1);
    force_rx_gain(0, 40, 0);
}

void ws_tx_begin(bool exit_critical)
{
    owner0 = rd(SRAM_OWNER);
    phy_txforce(1);
    esp_rom_delay_us(3000);
    DAC_BUF[0] = 0;
    taskENTER_CRITICAL(&mux);
    wr(SRAM_OWNER, (owner0 & ~0xFu) | 4u);
    __asm__ volatile("memw" ::: "memory");
    wr(DAC_CTRL, rd(DAC_CTRL) & ~(1u << 31));
    wr(DAC_CTRL, 0x80000u | 1u);
    wr(DAC_CTRL, 0x80000u | 1u | (1u << 31));
    if (exit_critical) taskEXIT_CRITICAL(&mux);
}

void ws_tx_end(bool in_critical)
{
    if (!in_critical) taskENTER_CRITICAL(&mux);
    DAC_BUF[0] = 0;
    wr(DAC_CTRL, rd(DAC_CTRL) & ~(1u << 31));
    wr(SRAM_OWNER, owner0);
    taskEXIT_CRITICAL(&mux);
    phy_txforce(0);
    txcal_work_mode();
    rx_idle();
}

static DRAM_ATTR int16_t cos_lut[1024];
void ws_lut_build(int amp) { for (int k = 0; k < 1024; k++) cos_lut[k] = (int16_t)lroundf(amp * cosf(6.2831853f * k / 1024.0f)); }

IRAM_ATTR __attribute__((noinline)) uint32_t ws_play(int mode, const int16_t *A, const int16_t *H, uint32_t N, bool loop, int amp,
                                                      int32_t dev_step, int qsign, uint32_t max_samples, volatile bool *stop,
                                                      volatile uint32_t *pos_out)
{
    const uint32_t period = CPU_HZ / FS;
    enum { R = 24 };
    uint32_t tn = esp_cpu_get_cycle_count() + 2000u, s = 0, ph = 0, n = 0, chunk = 0;
    while (s < max_samples && !*stop) {
        const int a0 = A[n], h0 = H[n];
        uint32_t n1 = n + 1;
        if (n1 >= N) n1 = loop ? 0 : n;
        const int a1 = A[n1], h1 = H[n1];
        for (int r = 0; r < R; r++) {
            const int ai = (a0 * (R - r) + a1 * r) / R;
            uint32_t w;
            if (mode == 0) {
                const int hi = (h0 * (R - r) + h1 * r) / R;
                w = pdx_rf_dac_word((amp * ai) >> 15, (qsign * amp * hi) >> 15);
            } else {
                ph += (uint32_t)(int32_t)(((int64_t)dev_step * ai) >> 15);
                const uint32_t idx = ph >> 22;
                w = pdx_rf_dac_word(cos_lut[idx], cos_lut[(idx - 256u) & 1023u]);
            }
            while ((int32_t)(esp_cpu_get_cycle_count() - tn) < 0) {}
            DAC_BUF[0] = w;
            { const uint32_t lag = esp_cpu_get_cycle_count() - tn; if (lag > ws_lag_max) ws_lag_max = lag; if (lag > period / 4u) ws_late++; }
            tn += period;
        }
        s += R;
        if (++n >= N) { if (!loop) break; n = 0; }
        chunk += R;
        if (chunk >= FS / 10) {
            chunk = 0;
            *pos_out = n;
            taskEXIT_CRITICAL(&mux);
            taskENTER_CRITICAL(&mux);
            tn = esp_cpu_get_cycle_count() + 2000u;
        }
    }
    *pos_out = n;
    return s;
}
