# Modul Bass Hadroh — ESP32 + PCM5102A

Modul trigger-to-sample untuk bass hadroh: 2 mic dinamik mendeteksi pukulan drum,
rangkaian analog (preamp → LPF pasif → komparator) mengubahnya jadi pulsa trigger,
ESP32 memutar sample bass yang tersimpan di internal flash lewat DAC I2S PCM5102A,
lalu diteruskan ke mixer. Mode & threshold diatur dari web (WiFi).

---

## 1. Blok Diagram

```
                 ┌───────────────┐   ┌────────────┐   ┌───────────────────┐
Mic Dinamik 1 ─▶ │ Preamp LM324A │─▶ │ LPF RC pasif│─▶ │ Komparator LM393 A │─▶ GPIO34 (trigger)
                 └───────────────┘   └────────────┘   └─────────┬──────────┘
                                                        threshold│ (dari GPIO32 PWM+RC)
                 ┌───────────────┐   ┌────────────┐   ┌─────────┴──────────┐
Mic Dinamik 2 ─▶ │ Preamp LM324B │─▶ │ LPF RC pasif│─▶ │ Komparator LM393 B │─▶ GPIO35 (trigger)
                 └───────────────┘   └────────────┘   └─────────┬──────────┘
                                                        threshold│ (dari GPIO33 PWM+RC)

        ┌────────────────────────────────────────────────────────────┐
        │                        ESP32 (otak modul)                  │
        │  - Baca trigger CH1/CH2 (interrupt)                        │
        │  - Mainkan sample sesuai mode aktif dari internal flash     │
        │  - Web server (WiFi) utk pilih mode & atur threshold        │
        │  - Kirim audio via I2S ke PCM5102A                          │
        └───────────────────────────┬──────────────────────────────┘
                                     │ I2S (BCK, LRCK, DATA)
                                     ▼
                          ┌────────────────────┐
                          │   DAC PCM5102A     │──▶ Output Line (L/R) ──▶ MIXER
                          └────────────────────┘
```

**Prinsip kerja threshold dari web:** LM393 tetap komparator hardware asli (cepat &
stabil), tapi tegangan referensinya (kaki `-`) **tidak** pakai trimpot fisik,
melainkan dibangkitkan dari PWM ESP32 yang disaring RC jadi tegangan DC bersih
0–3.3V. Jadi geser slider di web = ganti tegangan referensi = ganti sensitivitas
pukulan. Ini yang bikin "trisold" (threshold) bisa diatur dari web tanpa server
harus buka casing.

---

## 2. Daftar Komponen (BOM)

### Elektronik utama
| No | Komponen | Jumlah | Keterangan |
|----|----------|--------|------------|
| 1 | ESP32 DevKit V1 (38 pin, WROOM-32) | 1 | Otak sistem |
| 2 | Modul DAC PCM5102A (breakout) | 1 | I2S audio out ke mixer |
| 3 | Mic dinamik (moving coil, ± 600Ω) | 2 | Input 1 & Input 2 |
| 4 | IC LM324N (quad op-amp, DIP-14) | 1 | Preamp CH1 & CH2 |
| 5 | IC LM393N (dual komparator, DIP-8) | 1 | Trigger detector CH1 & CH2 |
| 6 | Soket IC DIP-14 & DIP-8 | 1 masing² | Supaya IC gampang dicabut |

### Resistor (1/4W 5%)
| Kode | Nilai | Jumlah | Fungsi |
|------|-------|--------|--------|
| R1, R2 | 100kΩ | 2 | Pembagi bias preamp CH1 (mid-supply) |
| R3, R4 | 100kΩ | 2 | Pembagi bias preamp CH2 |
| R5, R6 | 1kΩ | 2 | Rin gain (CH1, CH2) |
| RV1, RV2 | Trimpot 100kΩ (multiturn) | 2 | Rf — kalibrasi gain preamp CH1/CH2 |
| R7, R8 | 10kΩ | 2 | R pada LPF pasif CH1/CH2 |
| R9, R10 | 10kΩ | 2 | Pull-up output LM393 CH1/CH2 ke 3.3V |
| R11, R12 | 1MΩ | 2 | Feedback hysteresis LM393 (anti chatter) |
| R13, R14 | 10kΩ | 2 | R filter PWM→DC threshold CH1/CH2 |
| R15, R16 | 10kΩ | 2 (opsional) | Pembagi tegangan monitor level ke ADC |

### Kapasitor
| Kode | Nilai | Jumlah | Fungsi |
|------|-------|--------|--------|
| C1, C2 | 1µF film/elco | 2 | Kopling mic (AC coupling) |
| C3, C4 | 100nF (film/C0G) | 2 | LPF pasif CH1/CH2 (bareng R7/R8) |
| C5, C6 | 1µF | 2 | Filter PWM→DC threshold (bareng R13/R14) |
| C7, C8 | 100nF | 2 (opsional) | Debounce tambahan output LM393 |
| C9–C12 | 100nF keramik | 4 | Decoupling tiap IC (dekat pin VCC) |
| C13, C14 | 10µF elco | 2 | Decoupling bulk rail 3.3V |

### Lain-lain
| Komponen | Jumlah | Keterangan |
|----------|--------|------------|
| Adaptor 5V 2A + jack DC | 1 | Sumber daya utama (masuk ke VIN ESP32) |
| Jack output audio 6.35mm / XLR ke mixer | 1–2 | Sesuai input mixer |
| Konektor mic (jack 6.5mm / XLR) | 2 | Sesuai jenis mic |
| PCB/protoboard, header, kabel jumper | secukupnya | Perakitan |
| Box/enclosure | 1 | Casing modul |

> **Kenapa satu IC LM324 & satu LM393 cukup?** LM324 punya 4 op-amp (2 dipakai
> untuk preamp CH1/CH2, 2 sisanya tidak dipakai — kaki `-` dan `+` yang tak
> dipakai disambung ke titik bias tengah supaya tidak berosilasi liar).
> LM393 punya 2 komparator, pas untuk CH1 dan CH2.

---

## 3. Perhitungan Rangkaian

**Catu analog:** Seluruh rangkaian analog (LM324, LM393) disuplai dari rail
**3.3V** ESP32 (bukan 5V), supaya seluruh jalur sinyal (preamp → LPF → komparator
→ ADC monitor) aman langsung masuk GPIO ESP32 tanpa level-shifter.

**Bias mid-supply:** `Vbias = 3.3V × R2/(R1+R2) = 1.65V` (R1=R2=100k).

**Gain preamp (non-inverting):**
`Av = 1 + Rf/Rin = 1 + (0 – 100k)/1k = 1 – 101x` (RV1/RV2 trimpot untuk kalibrasi
sesuai sensitivitas mic yang dipakai).

**Low pass filter pasif (isolasi frekuensi "gebuk" bass):**
`fc = 1 / (2π × R × C) = 1 / (2π × 10kΩ × 100nF) ≈ 159 Hz`
Frekuensi di atas ini (denting/ring drum) diredam, sisa envelope bass yang
dipakai memicu komparator.

**Filter PWM → tegangan DC threshold:**
PWM ESP32 (±5kHz, resolusi 8-bit via `ledcWrite`) disaring RC:
`fc = 1 / (2π × 10kΩ × 1µF) ≈ 16 Hz` → cukup rendah untuk membuang ripple PWM,
cukup cepat untuk update saat slider digeser di web.
Nilai slider web (0–255) ≈ tegangan threshold `0–3.3V` linear.

**Hysteresis komparator:** R11/R12 (1MΩ) feedback dari output ke input `+`
menciptakan sedikit hysteresis (Schmitt trigger) agar satu pukulan tidak
memicu banyak trigger akibat noise di sekitar titik threshold.

---

## 4. Tabel Pin (ESP32 DevKit V1 — 38 pin)

### I2S ke DAC PCM5102A
| ESP32 GPIO | PCM5102A Pin | Keterangan |
|---|---|---|
| GPIO27 | BCK | Bit clock I2S |
| GPIO26 | LCK | Word select (LRCK) |
| GPIO22 | DIN | Data audio I2S |
| 3.3V | VCC | Cek label modul (umumnya 3.3–5V OK) |
| GND | GND | Ground |
| GND | SCK | Ground-kan → pakai oscillator internal modul |
| GND | FMT | Ground → format I2S standar |
| GND | DEMP | Ground → de-emphasis off |
| GND | FLT | Ground → normal filter |
| 3.3V | XSMT | HIGH → un-mute (wajib ditarik ke 3.3V, kalau LOW/floating output DIAM) |

### Jalur Trigger (dari output LM393)
| ESP32 GPIO | Fungsi |
|---|---|
| GPIO34 (input only) | Trigger CH1 (dari LM393-A output, pull-up 10k→3.3V) |
| GPIO35 (input only) | Trigger CH2 (dari LM393-B output, pull-up 10k→3.3V) |

### Jalur Threshold (PWM → RC → LM393 kaki `-`)
| ESP32 GPIO | Fungsi |
|---|---|
| GPIO32 | PWM threshold CH1 → RC (R13/C5) → LM393-A pin 2 (`-`) |
| GPIO33 | PWM threshold CH2 → RC (R14/C6) → LM393-B pin 6 (`-`) |

### (Opsional) Monitor level sinyal untuk VU di web
| ESP32 GPIO | Fungsi |
|---|---|
| GPIO36 (VP, ADC1_CH0) | Sadap output LPF CH1 (lewat pembagi R15, jaga ≤3.3V) |
| GPIO39 (VN, ADC1_CH3) | Sadap output LPF CH2 (lewat pembagi R16) |

### Lain-lain
| ESP32 GPIO | Fungsi |
|---|---|
| GPIO2 | LED status (banyak devkit sudah onboard) |
| GPIO0 | Tombol BOOT — tahan saat nyala untuk paksa mode AP WiFi |
| VIN | +5V dari adaptor |
| GND | Ground bersama seluruh rangkaian |

### Wiring IC (sesuai kaki datasheet DIP)

**LM324 (DIP-14):** pin4 = V+ (3.3V), pin11 = GND
- Op-amp A (preamp CH1): pin3(+in)=sinyal mic1+bias, pin2(-in)=Rin/Rf, pin1=out
- Op-amp B (preamp CH2): pin5(+in)=sinyal mic2+bias, pin6(-in)=Rin/Rf, pin7=out
- Op-amp C & D: tidak dipakai — kaki `+`/`-` disambung ke titik bias 1.65V,
  output dibiarkan tidak tersambung kemana-mana (floating output tidak masalah).

**LM393 (DIP-8):** pin8 = Vcc (3.3V), pin4 = GND
- Komparator A (CH1): pin3(+)=sinyal LPF1, pin2(-)=threshold CH1, pin1=output→GPIO34
- Komparator B (CH2): pin5(+)=sinyal LPF2, pin6(-)=threshold CH2, pin7=output→GPIO35

---

## 5. Mode & Sample

| Input | Jumlah Mode | Contoh isi |
|---|---|---|
| Input 1 (mic 1) | 6 mode | 6 varian bunyi bass hadroh berbeda (mis. Bass 1–6 / karakter pukulan berbeda) |
| Input 2 (mic 2) | 2 mode | 2 varian bunyi (mis. Bass Rendah / Bass Tinggi) |

Sample disimpan sebagai file **PCM 16-bit mono 16kHz raw** (bukan `.wav`, biar
firmware tidak perlu parsing header) di partisi **LittleFS** internal ESP32:

```
/samples/in1_m1.pcm   /samples/in2_m1.pcm
/samples/in1_m2.pcm   /samples/in2_m2.pcm
/samples/in1_m3.pcm
/samples/in1_m4.pcm
/samples/in1_m5.pcm
/samples/in1_m6.pcm
```

**Cara convert file suara ke format ini** (pakai `ffmpeg`, di PC):
```bash
ffmpeg -i bass1.wav -ac 1 -ar 16000 -f s16le -acodec pcm_s16le in1_m1.pcm
```
Ulangi untuk semua sample, taruh semua di folder `data/samples/` proyek ini,
lalu upload ke LittleFS ESP32 (lihat langkah instalasi di bawah).

> Partisi default ESP32 (4MB flash, skema "default") menyediakan ±1.3–3MB untuk
> LittleFS tergantung skema partisi yang dipilih — cukup untuk puluhan sample
> pendek 1–2 detik. Kalau butuh lebih banyak/panjang, pilih skema partisi
> "No OTA (Large APP)" di Arduino IDE agar jatah LittleFS lebih besar.

---

## 6. Instalasi Firmware

1. Install **Arduino IDE** + board package **ESP32 (Espressif Systems)**.
2. Install library tambahan (Library Manager): tidak ada library eksternal wajib —
   firmware ini hanya pakai library bawaan ESP32 core (`WiFi`, `WebServer`,
   `LittleFS`, `driver/i2s.h`).
3. Install plugin **"ESP32 Sketch Data Upload"** (atau gunakan `arduino-littlefs-upload`
   untuk Arduino IDE 2.x) supaya folder `data/` bisa diupload ke LittleFS.
4. Buka `firmware/hadroh_bass_module.ino`.
5. Tools → Board → pilih **ESP32 Dev Module**. Partition Scheme → pilih skema
   dengan jatah SPIFFS/LittleFS besar (mis. "Default 4MB with spiffs" atau
   "No OTA (Large APP)").
6. Upload dulu **Sketch Data** (folder `data/` berisi `index.html` +
   `samples/*.pcm`) via menu Tools → "ESP32 Sketch Data Upload".
7. Upload sketch `.ino` seperti biasa (tombol Upload).
8. Buka Serial Monitor (115200 baud) untuk lihat IP address ESP32.
9. Sambungkan HP/laptop ke WiFi **`HadrohBass`** (password default `12345678`,
   bisa diganti di kode `WIFI_AP_PASS`), buka browser ke `192.168.4.1`
   (mode Access Point) — atau ke IP yang tampil di Serial Monitor kalau modul
   berhasil konek ke WiFi rumah/gedung (mode Station, SSID/password diisi
   lewat halaman web).

---

## 7. Perakitan Singkat

1. Rakit dulu rangkaian preamp + LPF + komparator di protoboard/PCB sesuai
   tabel pin & skema di atas. Uji tiap channel pakai multimeter/osiloskop
   sebelum disambung ke ESP32 — pastikan tegangan bias ±1.65V ada di titik
   non-inverting preamp saat idle.
2. Kalibrasi gain: pukul drum pelan & keras, atur trimpot RV1/RV2 sampai
   output preamp (sebelum LPF) tidak clipping saat pukulan terkeras.
3. Sambungkan LM393 output ke GPIO34/35, threshold PWM ke GPIO32/33 (lewat
   RC), sesuai tabel.
4. Sambungkan PCM5102A ke I2S ESP32, output PCM5102A ke input mixer (level
   line-out ±2Vpp, umumnya langsung cocok ke input line mixer).
5. Nyalakan, buka web UI, uji tiap mode & geser slider threshold sambil pukul
   drum — sesuaikan sampai trigger paling responsif tapi tidak "double-trigger"
   atau salah pukul kena mic sebelah.

---

## 8. Struktur Folder Proyek

```
hadroh_bass/
├── README.md                     ← dokumen ini
├── firmware/
│   └── hadroh_bass_module.ino    ← kode ESP32
└── data/                         ← diupload ke LittleFS ESP32
    ├── index.html                ← web UI
    └── samples/
        ├── in1_m1.pcm ... in1_m6.pcm
        └── in2_m1.pcm, in2_m2.pcm
```
