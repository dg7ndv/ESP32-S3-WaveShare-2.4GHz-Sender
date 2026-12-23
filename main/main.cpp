/* Sender 2,4 GHz auf dem Waveshare ESP32-S3-Touch-LCD-7 (Programm 3 / app2) unter ESP-IDF: Traeger, CW, SSB, FM, Testton, CQ-Sprache.
 * Steuerung ueber USB-Seriell (Befehl "help"), gleiche Befehle wie die Arduino-Fassung; die Sender-GUI funktioniert unveraendert.
 * Funkteil (init/tune): rf_s3.c der IZ7PDX-Bake, GPL-3.0. Senden ohne Freigabe, mit Zeitlimit (maxs). DG7NDV */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "soc/rtc_cntl_reg.h"
#include <strings.h>
#include "app.h"
extern "C" {
#include "rf_s3.h"
#include "rf_ws.h"
}
#include "voice_cq.h"

static const char *MODE_CMD[M_N] = {"carrier", "cw", "usb", "fm", "bake"};
#define AMP_MAX 430

cfg_t g = {2401000, M_CARRIER, 0, 100, 3000, 1000, 60, 15, 0, 0, 500, "CQ CQ CQ DE DG7NDV JN59MH K"};
static volatile bool g_start = false, g_stop = false;
volatile bool g_tx = false;
volatile uint32_t g_tx_start_ms = 0;
static bool g_quiet = false;
#define RESP(...) do { if (!g_quiet) printf(__VA_ARGS__); } while (0)
static volatile uint32_t g_pos = 0;

static void cfg_save(void) { nvs_handle_t h; if (nvs_open("sender", NVS_READWRITE, &h) == ESP_OK) { nvs_set_blob(h, "cfg", &g, sizeof g); nvs_commit(h); nvs_close(h); } }
static void cfg_load(void)
{
    nvs_handle_t h; cfg_t t; size_t n = sizeof t;
    if (nvs_open("sender", NVS_READONLY, &h) == ESP_OK) { if (nvs_get_blob(h, "cfg", &t, &n) == ESP_OK && n == sizeof t) g = t; nvs_close(h); }
    g.text[sizeof g.text - 1] = 0;
    if (g.f_khz < PDX_RF_FMIN_KHZ || g.f_khz > PDX_RF_FMAX_KHZ) g.f_khz = 2401000;
    if (g.mode < 0 || g.mode >= M_N) g.mode = 0;
    if (g.amp < 1 || g.amp > AMP_MAX) g.amp = 100;
    if (g.maxs < 1 || g.maxs > 3600) g.maxs = 60;
}

static void tune(void) { pdx_rf_tune((uint32_t)(((int64_t)g.f_khz * 1000 + g.corr + 500) / 1000)); }

static const char *morse(char c)
{
    switch (toupper((unsigned char)c)) {
    case 'A': return ".-";   case 'B': return "-..."; case 'C': return "-.-."; case 'D': return "-..";  case 'E': return ".";
    case 'F': return "..-."; case 'G': return "--.";  case 'H': return "...."; case 'I': return "..";   case 'J': return ".---";
    case 'K': return "-.-";  case 'L': return ".-.."; case 'M': return "--";   case 'N': return "-.";   case 'O': return "---";
    case 'P': return ".--."; case 'Q': return "--.-"; case 'R': return ".-.";  case 'S': return "...";  case 'T': return "-";
    case 'U': return "..-";  case 'V': return "...-"; case 'W': return ".--";  case 'X': return "-..-"; case 'Y': return "-.--";
    case 'Z': return "--.."; case '0': return "-----"; case '1': return ".----"; case '2': return "..---"; case '3': return "...--";
    case '4': return "....-"; case '5': return "....."; case '6': return "-...."; case '7': return "--..."; case '8': return "---..";
    case '9': return "----."; case '/': return "-..-."; case '?': return "..--.."; case '.': return ".-.-.-"; case ',': return "--..--";
    case '=': return "-...-";
    }
    return NULL;
}

/* Audio im PSRAM: A = Audio, H = Hilbert; A2/H2 fuer SSB auf die Huellkurve normiert */
static int16_t *bA, *bH, *bA2, *bH2;
static uint32_t bN;
static void audio_free(void) { free(bA); free(bH); free(bA2); free(bH2); bA = bH = bA2 = bH2 = NULL; bN = 0; }
static int16_t *pmalloc(size_t n) { return (int16_t *)heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static bool audio_prep(bool voice)
{
    audio_free();
    bN = voice ? VOICE_CQ_N : 8000;
    bA = pmalloc(bN * 2); bH = pmalloc(bN * 2); bA2 = pmalloc(bN * 2); bH2 = pmalloc(bN * 2);
    if (!bA || !bH || !bA2 || !bH2) { audio_free(); return false; }
    if (!voice) {
        for (uint32_t n = 0; n < bN; n++) {
            const float ph = 6.2831853f * (float)g.tone * n / 8000.0f;
            bA[n] = (int16_t)(32000.0f * sinf(ph)); bH[n] = (int16_t)(-32000.0f * cosf(ph));
        }
    } else {
        int peak = 1;
        for (uint32_t n = 0; n < bN; n++) { int v = abs((int)VOICE_CQ[n]); if (v > peak) peak = v; }
        for (uint32_t n = 0; n < bN; n++) bA[n] = (int16_t)((int32_t)VOICE_CQ[n] * 31000 / peak);
        enum { K = 31 };
        float hk[2 * K + 1];
        for (int k = -K; k <= K; k++) hk[k + K] = (k & 1) ? (2.0f / (3.14159265f * k)) * (0.54f + 0.46f * cosf(3.14159265f * k / (K + 1))) : 0.0f;
        for (uint32_t n = 0; n < bN; n++) {
            float acc = 0;
            for (int k = -K; k <= K; k++) {
                if (!(k & 1)) continue;
                const int64_t i = (int64_t)n - k;
                if (i < 0 || i >= (int64_t)bN) continue;
                acc += hk[k + K] * bA[i];
            }
            bH[n] = (int16_t)acc;
        }
    }
    float env = 1;
    for (uint32_t n = 0; n < bN; n++) { float e = sqrtf((float)bA[n] * bA[n] + (float)bH[n] * bH[n]); if (e > env) env = e; }
    const float gain = 32000.0f / env;
    for (uint32_t n = 0; n < bN; n++) { bA2[n] = (int16_t)(bA[n] * gain); bH2[n] = (int16_t)(bH[n] * gain); }
    return true;
}

static bool IRAM_ATTR bake_abort(void) { return g_stop; }
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static uint32_t max_ms(void) { return (uint32_t)g.maxs * 1000u; }

static void wait_ms(uint32_t ms, uint32_t t0)
{
    const uint32_t t = now_ms();
    while (!g_stop && now_ms() - t < ms && now_ms() - t0 < max_ms()) vTaskDelay(1);
}

static void run_tx(void)
{
    const int amp = g.amp;
    g_tx = true; g_tx_start_ms = now_ms(); ws_lag_max = 0; ws_late = 0;
    printf("TX START %.3f MHz %s amp %d max %d s\n", g.f_khz / 1000.0, MODE_CMD[g.mode], amp, g.maxs);
    tune();
    const uint32_t t0 = now_ms();
    if (g.mode == M_BAKE) {
        pdx_rf_tx_qpsk(amp, (uint32_t)g.sr_ks * 1000u, 0, 0, max_ms(), bake_abort);
    } else if (g.mode == M_CARRIER || g.mode == M_CW) {
        ws_tx_begin(true);
        const uint32_t on = pdx_rf_dac_word(amp, 0), off = pdx_rf_dac_word(0, 0);
        if (g.mode == M_CARRIER) {
            ws_dac_word(on);
            while (!g_stop && now_ms() - t0 < max_ms()) vTaskDelay(pdMS_TO_TICKS(10));
        } else {
            const uint32_t dit = 1200u / (uint32_t)g.wpm;
            while (!g_stop && now_ms() - t0 < max_ms()) {
                for (size_t i = 0; i < strlen(g.text) && !g_stop && now_ms() - t0 < max_ms(); i++) {
                    const char c = g.text[i];
                    if (c == ' ') { wait_ms(dit * 4, t0); continue; }
                    const char *m = morse(c);
                    if (!m) continue;
                    for (const char *p = m; *p && !g_stop; p++) {
                        ws_dac_word(on); wait_ms(*p == '.' ? dit : dit * 3, t0);
                        ws_dac_word(off); wait_ms(dit, t0);
                    }
                    wait_ms(dit * 2, t0);
                }
                wait_ms(dit * 20, t0);
            }
        }
        ws_tx_end(false);
    } else {
        const bool voice = (g.src == 1);
        if (!audio_prep(voice)) {
            RESP("ERR kein Speicher fuer Audio\n");
        } else {
            const int qs = g.inv ? -1 : 1;
            const int32_t dev_step = (int32_t)((double)g.dev * 4294967296.0 / 192000.0);
            ws_lut_build(amp);
            const uint32_t max_samples = (uint32_t)((uint64_t)max_ms() * 192000u / 1000u);
            ws_tx_begin(false);
            if (g.mode == M_FM) ws_play(1, bA, bA, bN, !voice, amp, dev_step, 1, max_samples, &g_stop, &g_pos);
            else                ws_play(0, bA2, bH2, bN, !voice, amp, 0, qs, max_samples, &g_stop, &g_pos);
            ws_tx_end(true);
            audio_free();
        }
    }
    g_tx = false; g_stop = false;
    printf("TX ENDE %.1f s (Abtast-Verspaetung max %u Zyklen, spaet %u)\n", (now_ms() - t0) / 1000.0, (unsigned)ws_lag_max, (unsigned)ws_late);
}

static void tx_task(void *arg)
{
    for (;;) {
        if (g_start) { g_start = false; g_stop = false; run_tx(); }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void print_status(void)
{
    printf("STATUS freq=%.3f MHz mode=%s src=%s amp=%d dev=%d tone=%d max=%d s wpm=%d inv=%d corr=%d Hz sr=%d armed=1 tx=%d text=\"%s\"\n",
           g.f_khz / 1000.0, MODE_CMD[g.mode], g.src ? "cq" : "tone", g.amp, g.dev, g.tone, g.maxs, g.wpm, g.inv, g.corr, g.sr_ks, g_tx ? 1 : 0, g.text);
}

static bool to_app(int n)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, (esp_partition_subtype_t)(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + n), NULL);
    if (!p || esp_ota_set_boot_partition(p) != ESP_OK) return false;
    RESP("OK\n"); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(200)); esp_restart();
    return true;
}

static void cmd_line(char *l)
{
    while (*l == ' ') l++;
    size_t n = strlen(l); while (n && (l[n - 1] == ' ' || l[n - 1] == '\r')) l[--n] = 0;
    if (!n) return;
    char *a = strchr(l, ' '); if (a) { *a++ = 0; while (*a == ' ') a++; } else a = l + strlen(l);
    for (char *p = l; *p; p++) *p = (char)tolower((unsigned char)*p);
    const char *c = l;
    if (!strcmp(c, "help")) {
        printf("Befehle: status | freq <MHz> | mode carrier|cw|ssb|fm|bake | src tone|cq | tone <Hz> | amp <1..430> | dev <Hz> | maxs <s> |\n");
        printf("         wpm <5..40> | sr <kS/s> | text <Text> | inv 0|1 | corr <Hz> | tx | stop | monitor | spektrum | diag | dl | reboot\n");
        printf("'tx' sendet sofort, Ende nach 'maxs' Sekunden oder 'stop'. Nach jedem Befehl: OK oder ERR.\n");
        return;
    }
    if (!strcmp(c, "status")) { print_status(); return; }
    if (!strcmp(c, "freq")) {
        double v = atof(a); if (v > 100000) v /= 1000.0; uint32_t k = (uint32_t)lround(v * 1000.0);
        if (k < PDX_RF_FMIN_KHZ || k > PDX_RF_FMAX_KHZ) { RESP("ERR Frequenz 2300..2450 MHz\n"); return; }
        if (g_tx) { RESP("ERR sendet gerade\n"); return; }
        g.f_khz = k; tune(); cfg_save();
    } else if (!strcmp(c, "mode")) {
        for (char *p = a; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (!strcmp(a, "ssb")) strcpy(a, "usb");
        int m = -1; for (int i = 0; i < M_N; i++) if (!strcmp(a, MODE_CMD[i])) m = i;
        if (m < 0 || g_tx) { RESP("ERR mode carrier|cw|ssb|fm|bake\n"); return; }
        g.mode = m; cfg_save();
    } else if (!strcmp(c, "src")) {
        if (!strcasecmp(a, "tone")) g.src = 0; else if (!strcasecmp(a, "cq")) g.src = 1; else { RESP("ERR src tone|cq\n"); return; }
        cfg_save();
    } else if (!strcmp(c, "tone")) { int v = atoi(a); if (v < 100 || v > 3500) { RESP("ERR tone 100..3500\n"); return; } g.tone = v; cfg_save(); }
    else if (!strcmp(c, "amp")) { int v = atoi(a); if (v < 1 || v > AMP_MAX) { RESP("ERR amp 1..430\n"); return; } g.amp = v; cfg_save(); }
    else if (!strcmp(c, "dev")) { int v = atoi(a); if (v < 200 || v > 12000) { RESP("ERR dev 200..12000\n"); return; } g.dev = v; cfg_save(); }
    else if (!strcmp(c, "maxs")) { int v = atoi(a); if (v < 1 || v > 3600) { RESP("ERR maxs 1..3600\n"); return; } g.maxs = v; cfg_save(); }
    else if (!strcmp(c, "wpm")) { int v = atoi(a); if (v < 5 || v > 40) { RESP("ERR wpm 5..40\n"); return; } g.wpm = v; cfg_save(); }
    else if (!strcmp(c, "sr")) { int v = atoi(a); if (v < 33 || v > 1000) { RESP("ERR sr 33..1000 (kS/s)\n"); return; } g.sr_ks = v; cfg_save(); }
    else if (!strcmp(c, "inv")) { g.inv = atoi(a) ? 1 : 0; cfg_save(); }
    else if (!strcmp(c, "corr")) { g.corr = atoi(a); if (!g_tx) tune(); cfg_save(); }
    else if (!strcmp(c, "text")) {
        if (!*a || strlen(a) > 80) { RESP("ERR text 1..80 Zeichen\n"); return; }
        for (char *p = a; *p; p++) *p = (char)toupper((unsigned char)*p);
        strncpy(g.text, a, sizeof g.text - 1); cfg_save();
    } else if (!strcmp(c, "arm") || !strcmp(c, "disarm")) { }
    else if (!strcmp(c, "tx")) { if (g_tx || g_start) { RESP("ERR sendet schon\n"); return; } g_start = true; }
    else if (!strcmp(c, "stop")) { g_stop = true; }
    else if (!strcmp(c, "monitor")) { if (!to_app(0)) { RESP("ERR app0 leer\n"); return; } return; }
    else if (!strcmp(c, "spektrum")) { if (!to_app(1)) { RESP("ERR app1 leer\n"); return; } return; }
    else if (!strcmp(c, "diag")) { void **f = ws_phyfuns(); printf("diag IDF %s g_phyFuns=%p [47]=%p\n", esp_get_idf_version(), (void *)f, f ? f[47] : NULL); return; }
    else if (!strcmp(c, "dl")) { if (g_tx) { RESP("ERR sendet gerade\n"); return; } printf("-> Download-Modus\n"); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(300));
        REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT); esp_restart(); }
    else if (!strcmp(c, "reboot")) { RESP("OK\n"); fflush(stdout); vTaskDelay(pdMS_TO_TICKS(100)); esp_restart(); }
    else { RESP("ERR unbekannt (help)\n"); return; }
    RESP("OK\n");
}

static void console_task(void *arg)
{
    char line[160]; size_t len = 0;
    for (;;) {
        int ch = getchar();
        if (ch == EOF) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (ch == '\n') { line[len] = 0; len = 0; cmd_line(line); }
        else if (len < sizeof line - 1) line[len++] = (char)ch;
    }
}

bool app_cmd(const char *line)
{
    char b[160]; strncpy(b, line, sizeof b - 1); b[sizeof b - 1] = 0;
    g_quiet = true; cmd_line(b); g_quiet = false;
    return true;
}

extern "C" void app_main(void)
{
    esp_ota_mark_app_valid_cancel_rollback();   /* sonst springt der Arduino-Bootloader bei jedem Neustart auf den alten Platz (Rueckfall) zurueck */
    ui_start();              /* zuerst: das Display braucht einen freien Interrupt, den das WLAN sonst belegt */
    pdx_rf_init();           /* startet auch NVS */
    cfg_load();
    tune();
    xTaskCreatePinnedToCore(tx_task, "tx", 8192, NULL, 3, NULL, 1);   /* Kern 1: die Sendeschleife sperrt dort die Interrupts */
    printf("\nSender 2,4 GHz DG7NDV (IDF) bereit - 'help' zeigt die Befehle\n");
    xTaskCreatePinnedToCore(console_task, "console", 6144, NULL, 4, NULL, 0);
}
