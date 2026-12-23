#pragma once
/* Gemeinsame Schnittstelle zwischen Sender-Kern (main.cpp) und Display-Oberflaeche (ui.cpp) */
#include <stdint.h>
enum { M_CARRIER = 0, M_CW, M_USB, M_FM, M_BAKE, M_N };
typedef struct { uint32_t f_khz; int mode, src, amp, dev, tone, maxs, wpm, inv, corr, sr_ks; char text[84]; } cfg_t;
extern cfg_t g;
extern volatile bool g_tx;
extern volatile uint32_t g_tx_start_ms;
bool app_cmd(const char *line);   /* fuehrt einen Befehl wie ueber USB-Seriell aus, ohne Antwortzeilen */
void ui_start(void);
