/* Display-Oberflaeche des Senders (Waveshare ESP32-S3-Touch-LCD-7, 800x480, GT911-Touch) unter ESP-IDF mit LovyanGFX.
 * Anzeige-Einrichtung nach HB9IIU (CH422G, RGB-Bus); Oberflaeche wie in der Arduino-Fassung von DG7NDV.
 * Alle Aenderungen laufen ueber app_cmd(), also ueber dieselben Befehle wie die serielle Steuerung. */
#include <stdio.h>
#include <string.h>
#include <string>
#include "esp_timer.h"
#include "esp_intr_alloc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <LovyanGFX.hpp>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_cache.h"
#include "app.h"
extern "C" {
#include "rf_ws.h"
}

#define CH422G_WR_SET 0x24
#define CH422G_WR_IO  0x38
#define CH_TP_RST     0x02
#define CH_DISP       0x04
#define CH_LCD_VDD    0x40

static lgfx::LGFX_Sprite tft;                      // Zeichenflaeche im PSRAM (LovyanGFX), wird in den Bildspeicher des IDF-RGB-Treibers kopiert
static lgfx::Touch_GT911 touch;
static esp_lcd_panel_handle_t panel = nullptr;
static uint16_t *g_fb = nullptr;

static void ch_write(uint8_t addr, uint8_t v) { auto r = lgfx::i2c::transactionWrite(0, addr, &v, 1, 400000); printf("UI: I2C 0x%02X <- 0x%02X : %s\n", addr, v, r.has_value() ? "ok" : "FEHLER"); }
static uint32_t millis32() { return (uint32_t)(esp_timer_get_time() / 1000); }

// Zeichenflaeche (Big-Endian-RGB565 von LovyanGFX) in den Bildspeicher kopieren: Bytes tauschen, Cache zurueckschreiben
static void flush() {
    if (!g_fb) return;
    const uint32_t *src = (const uint32_t *)tft.getBuffer();
    uint32_t *dst = (uint32_t *)g_fb;
    const size_t n = 800 * 480 / 2;
    for (size_t i = 0; i < n; i++) { uint32_t w = src[i]; dst[i] = ((w & 0x00FF00FFu) << 8) | ((w >> 8) & 0x00FF00FFu); }
    esp_cache_msync(g_fb, 800 * 480 * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

static void initTFT() {
    { auto r = lgfx::i2c::init(0, 8, 9); printf("UI: I2C init: %s\n", r.has_value() ? "ok" : "FEHLER"); }
    ch_write(CH422G_WR_SET, 0x01);
    vTaskDelay(pdMS_TO_TICKS(2));
    ch_write(CH422G_WR_IO, CH_LCD_VDD | CH_DISP);                 // Anzeige und Hintergrundlicht an, Touch noch im Reset
    vTaskDelay(pdMS_TO_TICKS(10));
    ch_write(CH422G_WR_IO, CH_LCD_VDD | CH_DISP | CH_TP_RST);     // Touch freigeben
    vTaskDelay(pdMS_TO_TICKS(50));
    lgfx::i2c::release(0);

    esp_lcd_rgb_panel_config_t pc = {};
    pc.clk_src = LCD_CLK_SRC_DEFAULT;
    pc.timings.pclk_hz = 14000000;
    pc.timings.h_res = 800; pc.timings.v_res = 480;
    pc.timings.hsync_pulse_width = 4; pc.timings.hsync_back_porch = 43; pc.timings.hsync_front_porch = 8;
    pc.timings.vsync_pulse_width = 4; pc.timings.vsync_back_porch = 12; pc.timings.vsync_front_porch = 8;
    pc.timings.flags.pclk_active_neg = 1;
    pc.data_width = 16; pc.in_color_format = LCD_COLOR_FMT_RGB565; pc.out_color_format = LCD_COLOR_FMT_RGB565; pc.dma_burst_size = 64; pc.num_fbs = 1; pc.bounce_buffer_size_px = 800 * 10;
    pc.hsync_gpio_num = (gpio_num_t)46; pc.vsync_gpio_num = (gpio_num_t)3; pc.de_gpio_num = (gpio_num_t)5; pc.pclk_gpio_num = (gpio_num_t)7; pc.disp_gpio_num = (gpio_num_t)-1;
    static const int pins[16] = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40};
    for (int i = 0; i < 16; i++) pc.data_gpio_nums[i] = (gpio_num_t)pins[i];
    pc.flags.fb_in_psram = 1;
    esp_err_t e = esp_lcd_new_rgb_panel(&pc, &panel);
    printf("UI: esp_lcd_new_rgb_panel = %d\n", (int)e);
    if (e == ESP_OK) {
        esp_lcd_panel_reset(panel); esp_lcd_panel_init(panel);
        void *fb = nullptr; esp_lcd_rgb_panel_get_frame_buffer(panel, 1, &fb); g_fb = (uint16_t *)fb;
        printf("UI: Bildspeicher %p\n", fb);
    }
    tft.setPsram(true); tft.setColorDepth(16);
    void *buf = tft.createSprite(800, 480);
    printf("UI: Zeichenflaeche %p\n", buf);
    tft.setRotation(2);                                           // wie im Monitor: Anzeige um 180 Grad gedreht
    tft.fillScreen(TFT_RED); flush();
    auto cfg = touch.config();
    cfg.x_min = 0; cfg.x_max = 799; cfg.y_min = 0; cfg.y_max = 479; cfg.pin_int = 4; cfg.pin_rst = -1; cfg.bus_shared = false;
    cfg.offset_rotation = 0; cfg.i2c_port = 0; cfg.i2c_addr = 0x5D; cfg.pin_sda = 8; cfg.pin_scl = 9; cfg.freq = 400000;
    touch.config(cfg);
    printf("UI: Touch init = %d\n", (int)touch.init());
}
static bool getTouchXY(uint16_t *x, uint16_t *y) {
    lgfx::touch_point_t tp;
    if (touch.getTouchRaw(&tp, 1) < 1) return false;
    *x = 799 - tp.x; *y = 479 - tp.y;                              // Drehung 180 Grad wie bei der Anzeige
    return true;
}

// ── Oberflaeche ──
static const char *MODE_NAME[M_N] = {"TRAEGER", "CW", "SSB", "FM", "BAKE"};
static const char *MODE_CMD[M_N]  = {"carrier", "cw", "usb", "fm", "bake"};
static constexpr int KP_X = 420, KP_Y = 150, KP_W = 370, KP_H = 312;
static bool g_kp = false; static std::string g_kpBuf;
struct Btn { int x, y, w, h; int id; };
static Btn btns[40]; static int nb = 0;
static uint16_t C(int r, int gg, int b) { return tft.color565(r, gg, b); }
static void btn(int id, int x, int y, int w, int h, const char *label, uint16_t fill, uint16_t txt = TFT_WHITE, const lgfx::IFont *font = &fonts::DejaVu18) {
    tft.fillRoundRect(x, y, w, h, 8, fill); tft.drawRoundRect(x, y, w, h, 8, TFT_WHITE);
    tft.setFont(font); tft.setTextColor(txt, fill); tft.setTextDatum(textdatum_t::middle_center);
    tft.drawString(label, x + w / 2, y + h / 2);
    if (nb < 40) btns[nb++] = {x, y, w, h, id};
}
enum { B_FREQ = 1, B_MON, B_SPEK, B_MODE0 = 10, B_TONE = 20, B_CQ, B_AMPM, B_AMPP, B_DEVM, B_DEVP, B_MAXM, B_MAXP, B_TX, B_P1, B_P2,
       B_KP0 = 40, B_KPDOT = 50, B_KPBS, B_KPOK, B_KPCANCEL };

static void drawStatus() {
    const int x = 440, y = 56, w = 350, h = 84;
    const bool tx = g_tx;
    const bool blink = (millis32() / 500) % 2;
    uint16_t bg = tx ? (blink ? C(230, 0, 0) : C(100, 0, 0)) : C(0, 90, 40);
    tft.fillRoundRect(x, y, w, h, 8, bg); tft.drawRoundRect(x, y, w, h, 8, TFT_WHITE);
    tft.setTextColor(TFT_WHITE, bg); tft.setTextDatum(textdatum_t::middle_center);
    char b[64];
    tft.setFont(&fonts::DejaVu24);
    if (tx) { snprintf(b, sizeof b, "SENDET  %u / %d s", (unsigned)((millis32() - g_tx_start_ms) / 1000), g.maxs); tft.drawString(b, x + w / 2, y + 30); }
    else tft.drawString("AUS", x + w / 2, y + 30);
    tft.setFont(&fonts::DejaVu18);
    if (tx) snprintf(b, sizeof b, "Abtast-Verspaetung max %u", (unsigned)ws_lag_max);
    else snprintf(b, sizeof b, "SENDEN antippen");
    tft.drawString(b, x + w / 2, y + 62);
    flush();
}
static void drawKeypad() {
    tft.fillRoundRect(KP_X, KP_Y, KP_W, KP_H, 10, C(20, 24, 40)); tft.drawRoundRect(KP_X, KP_Y, KP_W, KP_H, 10, TFT_YELLOW);
    tft.setFont(&fonts::DejaVu24); tft.setTextColor(TFT_YELLOW, C(20, 24, 40)); tft.setTextDatum(textdatum_t::middle_center);
    tft.drawString(("Frequenz in MHz: " + g_kpBuf + "_").c_str(), KP_X + KP_W / 2, KP_Y + 24);
    const int kw = 110, kh = 52, gx = 10, x0 = KP_X + 10, y0 = KP_Y + 52;
    const char *lab[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "<"};
    for (int i = 0; i < 12; i++) {
        int id = i == 9 ? B_KPDOT : i == 11 ? B_KPBS : i == 10 ? B_KP0 : B_KP0 + (i + 1);
        btn(id, x0 + (i % 3) * (kw + gx), y0 + (i / 3) * (kh + 8), kw, kh, lab[i], C(50, 60, 100), TFT_WHITE, &fonts::DejaVu24);
    }
    btn(B_KPOK, x0, y0 + 4 * (kh + 8), 170, 48, "OK", C(0, 140, 60), TFT_WHITE, &fonts::DejaVu24);
    btn(B_KPCANCEL, x0 + 190, y0 + 4 * (kh + 8), 160, 48, "ABBRUCH", C(140, 40, 40), TFT_WHITE, &fonts::DejaVu18);
}
static void drawAll() {
    nb = 0;
    tft.fillScreen(C(8, 10, 20));
    tft.fillRect(0, 0, 800, 46, C(25, 30, 60));
    tft.setFont(&fonts::DejaVu24); tft.setTextColor(TFT_WHITE, C(25, 30, 60)); tft.setTextDatum(textdatum_t::middle_left);
    tft.drawString("SENDER 2,4 GHz   DG7NDV", 12, 24);
    btn(B_SPEK, 470, 5, 160, 36, "SPEKTRUM", C(0, 90, 170));
    btn(B_MON, 640, 5, 150, 36, "< MONITOR", C(0, 130, 60));
    tft.fillRoundRect(12, 56, 412, 84, 8, C(20, 24, 40)); tft.drawRoundRect(12, 56, 412, 84, 8, TFT_YELLOW);
    char b[64]; snprintf(b, sizeof b, "%.3f MHz", g.f_khz / 1000.0);
    tft.setFont(&fonts::DejaVu40); tft.setTextColor(TFT_YELLOW, C(20, 24, 40)); tft.setTextDatum(textdatum_t::middle_center);
    tft.drawString(b, 12 + 206, 56 + 38);
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(C(150, 150, 170), C(20, 24, 40)); tft.drawString("Frequenz (antippen)", 12 + 206, 56 + 68);
    btns[nb++] = {12, 56, 412, 84, B_FREQ};
    drawStatus();
    // Betriebsart (in der Zeile steht auch BAKE)
    for (int i = 0; i < M_N; i++) btn(B_MODE0 + i, 12 + i * 158, 152, 150, 56, MODE_NAME[i], g.mode == i ? C(220, 150, 0) : C(40, 48, 80), g.mode == i ? TFT_BLACK : TFT_WHITE, &fonts::DejaVu24);
    // Quelle
    const bool audio = (g.mode == M_USB || g.mode == M_FM);
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(C(180, 180, 200), C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_left);
    if (g.mode == M_CW) {
        std::string t = std::string("Text: ") + g.text; if (t.size() > 52) t.resize(52);
        tft.setTextColor(TFT_WHITE, C(8, 10, 20)); tft.drawString(t.c_str(), 12, 244);
    } else if (audio) {
        btn(B_TONE, 12, 218, 190, 52, "TESTTON", g.src == 0 ? C(0, 150, 150) : C(40, 48, 80), TFT_WHITE, &fonts::DejaVu24);
        btn(B_CQ, 212, 218, 250, 52, "CQ-SPRACHE", g.src == 1 ? C(0, 150, 150) : C(40, 48, 80), TFT_WHITE, &fonts::DejaVu24);
        tft.setFont(&fonts::DejaVu18); tft.setTextColor(C(180, 180, 200), C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_left);
        snprintf(b, sizeof b, g.src == 0 ? "%d Hz" : "12 s", g.tone); tft.drawString(b, 476, 244);
    } else if (g.mode == M_BAKE) {
        snprintf(b, sizeof b, "Bake: QPSK-Testsignal, %d kS/s (Zufallssymbole)", g.sr_ks); tft.drawString(b, 12, 244);
    } else {
        tft.drawString("Reiner Traeger (ohne Modulation)", 12, 244);
    }
    // Pegel, Hub, Limit
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(TFT_WHITE, C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_left);
    tft.drawString("Pegel", 12, 304); snprintf(b, sizeof b, "%d", g.amp); tft.drawString(b, 150, 304);
    btn(B_AMPM, 90, 282, 50, 44, "-", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24); btn(B_AMPP, 210, 282, 50, 44, "+", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24);
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(TFT_WHITE, C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_left);
    tft.drawString("FM-Hub", 290, 304); snprintf(b, sizeof b, "%d", g.dev); tft.drawString(b, 450, 304);
    btn(B_DEVM, 370, 282, 50, 44, "-", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24); btn(B_DEVP, 510, 282, 50, 44, "+", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24);
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(TFT_WHITE, C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_left);
    tft.drawString("Limit s", 590, 304);
    btn(B_MAXM, 590, 330, 50, 40, "-", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24); btn(B_MAXP, 740, 330, 50, 40, "+", C(60, 60, 90), TFT_WHITE, &fonts::DejaVu24);
    tft.setFont(&fonts::DejaVu18); tft.setTextColor(TFT_WHITE, C(8, 10, 20)); tft.setTextDatum(textdatum_t::middle_center);
    snprintf(b, sizeof b, "%d", g.maxs); tft.drawString(b, 690, 350);
    // Speicherknoepfe und Senden
    btn(B_P1, 12, 384, 170, 78, "2375", g.f_khz == 2375000 ? C(220, 150, 0) : C(40, 48, 80), g.f_khz == 2375000 ? TFT_BLACK : TFT_WHITE, &fonts::DejaVu24);
    btn(B_P2, 192, 384, 170, 78, "2400", g.f_khz == 2400000 ? C(220, 150, 0) : C(40, 48, 80), g.f_khz == 2400000 ? TFT_BLACK : TFT_WHITE, &fonts::DejaVu24);
    btn(B_TX, 372, 384, 418, 78, g_tx ? "STOP" : "SENDEN", g_tx ? C(220, 0, 0) : C(30, 140, 50), TFT_WHITE, &fonts::DejaVu40);
    if (g_kp) drawKeypad();
    flush();
}

static void message(const char *m) {
    tft.fillRoundRect(150, 190, 500, 100, 14, TFT_BLACK); tft.drawRoundRect(150, 190, 500, 100, 14, TFT_YELLOW);
    tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setTextDatum(textdatum_t::middle_center); tft.setFont(&fonts::DejaVu24);
    tft.drawString(m, 400, 240);
    flush();
}
static void cmdf(const char *fmt, int v) { char b[48]; snprintf(b, sizeof b, fmt, v); app_cmd(b); }
static void parseFreq() {
    double v = atof(g_kpBuf.c_str());
    if (v > 100000) v /= 1000.0;
    char b[48]; snprintf(b, sizeof b, "freq %.3f", v); app_cmd(b);
}
static void onBtn(int id) {
    if (g_kp) {
        if (id >= B_KP0 && id <= B_KP0 + 9) { if (g_kpBuf.size() < 9) g_kpBuf += (char)('0' + (id - B_KP0)); }
        else if (id == B_KPDOT) { if (g_kpBuf.find('.') == std::string::npos) g_kpBuf += '.'; }
        else if (id == B_KPBS) { if (!g_kpBuf.empty()) g_kpBuf.pop_back(); }
        else if (id == B_KPOK) { if (!g_tx) parseFreq(); g_kp = false; }
        else if (id == B_KPCANCEL) g_kp = false;
        drawAll(); return;
    }
    if (id == B_MON) { message("Starte QO-100-Monitor ..."); app_cmd("monitor"); return; }
    if (id == B_SPEK) { message("Starte Spektrum 2,4 GHz ..."); app_cmd("spektrum"); return; }
    if (id == B_FREQ) { if (!g_tx) { g_kp = true; g_kpBuf.clear(); } }
    else if (id >= B_MODE0 && id < B_MODE0 + (int)M_N) { if (!g_tx) { char b[32]; snprintf(b, sizeof b, "mode %s", MODE_CMD[id - B_MODE0]); app_cmd(b); } }
    else if (id == B_TONE) app_cmd("src tone"); else if (id == B_CQ) app_cmd("src cq");
    else if (id == B_AMPM) cmdf("amp %d", g.amp - 10 < 10 ? 10 : g.amp - 10);
    else if (id == B_AMPP) cmdf("amp %d", g.amp + 10 > 430 ? 430 : g.amp + 10);
    else if (id == B_DEVM) cmdf("dev %d", g.dev - 500 < 500 ? 500 : g.dev - 500);
    else if (id == B_DEVP) cmdf("dev %d", g.dev + 500 > 12000 ? 12000 : g.dev + 500);
    else if (id == B_MAXM) cmdf("maxs %d", g.maxs - 5 < 5 ? 5 : g.maxs - 5);
    else if (id == B_MAXP) cmdf("maxs %d", g.maxs + 5 > 3600 ? 3600 : g.maxs + 5);
    else if (id == B_TX) { if (g_tx) app_cmd("stop"); else app_cmd("tx"); }
    else if (id == B_P1) { if (!g_tx) app_cmd("freq 2375.000"); }
    else if (id == B_P2) { if (!g_tx) app_cmd("freq 2400.000"); }
    drawAll();
}

static volatile bool g_ready = false;
static void uiTask(void *) {
    printf("UI: Display wird initialisiert\n");
    initTFT();
    printf("UI: Display bereit\n");
    g_ready = true;
    cfg_t last; memset(&last, 0, sizeof last); bool lastTx = !g_tx;
    bool down = false; uint32_t lastStat = 0, ignoreUntil = millis32() + 1000;
    for (;;) {
        uint16_t tx, ty;
        const bool t = getTouchXY(&tx, &ty);
        if (t && !down && millis32() > ignoreUntil) {
            down = true;
            for (int i = 0; i < nb; i++) if (tx >= btns[i].x && tx < btns[i].x + btns[i].w && ty >= btns[i].y && ty < btns[i].y + btns[i].h) { onBtn(btns[i].id); break; }
        } else if (!t) down = false;
        if (memcmp(&last, &g, sizeof g) != 0 || lastTx != g_tx) { memcpy(&last, &g, sizeof g); lastTx = g_tx; drawAll(); }
        else if (millis32() - lastStat > 250) { lastStat = millis32(); if (!g_kp) drawStatus(); }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void ui_start(void)
{
    xTaskCreatePinnedToCore(uiTask, "ui", 12288, nullptr, 2, nullptr, 0);   /* Kern 0: Display, USB und Konsole; die Sendeschleife sperrt nur Kern 1 */
    for (int i = 0; i < 300 && !g_ready; i++) vTaskDelay(pdMS_TO_TICKS(10));   // Display vor dem WLAN-Funkteil fertig (Interrupts)
}
