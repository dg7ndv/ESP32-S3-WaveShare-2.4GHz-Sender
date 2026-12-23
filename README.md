# ESP32-S3 Waveshare 2,4-GHz-Sender

**Ein Amateurfunk-Sender für 2300–2450 MHz auf einem fertigen Touch-Display-Board – ohne zusätzliche Sendehardware.**
Der ESP32-S3 sendet mit dem I/Q-DAC seines WLAN-Funkteils: Träger, CW, SSB, FM und eine QPSK-Bake (DVB-S-ähnliches Testsignal).
Bedienung am 7-Zoll-Touchscreen oder per PC-Oberfläche (Linux und Windows).

![Aufbau](docs/bilder/aufbau.png)

> **Nur mit gültiger Amateurfunk-Lizenz und nur auf erlaubten Frequenzen senden.** Das Programm fragt keine Freigabe ab:
> SENDEN startet sofort, das Ende kommt nach dem Zeitlimit oder mit STOP. Am Ausgang gehört ein passendes Dämpfungsglied bzw. eine geeignete Antenne hin. Für Aufbau und Betrieb ist der Nutzer selbst verantwortlich.

## Was ist das?
Das Waveshare-Board hat 800×480 Pixel, Touch, 16 MB Flash und 8 MB PSRAM. Es läuft schon mit dem QO-100-Monitor von HB9IIU
und einem 2,4-GHz-Spektrum. Dieses Projekt ist das **dritte Programm** auf demselben Board (Partition app2). Zwischen den drei Programmen
schaltet man per Knopf (Display) oder in der PC-Oberfläche um.

## Hardware
| Teil | Angabe |
|---|---|
| Board | Waveshare **ESP32-S3-Touch-LCD-7** (7", 800×480, GT911-Touch, CH422G-Portexpander) |
| Speicher | 16 MB Flash, 8 MB PSRAM (octal, 80 MHz) |
| Anschluss zum PC | nativer USB-Port des ESP32-S3 (USB-Serial/JTAG), 115200 Baud. Der UART-Port des Boards wird nicht benutzt |
| HF | WLAN-Funkteil des ESP32-S3, Frequenz 2300–2450 MHz, Pegel bis 430 DAC-Codes (Maximum) |
| Zusätzlich nötig | Antenne bzw. Dämpfungsglied nach Aufbau, ein USB-Kabel |

## Funktionen
| Betriebsart | Beschreibung |
|---|---|
| Träger | unmodulierter Träger |
| CW | Morsetext (Tempo in WPM einstellbar) |
| SSB | oberes Seitenband, Tonquelle Testton (100–3500 Hz) oder CQ-Sprachdatei; Seitenband umkehrbar |
| FM | Hub einstellbar (Standard 3 kHz) |
| **BAKE** | QPSK mit wählbarer Symbolrate 33–1000 kS/s (Standard 500 kS/s), derzeit Zufallssymbole als Testsignal |

Weitere Einstellungen: Frequenz (Tastenfeld, Voreinstellungen 2375 und 2400 MHz), Pegel, Zeitlimit je Sendung, Quarzkorrektur.
Alle Einstellungen bleiben im Flash gespeichert.

### Bedienung am Display
Kopfzeile mit **< MONITOR** und **SPEKTRUM**, große Frequenzanzeige mit Tastenfeld, Statusfeld (grün = AUS, rot blinkend = SENDET mit Zeit),
Betriebsartenzeile *TRÄGER, CW, SSB, FM, BAKE*, Quelle, Pegel/FM-Hub/Limit mit Plus/Minus und die großen Tasten **SENDEN** (grün) und **STOP** (rot).

### PC-Oberfläche (`gui/sender_gui.py`)
Drei Seiten, je nach laufendem Programm auf dem Board: **Sender**, **Spektrum** (Kurve, Zoom, Marker, Speicher, Frequenzeingabe über Tastenfeld) und **Monitor**.
Die Knöpfe MONITOR / SPEKTRUM / SENDER schalten das Programm auf dem Board um. Beim Senden wird die Taste rot und blinkt.

| Sender | Spektrum |
|---|---|
| ![GUI Sender](docs/bilder/gui_sender.png) | ![GUI Spektrum](docs/bilder/gui_spektrum.png) |

*(Die Bilder zeigen die Oberfläche ohne angeschlossenes Board.)*

## Installation
### Fertig flashen (app2 bei 0x810000)
```bash
esptool --port <PORT> --before usb-reset --after hard-reset write-flash 0x810000 build/ws_sender_idf_test.bin
```
Das Board muss die 3-Programm-Partitionstabelle (`partitions.csv`) haben. Der Sender bestätigt sich beim Start selbst
(`esp_ota_mark_app_valid_cancel_rollback`), sonst springt der Bootloader nach jedem Neustart auf das vorige Programm zurück.

### Selbst bauen (ESP-IDF 6.1)
```bash
git clone https://github.com/lovyan03/LovyanGFX components/LovyanGFX
. ~/esp/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
```
`CONFIG_ESP_PHY_ENABLE_CERT_TEST=y` ist Pflicht (steht in `sdkconfig.defaults`) – ohne diese Einstellung strahlt der WLAN-Funkteil nicht ab.
Mit dem Arduino-Kern funktionierte dieselbe Methode nicht.

### PC-Oberfläche
**Linux:** `python3 gui/sender_gui.py`  (braucht `pyserial` und `PyQt5`; fehlende Module werden angezeigt und nach Rückfrage installiert)

**Windows:** [`windows/ESP32_Sender_GUI_Windows.zip`](windows/ESP32_Sender_GUI_Windows.zip) entpacken und `sender_gui_start_windows.bat` starten.
Fehlt Python, schlägt die Datei `winget install Python.Python.3.12` vor und installiert erst nach Rückfrage; fehlende Module zeigt das Programm
mit dem `pip`-Befehl an und installiert sie ebenfalls erst nach Rückfrage.

**COM-Port:** Das Board wird automatisch gefunden (USB-ID `303A:1001`, Seriennummer = MAC-Adresse; Linux: `/dev/serial/by-id`, Windows: `COMx`).
Von Hand: `python sender_gui.py --port COM5` (Port im Geräte-Manager unter *Anschlüsse*). Windows 10/11 braucht für die serielle Schnittstelle keinen Treiber.
Jedes Öffnen des USB-Ports startet das Board neu; die Oberfläche hält die Verbindung deshalb dauernd offen.

> Die Windows-Fassung ist bisher nicht auf einem Windows-Rechner getestet.

## Serielle Befehle
`status`, `freq <MHz>`, `mode carrier|cw|ssb|fm|bake`, `src tone|cq`, `tone <Hz>`, `amp <0..430>`, `dev <Hz>`, `maxs <s>`, `wpm <n>`, `sr <kS/s>`, `text <Text>`,
`inv <0|1>`, `corr <Hz>`, `tx`, `stop`, `monitor`, `spektrum`, `reboot`, `help`.
Die Antwort auf `status` ist eine Zeile `STATUS freq=… mode=… amp=… tx=…`.

## Technik
- Der HF-Weg: WLAN im NULL-Modus auf Kanal 1, Frequenz über `phy_set_freq`, erzwungener Sendebetrieb über `g_phyFuns[47]`, I/Q-DAC-Steuerregister `0x60033D64`, Datenbank `0x3FCD0000`.
- SSB als analytisches Signal (Hilbert-Filter, 63 Taps), FM durch Phasenintegration mit Cosinus-Tabelle, Audio mit 8 kHz auf 192 kS/s hochgerechnet.
- Die Sendeschleife sperrt die Interrupts ihres Kerns. Deshalb: **Sender auf Kern 1**, Display, Touch und USB-Konsole auf **Kern 0** – sonst käme `STOP` erst am Sendeende an.
- Display über den `esp_lcd`-RGB-Treiber, LovyanGFX nur als Zeichenfläche (der LovyanGFX-Bus startet unter IDF 6.1 nicht).

## Herkunft und Lizenz
GPL-3.0 (siehe `LICENSE`). Der Funkteil (`main/rf_s3.c`, `rf_s3.h`) stammt aus dem **ESP32-S3-CAM-PDX-DATV-Beacon von IZ7PDX**
(aufbauend auf **ESP32-DATV-SA von SP8ESA**), beide GPL-3.0. Eigene Teile: Modulator, Oberfläche, Steuerung, PC-Programm (DG7NDV).
Der QO-100-Monitor ist ein eigenes Projekt von HB9IIU.
