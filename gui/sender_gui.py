#!/usr/bin/env python3
"""sender_gui.py - kleine Bedien-GUI fuer den ESP32-S3-Sender 2,4 GHz (Waveshare, Programm app2) ueber USB-Seriell.

Haelt die Verbindung dauernd offen (jedes Oeffnen des USB-Ports startet das Board neu). Zeigt Zustand und Zeitlimit,
stellt Frequenz, Betriebsart (Traeger, CW, SSB oben/unten, FM), Quelle (Testton, CQ-Sprache), Pegel, Hub, Limit ein und
sendet ohne Freigabe (SENDEN startet sofort, Zeitlimit beachten). Befehlssatz: README.md. Lizenz: GPL-3.0 (DG7NDV).
"""
import os
import sys


def module_pruefen():
    """Fehlende Python-Module anzeigen (mit pip-Befehl) und erst nach Rueckfrage installieren (Linux und Windows)."""
    import importlib.util, subprocess
    pakete = {"serial": "pyserial", "PyQt5": "PyQt5"}
    fehlt = [p for m, p in pakete.items() if importlib.util.find_spec(m) is None]
    if not fehlt:
        return
    befehl = [sys.executable, "-m", "pip", "install", "--user"] + fehlt
    text = "Es fehlen Python-Module: %s\n\nInstallieren mit:\n%s\n\nJetzt installieren?" % (", ".join(fehlt), " ".join(befehl))
    print(text)
    try:
        import tkinter, tkinter.messagebox
        w = tkinter.Tk(); w.withdraw()
        ja = tkinter.messagebox.askyesno("ESP32 Sender - Module fehlen", text); w.destroy()
    except Exception:
        try: ja = input("[j/N] ").strip().lower() in ("j", "ja", "y")
        except EOFError: ja = False
    if not ja:
        sys.exit("Abgebrochen, nichts installiert.")
    if subprocess.call(befehl) != 0:
        sys.exit("Installation fehlgeschlagen, bitte den Befehl oben von Hand ausfuehren.")
    importlib.invalidate_caches()
    os.execv(sys.executable, [sys.executable] + ['"%s"' % x if os.name == "nt" and " " in x else x for x in sys.argv])


module_pruefen()
import glob
import json
import re
import sys
import time

import serial
from PyQt5.QtCore import QTimer, Qt
from PyQt5.QtGui import QColor, QFont, QIcon, QPainter, QPen
from PyQt5.QtWidgets import (QApplication, QCheckBox, QComboBox, QDoubleSpinBox, QFormLayout, QGridLayout, QGroupBox, QHBoxLayout,
                             QLabel, QLineEdit, QPlainTextEdit, QPushButton, QSlider, QSpinBox, QStackedWidget, QVBoxLayout, QWidget)
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP_ID = "esp32-sender"
MODI = ["carrier", "cw", "usb", "fm", "bake"]
MODI_TEXT = ["Traeger", "CW (Morse)", "SSB", "FM", "Bake (QPSK)"]
AMP_MAX = 430


BOARD_MAC = "44:BD:8D:F7:EE:CC"      # Waveshare ESP32-S3-Touch-LCD-7; andere Espressif-Boards (z. B. ESP32-C3 PC-TX) nie anfassen


PORT_VORGABE = None      # per Aufruf: sender_gui.py --port COM5  (oder /dev/ttyACM0)


def finde_port():
    """Sucht das Waveshare-Board: 1. --port, 2. Seriennummer = MAC (Linux by-id, Windows COM), 3. einziges ESP32-S3-USB-Geraet (303A:1001)."""
    if PORT_VORGABE:
        return PORT_VORGABE
    for p in sorted(glob.glob("/dev/serial/by-id/*%s*" % BOARD_MAC)):
        return p
    from serial.tools import list_ports
    mac = BOARD_MAC.replace(":", "").upper()
    kand = [p for p in list_ports.comports() if p.vid == 0x303A and p.pid == 0x1001]
    for p in kand:
        if mac in (p.serial_number or "").replace(":", "").upper():
            return p.device
    # andere Espressif-Boards (z. B. ESP32-C3) nie raten: nur nehmen, wenn genau ein Geraet da ist UND keine Seriennummer abweicht
    if len(kand) == 1 and not (kand[0].serial_number or "").replace(":", "").strip():
        return kand[0].device
    return None


class Keypad(QWidget):
    """Zifferntastatur fuer eine Frequenz (MHz): Anzeige, Ziffern, Komma, Loeschen, OK -> callback(float)."""
    def __init__(self, titel, callback):
        super().__init__()
        self.cb = callback
        g = QGridLayout(self); g.setContentsMargins(0, 0, 0, 0)
        t = QLabel(titel); g.addWidget(t, 0, 0, 1, 4)
        self.anz = QLineEdit(); self.anz.setReadOnly(True); self.anz.setAlignment(Qt.AlignRight)
        f = QFont(); f.setPointSize(20); f.setBold(True); self.anz.setFont(f); g.addWidget(self.anz, 1, 0, 1, 4)
        tasten = ["7", "8", "9", "C", "4", "5", "6", "<", "1", "2", "3", ".", "0", "OK"]
        for i, k in enumerate(tasten):
            b = QPushButton(k); b.setMinimumHeight(44); f2 = QFont(); f2.setPointSize(14); b.setFont(f2)
            b.clicked.connect(lambda _, k=k: self.druck(k))
            if k == "OK":
                b.setStyleSheet("background:#2e8b3d;color:white;font-weight:bold"); g.addWidget(b, 2 + i // 4, i % 4, 1, 3)
            else:
                g.addWidget(b, 2 + i // 4, i % 4)

    def setze(self, text):
        self.anz.setText(text)

    def druck(self, k):
        t = self.anz.text()
        if k == "C": t = ""
        elif k == "<": t = t[:-1]
        elif k == "OK":
            try:
                v = float(t.replace(",", "."))
            except ValueError:
                return
            self.cb(v); return
        elif k == "." and "." in t: return
        elif len(t) < 10: t += k
        self.anz.setText(t)


class SpecPlot(QWidget):
    """Kleines Spektrum aus dem Befehl 'spec' des Spektrum-Programms (Frequenz auf x, dB auf y)."""
    def __init__(self):
        super().__init__()
        self.setMinimumHeight(200); self.f0 = 2403.0; self.span = 7.0; self.db = []

    def daten(self, f0, span, db):
        self.f0, self.span, self.db = f0, span, db; self.update()

    def paintEvent(self, e):
        p = QPainter(self); p.fillRect(self.rect(), QColor(10, 14, 28))
        w, h = self.width(), self.height()
        p.setPen(QPen(QColor(60, 70, 100), 1))
        for i in range(1, 10):
            p.drawLine(int(w * i / 10), 0, int(w * i / 10), h)
        for i in range(1, 5):
            p.drawLine(0, int(h * i / 5), w, int(h * i / 5))
        p.setPen(QColor(200, 200, 220))
        p.drawText(4, h - 4, "%.3f MHz" % self.f0)
        p.drawText(w - 110, h - 4, "%.3f MHz" % (self.f0 + self.span))
        if len(self.db) < 2:
            p.drawText(10, 20, "keine Daten"); return
        lo, hi = min(self.db), max(self.db); hi = max(hi, lo + 10)
        pts = []
        for i, d in enumerate(self.db):
            x = int(i * (w - 1) / (len(self.db) - 1)); y = int(h - 18 - (d - lo) / (hi - lo) * (h - 40))
            pts.append((x, y))
        p.setPen(QPen(QColor(80, 255, 120), 2))
        for a, b in zip(pts, pts[1:]):
            p.drawLine(a[0], a[1], b[0], b[1])
        p.setPen(QColor(255, 210, 80)); p.drawText(w // 2 - 60, 16, "%.0f ... %.0f dB" % (lo, hi))


class Win(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("ESP32-S3 Wave: Monitor, Spektrum, Sender - DG7NDV")
        self.setWindowIcon(QIcon(str(HERE / "esp32_sender_256.png")))
        self.ser = None
        self.buf = ""
        self.stat = {}
        self.laeuft_programm = None
        self.last_status = 0.0
        self.tx_seit = None
        aussen = QVBoxLayout(self)
        kopf = QHBoxLayout()
        self.verb = QLabel("Verbindung: ..."); self.verb.setStyleSheet("font-family:monospace")
        kopf.addWidget(self.verb, 1)
        self.pb = {}
        for key, text in (("monitor", "MONITOR"), ("spektrum", "SPEKTRUM"), ("sender", "SENDER")):
            b = QPushButton(text); b.setMinimumWidth(110); b.setMinimumHeight(34)
            b.clicked.connect(lambda _, k=key: self.gehe_zu(k)); kopf.addWidget(b); self.pb[key] = b
        aussen.addLayout(kopf)
        self.progl = QLabel("Programm: wird erkannt ..."); aussen.addWidget(self.progl)
        self.stack = QStackedWidget(); aussen.addWidget(self.stack, 1)
        sp = QWidget(); v = QVBoxLayout(sp); v.setContentsMargins(0, 0, 0, 0)

        self.zustand = QLabel("AUS"); f = QFont(); f.setPointSize(22); f.setBold(True); self.zustand.setFont(f)
        self.zustand.setAlignment(Qt.AlignCenter); self.zustand.setMinimumHeight(60)
        v.addWidget(self.zustand)

        g = QGroupBox("Einstellungen"); fl = QFormLayout(g)
        self.f = QDoubleSpinBox(); self.f.setDecimals(3); self.f.setRange(0, 100000); self.f.setKeyboardTracking(False); self.f.setSuffix(" MHz"); self.f.setValue(2400.25); self.f.setSingleStep(0.01)
        self.mode = QComboBox(); self.mode.addItems(MODI_TEXT)
        self.src = QComboBox(); self.src.addItems(["Testton", "CQ-Sprachdatei (DG7NDV JN59MH)"])
        self.tone = QSpinBox(); self.tone.setRange(100, 3500); self.tone.setValue(1000); self.tone.setSuffix(" Hz")
        self.amp = QSlider(Qt.Horizontal); self.amp.setRange(1, AMP_MAX); self.amp.setValue(100)
        self.ampl = QLabel("100"); self.amp.valueChanged.connect(lambda x: self.ampl.setText(str(x)))
        ah = QHBoxLayout(); ah.addWidget(self.amp, 1); ah.addWidget(self.ampl)
        mx = QPushButton("Maximum"); mx.clicked.connect(lambda: self.amp.setValue(AMP_MAX)); ah.addWidget(mx)
        self.dev = QSpinBox(); self.dev.setRange(200, 12000); self.dev.setSingleStep(500); self.dev.setValue(3000); self.dev.setSuffix(" Hz")
        self.maxs = QSpinBox(); self.maxs.setRange(1, 3600); self.maxs.setValue(60); self.maxs.setSuffix(" s")
        self.wpm = QSpinBox(); self.wpm.setRange(5, 40); self.wpm.setValue(15)
        self.sr = QSpinBox(); self.sr.setRange(33, 1000); self.sr.setValue(500); self.sr.setSuffix(" kS/s")
        self.text = QLineEdit("CQ CQ CQ DE DG7NDV JN59MH K")
        self.inv = QCheckBox("Seitenband umkehren (falls SSB gespiegelt sendet)")
        self.corr = QSpinBox(); self.corr.setRange(-200000, 200000); self.corr.setSuffix(" Hz")
        for t, w in (("Frequenz", self.f), ("Betriebsart", self.mode), ("Quelle (SSB/FM)", self.src), ("Testton", self.tone),
                     ("Pegel (DAC-Codes, max 430)", ah), ("FM-Hub", self.dev), ("Bake: Symbolrate", self.sr), ("Zeitlimit je Sendung", self.maxs),
                     ("CW-Tempo (WPM)", self.wpm), ("CW-Text", self.text), ("", self.inv), ("Quarzkorrektur", self.corr)):
            fl.addRow(t, w) if not isinstance(w, QHBoxLayout) else fl.addRow(t, w)
        v.addWidget(g)
        ub = QPushButton("Einstellungen an den Sender uebernehmen"); ub.clicked.connect(self.uebernehmen); v.addWidget(ub)

        h = QHBoxLayout()
        self.p1 = QPushButton("2375"); self.p1.setMinimumHeight(60); self.p1.clicked.connect(lambda: self.preset(2375.0)); h.addWidget(self.p1, 1)
        self.p2 = QPushButton("2400"); self.p2.setMinimumHeight(60); self.p2.clicked.connect(lambda: self.preset(2400.0)); h.addWidget(self.p2, 1)
        self.tx = QPushButton("SENDEN"); self.tx.setMinimumHeight(60); self.tx.clicked.connect(self.tx_klick); h.addWidget(self.tx, 2)
        v.addLayout(h)
        hinweis = QLabel("Senden ist Senden: SENDEN startet sofort, Ende nach dem Zeitlimit oder mit STOP.")
        hinweis.setStyleSheet("color:#b07000"); hinweis.setWordWrap(True); v.addWidget(hinweis)
        self.stack.addWidget(sp)                       # 0 Sender
        self.stack.addWidget(self.bau_spektrum())      # 1 Spektrum
        self.stack.addWidget(self.bau_monitor())       # 2 Monitor
        self.stack.addWidget(QLabel("Programm wird erkannt ... (nach einem Wechsel braucht der Monitor etwa 1 Minute)"))   # 3
        self.log = QPlainTextEdit(); self.log.setReadOnly(True); self.log.setMaximumBlockCount(1000)
        self.log.setStyleSheet("font-family:monospace; font-size:11px"); self.log.setFixedHeight(130)
        aussen.addWidget(self.log)
        z = QHBoxLayout(); self.cmdline = QLineEdit(); self.cmdline.setPlaceholderText("Befehl (help) ..."); self.cmdline.returnPressed.connect(self.eingabe)
        z.addWidget(self.cmdline); aussen.addLayout(z)
        self.ziel = None; self.spk = {}; self.mon = {}; self.last_spec = 0.0; self.stack.setCurrentIndex(3)

        self.t = QTimer(self); self.t.timeout.connect(self.tick); self.t.start(100)
        self.refresh_ui()

    # -- Seriell
    def logline(self, s):
        self.log.appendPlainText(s)

    def verbinden(self):
        p = finde_port()
        if not p:
            self.verb.setText("Verbindung: kein Espressif-Geraet am USB")
            return
        try:
            self.ser = serial.Serial(p, 115200, timeout=0, write_timeout=0.3)
            self.ser.dtr = False; self.ser.rts = False
            self.verb.setText("Verbindung: " + p.split("/")[-1])
            self.logline("verbunden (das Board startet beim Oeffnen einmal neu) ...")
            self.laeuft_programm = None; self.last_status = time.time() + 4; self.wto = 0; self.buf = ""
        except Exception as e:
            self.ser = None
            self.verb.setText("Verbindung: Fehler %r" % e)

    def cmd(self, c):
        if not self.ser:
            return
        try:
            self.ser.write((c + "\n").encode())
        except serial.SerialTimeoutException:
            self.wto = getattr(self, "wto", 0) + 1
            if c != "status":
                self.logline("Sender antwortet nicht (Schreib-Timeout): " + c)
            if self.wto >= 4:
                self.logline("Keine Antwort - Verbindung wird neu aufgebaut ...")
                self.trennen()
            return
        except Exception:
            self.trennen()
            return
        if c not in ("status", "spec"):
            self.logline("> " + c)

    def trennen(self):
        try:
            self.ser.close()
        except Exception:
            pass
        self.ser = None
        self.laeuft_programm = None

    def tick(self):
        if not self.ser:
            if int(time.time() * 2) % 6 == 0:
                self.verbinden()
            self.refresh_ui(); return
        try:
            d = self.ser.read(4000)
        except Exception:
            self.trennen(); return
        if d:
            self.wto = 0
            self.buf += d.decode(errors="replace")
            while "\n" in self.buf:
                l, self.buf = self.buf.split("\n", 1)
                self.zeile(l.strip())
        if time.time() - self.last_status > 1.0:
            self.last_status = time.time(); self.cmd("status")
        if self.laeuft_programm == "spektrum" and time.time() - self.last_spec > 0.6:
            self.last_spec = time.time(); self.cmd("spec")
        self.refresh_ui()

    def setze_prog(self, name):
        if name != self.laeuft_programm:
            self.laeuft_programm = name
            if self.ziel:
                QTimer.singleShot(2500, self.schritt)

    def zeile(self, l):
        if not l:
            return
        if l.startswith("STATUS freq="):
            self.stat = dict(re.findall(r'(\w+)=("[^"]*"|\S+)', l))
            self.setze_prog("sender")
            if not getattr(self, "_geladen", False):
                self._geladen = True; self.aus_status()
            return
        if l.startswith("{") and l.endswith("}"):
            try:
                d = json.loads(l)
            except ValueError:
                d = None
            if isinstance(d, dict):
                if "db" in d and "f0" in d:
                    self.spec.daten(d["f0"], d["span"], d["db"]); return
                if "lo" in d and "f0" in d and "span" in d:
                    self.spk = d; self.setze_prog("spektrum"); self.aus_spektrum(); return
                if d.get("cmd") == "status" and "product" in d:
                    self.mon = d; self.setze_prog("monitor"); self.aus_monitor(); return
                if d.get("cmd") == "help":
                    self.logline(d.get("help", "")); return
        self.logline(l)

    # -- Programmwechsel (der Wechsel startet das Board neu; der Monitor braucht danach etwa 1 Minute)
    def gehe_zu(self, ziel):
        if self.laeuft_programm == ziel:
            return
        self.ziel = ziel
        self.schritt()

    def schritt(self):
        p, z = self.laeuft_programm, self.ziel
        if not z or p == z:
            self.ziel = None; return
        tab = {("monitor", "spektrum"): "uplink", ("monitor", "sender"): "sender", ("sender", "monitor"): "monitor",
               ("sender", "spektrum"): "spektrum", ("spektrum", "monitor"): "monitor"}
        c = tab.get((p, z))
        if c is None and p == "spektrum":
            c = "monitor"                           # vom Spektrum zum Sender geht es ueber den Monitor
        if c:
            self.logline("Wechsel %s -> %s" % (p, z)); self.cmd(c)

    # -- Spektrum-Seite
    def bau_spektrum(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(0, 0, 0, 0)
        self.sp_info = QLabel("Spektrum 2,4 GHz"); self.sp_info.setStyleSheet("font-family:monospace"); v.addWidget(self.sp_info)
        self.spec = SpecPlot(); v.addWidget(self.spec, 1)
        z = QHBoxLayout()
        kp = Keypad("Mitte setzen (MHz):", lambda f: self.cmd("freq %.3f" % f))
        self.kp_spk = kp; z.addWidget(kp, 1)
        r = QVBoxLayout()
        gm = QGroupBox("Anzeige"); gl = QGridLayout(gm)
        for i, (t, c) in enumerate((("QO-100 Uplink", "mode qo"), ("WLAN-Kanaele", "mode wlan"), ("Max 2,3-2,5 GHz", "mode max"),
                                    ("Hold an", "hold on"), ("Hold aus", "hold off"), ("Menue", "menu"))):
            b = QPushButton(t); b.clicked.connect(lambda _, c=c: self.cmd(c)); gl.addWidget(b, i // 3, i % 3)
        r.addWidget(gm)
        gz = QGroupBox("Zoom / Marker"); zl = QGridLayout(gz)
        self.z1 = QDoubleSpinBox(); self.z1.setDecimals(3); self.z1.setRange(2300, 2500); self.z1.setValue(2400.0); self.z1.setSuffix(" MHz")
        self.z2 = QDoubleSpinBox(); self.z2.setDecimals(3); self.z2.setRange(2300, 2500); self.z2.setValue(2402.0); self.z2.setSuffix(" MHz")
        zb = QPushButton("Zoom von-bis"); zb.clicked.connect(lambda: self.cmd("zoom %.3f %.3f" % (self.z1.value(), self.z2.value())))
        zl.addWidget(self.z1, 0, 0); zl.addWidget(self.z2, 0, 1); zl.addWidget(zb, 0, 2)
        for i, (t, c) in enumerate((("Zoom 2 MHz um Marker", "zoom2"), ("Zoom zurueck", "zoomback"), ("Marker neu", "mark new"), ("Marker loeschen", "mark clear"))):
            b = QPushButton(t); b.clicked.connect(lambda _, c=c: self.cmd(c)); zl.addWidget(b, 1 + i // 2, (i % 2) * 2 if False else (i % 2), 1, 1 if i % 2 == 0 else 2)
        r.addWidget(gz)
        gs = QGroupBox("Speicher / Palette"); sl = QGridLayout(gs)
        for n in (1, 2, 3):
            b = QPushButton("Laden %d" % n); b.clicked.connect(lambda _, n=n: self.cmd("load %d" % n)); sl.addWidget(b, 0, n - 1)
            b = QPushButton("Speichern %d" % n); b.clicked.connect(lambda _, n=n: self.cmd("save %d" % n)); sl.addWidget(b, 1, n - 1)
        for n in (0, 1, 2):
            b = QPushButton("Palette %d" % n); b.clicked.connect(lambda _, n=n: self.cmd("pal %d" % n)); sl.addWidget(b, 2, n)
        r.addWidget(gs)
        z.addLayout(r, 2)
        v.addLayout(z)
        return w

    def aus_spektrum(self):
        d = self.spk
        try:
            self.sp_info.setText("Mitte %.3f MHz  Bereich %.3f-%.3f MHz  Spitze %.3f MHz %.1f dB  Hold %s  Marker %s" % (
                d["f0"] + d["span"] / 2, d["f0"], d["f0"] + d["span"], d.get("peak_mhz", 0), d.get("peak_db", 0),
                "an" if d.get("hold") else "aus", ", ".join("%.3f" % m for m in d.get("marks", [])) or "-"))
        except Exception:
            pass

    # -- Monitor-Seite
    def bau_monitor(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(0, 0, 0, 0)
        self.mon_info = QLabel("QO-100-Monitor"); self.mon_info.setStyleSheet("font-family:monospace"); self.mon_info.setWordWrap(True); v.addWidget(self.mon_info)
        gb = QGroupBox("Anzeige am Board"); gl = QGridLayout(gb)
        for i, (t, c) in enumerate((("Spektrum-Seite", "page spectrum"), ("Chat-Seite", "page chat"), ("Wetter-Seite", "page weather"),
                                    ("Wasserfall an/aus", "waterfall toggle"), ("Farbe weiter", "color next"),
                                    ("Heller", "brightness +20"), ("Dunkler", "brightness -20"), ("Signale zeigen", "signals"))):
            b = QPushButton(t); b.clicked.connect(lambda _, c=c: self.cmd(c)); gl.addWidget(b, i // 4, i % 4)
        v.addWidget(gb)
        z = QHBoxLayout()
        self.kp_mon = Keypad("Empfaenger abstimmen (Frequenz in MHz):", lambda f: self.cmd("tune %.3f" % f))
        z.addWidget(self.kp_mon, 1)
        r = QVBoxLayout(); r.addStretch(1)
        for t, c in (("UPLINK 2,4 GHz (Spektrum)", "spektrum"), ("SENDER 2,4 GHz", "sender")):
            b = QPushButton(t); b.setMinimumHeight(50); b.clicked.connect(lambda _, c=c: self.gehe_zu(c)); r.addWidget(b)
        r.addStretch(1); z.addLayout(r, 1)
        v.addLayout(z); v.addStretch(1)
        return w

    def aus_monitor(self):
        d = self.mon
        sig = d.get("signals", [])
        zeilen = ["%s  IP %s  WLAN %s (%s dBm)  Seite %s  Betriebszeit %s s" % (d.get("product", "?"), d.get("ip", "?"), d.get("ssid", "?"), d.get("rssi", "?"), d.get("page", "?"), d.get("uptime_s", "?"))]
        zeilen.append("MQTT: %s   Signale: %d" % ("ja" if d.get("mqtt") else "nein", len(sig)))
        for sg in sig[:8]:
            zeilen.append("  %.3f MHz  %s kS/s%s" % (sg.get("freq_mhz", 0), sg.get("sr_ks", "?"), "  BAKE" if sg.get("beacon") else ""))
        self.mon_info.setText("\n".join(zeilen))

    def aus_status(self):
        s = self.stat
        try:
            self.f.setValue(float(s["freq"])); self.mode.setCurrentIndex(MODI.index(s["mode"]))
            self.src.setCurrentIndex(1 if s["src"] == "cq" else 0); self.amp.setValue(int(s["amp"])); self.dev.setValue(int(s["dev"]))
            self.tone.setValue(int(s["tone"])); self.maxs.setValue(int(s["max"])); self.wpm.setValue(int(s["wpm"]))
            if "sr" in s: self.sr.setValue(int(s["sr"]))
            self.inv.setChecked(s["inv"] == "1"); self.corr.setValue(int(s["corr"])); self.text.setText(s["text"].strip('"'))
        except Exception as e:
            self.logline("Status nicht lesbar: %r" % e)

    # -- Bedienung
    def uebernehmen(self):
        if not (2300 <= self.f.value() <= 2450):
            self.logline("Frequenz %.3f MHz ausserhalb 2300..2450 MHz - nicht uebernommen" % self.f.value())
            return False
        for c in ("freq %.3f" % self.f.value(), "mode " + MODI[self.mode.currentIndex()], "src " + ("cq" if self.src.currentIndex() else "tone"),
                  "tone %d" % self.tone.value(), "amp %d" % self.amp.value(), "dev %d" % self.dev.value(), "maxs %d" % self.maxs.value(),
                  "wpm %d" % self.wpm.value(), "sr %d" % self.sr.value(), "inv %d" % (1 if self.inv.isChecked() else 0), "corr %d" % self.corr.value(),
                  "text " + (self.text.text().strip() or "CQ")):
            self.cmd(c)

    def preset(self, mhz):
        self.f.setValue(mhz)
        self.cmd("freq %.3f" % mhz)

    def tx_klick(self):
        if self.stat.get("tx") == "1":
            self.cmd("stop"); return
        if self.uebernehmen() is False:
            return
        self.cmd("tx")

    def eingabe(self):
        t = self.cmdline.text().strip(); self.cmdline.clear()
        if t:
            self.cmd(t)

    def refresh_ui(self):
        idx = {"sender": 0, "spektrum": 1, "monitor": 2}.get(self.laeuft_programm, 3)
        if self.stack.currentIndex() != idx:
            self.stack.setCurrentIndex(idx)
        for k, b in self.pb.items():
            b.setStyleSheet("background:#e0a000;font-weight:bold" if k == self.laeuft_programm else "")
        self.progl.setText("Programm: %s%s" % ({"sender": "Sender 2,4 GHz", "spektrum": "Spektrum 2,4 GHz", "monitor": "QO-100-Monitor"}.get(self.laeuft_programm, "wird erkannt ..."),
                                                 ("   (Wechsel nach %s laeuft ...)" % self.ziel) if self.ziel else ""))
        ok = self.ser is not None and self.laeuft_programm == "sender"
        for w in (self.p1, self.p2, self.tx):
            w.setEnabled(ok)
        if not self.ser:
            self.zustand.setText("nicht verbunden"); self.zustand.setStyleSheet("background:#555;color:white")
            return
        if not ok:
            self.zustand.setText("Sender-Programm laeuft nicht\n(Monitor/Spektrum aktiv?)"); self.zustand.setStyleSheet("background:#555;color:white")
            return
        tx = self.stat.get("tx") == "1"
        if tx:
            if self.tx_seit is None:
                self.tx_seit = time.time(); self.logline("SENDER EIN %s MHz" % self.stat.get("freq"))
            self.zustand.setText("SENDET  %d s / %s s" % (time.time() - self.tx_seit, self.stat.get("max", "?")))
            self.zustand.setStyleSheet(("background:#ff0000;" if int(time.time() * 2) % 2 else "background:#600000;") + "color:white")
        else:
            if self.tx_seit is not None:
                self.tx_seit = None; self.logline("SENDER AUS")
            self.zustand.setText("AUS")
            self.zustand.setStyleSheet("background:#1a7a3a;color:white")
        self.tx.setText("STOP  (sendet)" if tx else "SENDEN")
        self.tx.setStyleSheet((("background:#ff0000;" if int(time.time() * 2) % 2 else "background:#600000;") if tx else "background:#2e8b3d;") + "color:white;font-weight:bold;font-size:18px")
        fk = self.stat.get("freq", "")
        self.p1.setStyleSheet("background:#e0a000;color:black;font-weight:bold" if fk == "2375.000" else "")
        self.p2.setStyleSheet("background:#e0a000;color:black;font-weight:bold" if fk == "2400.000" else "")

    def closeEvent(self, e):
        if self.stat.get("tx") == "1":
            self.cmd("stop")
        e.accept()


def main():
    global PORT_VORGABE
    if "--port" in sys.argv:
        i = sys.argv.index("--port"); PORT_VORGABE = sys.argv[i + 1]; del sys.argv[i:i + 2]
    app = QApplication(sys.argv)
    app.setApplicationName(APP_ID); app.setDesktopFileName(APP_ID)
    app.setWindowIcon(QIcon(str(HERE / "esp32_sender_256.png")))
    w = Win(); w.resize(700, 930); w.show()
    sys.exit(app.exec_())


if __name__ == "__main__":
    main()
