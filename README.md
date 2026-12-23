# ESP32-S3 Waveshare 2,4-GHz-Sender (DG7NDV)

Sender für das **Waveshare ESP32-S3-Touch-LCD-7** (800×480, 16 MB Flash, 8 MB PSRAM) als dritte Anwendung
neben dem [QO-100-Monitor](https://github.com/HB9IIU/ESP32_S3_WaveShare_OSCAR_WB_MONITOR) und einem 2,4-GHz-Spektrum.
Der Sender nutzt den WLAN-Funkteil des ESP32-S3 direkt über den I/Q-DAC (Methode von SP8ESA und IZ7PDX).

**Nur mit Amateurfunk-Lizenz und im erlaubten Bereich senden.** Der Sender hat keine Freigabeabfrage: Senden ist Senden.

## Funktionen
- Betriebsarten: Träger, CW, SSB (oberes Seitenband), FM, **BAKE** (QPSK mit wählbarer Symbolrate 33–1000 kS/s)
- Tonquellen: Testton (100–3500 Hz), CQ-Sprachdatei
- Frequenz 2300–2450 MHz, Pegel bis 430 (Maximum des DAC), FM-Hub, Zeitlimit
- Bedienung am Touch-Display (Tastenfeld, Voreinstellungen 2375 und 2400 MHz) und über die serielle Schnittstelle (USB, 115200)
- `gui/sender_gui.py`: PyQt5-Oberfläche mit Seiten für Sender, Spektrum und Monitor, Umschaltung zwischen den Programmen

## Bauen (ESP-IDF 6.1)
```bash
git clone https://github.com/lovyan03/LovyanGFX components/LovyanGFX
. ~/esp/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
esptool --port <PORT> write-flash 0x810000 build/ws_sender_idf_test.bin
```
Wichtig: `CONFIG_ESP_PHY_ENABLE_CERT_TEST=y` (steht in `sdkconfig.defaults`). Mit dem Arduino-Kern strahlte dieselbe Methode nicht ab.

Partitionstabelle: drei Programme (app0 Monitor 0x10000, app1 Spektrum 0x410000, app2 Sender 0x810000), siehe `partitions.csv`.
Läuft der Sender hinter dem Arduino-Bootloader des Monitors, bestätigt er sich beim Start selbst (`esp_ota_mark_app_valid_cancel_rollback`), sonst springt das Board nach jedem Neustart zurück.

## Hinweise
- Die Sendeschleife sperrt die Interrupts ihres Kerns: Sender auf Kern 1, Display, USB und Konsole auf Kern 0.
- Display über `esp_lcd` (RGB-Treiber), LovyanGFX nur als Zeichenfläche; der LovyanGFX-Bus startet unter IDF 6.1 nicht.

## Herkunft und Lizenz
GPL-3.0. Der Funkteil (`main/rf_s3.c`, `rf_s3.h`) stammt aus dem ESP32-S3-CAM-PDX-DATV-Beacon von IZ7PDX
(auf Grundlage von ESP32-DATV-SA von SP8ESA), beide GPL-3.0. Eigene Teile: Modulator, Oberfläche, Steuerung.
