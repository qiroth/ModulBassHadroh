/*
  ============================================================
   MODUL BASS HADROH — ESP32 + PCM5102A
  ============================================================
   - 2 input trigger (dari komparator LM393, lewat rangkaian
     mic dinamik -> preamp LM324 -> LPF pasif -> LM393)
   - Input 1 : 6 mode sample
   - Input 2 : 2 mode sample
   - Threshold tiap channel diatur dari web (dikirim ke
     rangkaian lewat PWM+RC jadi tegangan referensi komparator)
   - Sample audio disimpan di LittleFS internal ESP32, format
     PCM16 mono 16kHz raw (tanpa header wav)
   - Output audio lewat I2S ke DAC PCM5102A -> mixer
   - Web UI (index.html) disajikan dari LittleFS, kontrol lewat
     endpoint HTTP sederhana (GET dengan query string)

   Library yang dipakai HANYA bawaan ESP32 core:
   WiFi, WebServer, LittleFS, driver/i2s.h
  ============================================================
*/

#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include "driver/i2s.h"

// ------------------- KONFIGURASI PIN -------------------
#define PIN_I2S_BCK     27
#define PIN_I2S_LRCK    26
#define PIN_I2S_DATA    22

#define PIN_TRIG_CH1    34   // dari output LM393-A
#define PIN_TRIG_CH2    35   // dari output LM393-B

#define PIN_THRESH_CH1  32   // PWM -> RC -> LM393-A kaki (-)
#define PIN_THRESH_CH2  33   // PWM -> RC -> LM393-B kaki (-)

#define PIN_ENV_CH1     36   // opsional, monitor level (VP)
#define PIN_ENV_CH2     39   // opsional, monitor level (VN)

#define PIN_LED_STATUS  2
#define PIN_BOOT_BTN    0

// ------------------- KONFIGURASI WIFI -------------------
const char* WIFI_AP_SSID = "HadrohBass";
const char* WIFI_AP_PASS = "12345678";   // ganti sesuai kebutuhan, min 8 karakter

// ------------------- KONFIGURASI AUDIO -------------------
#define SAMPLE_RATE     16000
#define I2S_PORT        I2S_NUM_0
#define AUDIO_FRAME_CNT 128     // jumlah sample per blok proses

// ------------------- STATE GLOBAL -------------------
WebServer server(80);

const int MODE_COUNT_CH1 = 6;
const int MODE_COUNT_CH2 = 2;

int currentModeCh1 = 1;   // 1..6
int currentModeCh2 = 1;   // 1..2

// threshold slider 0-255 (dikirim juga sebagai duty PWM)
volatile uint8_t thresholdCh1 = 90;
volatile uint8_t thresholdCh2 = 90;

// LEDC channel untuk PWM threshold
#define LEDC_CH_TH1   0
#define LEDC_CH_TH2   1
#define LEDC_FREQ     5000
#define LEDC_RES_BITS 8

// debounce trigger
volatile unsigned long lastTrigTime[2] = {0, 0};
volatile bool trigFlag[2] = {false, false};
const unsigned long REFRACTORY_MS = 120;

// voice player state (1 voice per channel, cukup untuk kebutuhan modul ini)
struct Voice {
  File   file;
  bool   active;
};
Voice voice[2];

// ------------------- ISR TRIGGER -------------------
void IRAM_ATTR isrTrigCh1() {
  unsigned long now = millis();
  if (now - lastTrigTime[0] > REFRACTORY_MS) {
    lastTrigTime[0] = now;
    trigFlag[0] = true;
  }
}

void IRAM_ATTR isrTrigCh2() {
  unsigned long now = millis();
  if (now - lastTrigTime[1] > REFRACTORY_MS) {
    lastTrigTime[1] = now;
    trigFlag[1] = true;
  }
}

// ------------------- HELPER: nama file sample -------------------
String sampleFileName(int input, int mode) {
  char buf[32];
  snprintf(buf, sizeof(buf), "/samples/in%d_m%d.pcm", input, mode);
  return String(buf);
}

// mulai memutar sample untuk channel tertentu (0=CH1, 1=CH2)
void startVoice(int ch) {
  int input = ch + 1;
  int mode  = (ch == 0) ? currentModeCh1 : currentModeCh2;
  String path = sampleFileName(input, mode);

  if (voice[ch].active) voice[ch].file.close();

  voice[ch].file = LittleFS.open(path, "r");
  if (!voice[ch].file) {
    Serial.printf("[AUDIO] Sample tidak ditemukan: %s\n", path.c_str());
    voice[ch].active = false;
    return;
  }
  voice[ch].active = true;
}

// ------------------- I2S INIT -------------------
void setupI2S() {
  i2s_config_t cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 8,
    .dma_buf_len = 256,
    .use_apll = false,
    .tx_desc_auto_clear = true
  };
  i2s_pin_config_t pins = {
    .bck_io_num = PIN_I2S_BCK,
    .ws_io_num = PIN_I2S_LRCK,
    .data_out_num = PIN_I2S_DATA,
    .data_in_num = I2S_PIN_NO_CHANGE
  };
  i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
  i2s_set_pin(I2S_PORT, &pins);
}

// ------------------- TASK AUDIO (core 0) -------------------
void audioTask(void *param) {
  int16_t bufL, bufR;
  int16_t stereoOut[2];

  for (;;) {
    // proses trigger flag (buka file sample baru bila ada pukulan)
    if (trigFlag[0]) { trigFlag[0] = false; startVoice(0); }
    if (trigFlag[1]) { trigFlag[1] = false; startVoice(1); }

    int32_t mix = 0;
    int16_t s1 = 0, s2 = 0;

    if (voice[0].active) {
      if (voice[0].file.available() >= 2) {
        voice[0].file.read((uint8_t*)&s1, 2);
      } else {
        voice[0].active = false;
        voice[0].file.close();
        s1 = 0;
      }
    }
    if (voice[1].active) {
      if (voice[1].file.available() >= 2) {
        voice[1].file.read((uint8_t*)&s2, 2);
      } else {
        voice[1].active = false;
        voice[1].file.close();
        s2 = 0;
      }
    }

    // mixing sederhana + soft clip
    mix = (int32_t)s1 + (int32_t)s2;
    if (mix > 32767) mix = 32767;
    if (mix < -32768) mix = -32768;

    stereoOut[0] = (int16_t)mix;  // Left
    stereoOut[1] = (int16_t)mix;  // Right (mono digandakan)

    size_t written;
    i2s_write(I2S_PORT, stereoOut, sizeof(stereoOut), &written, portMAX_DELAY);
  }
}

// ------------------- WEB HANDLERS -------------------
void handleRoot() {
  File f = LittleFS.open("/index.html", "r");
  if (!f) { server.send(404, "text/plain", "index.html tidak ditemukan di LittleFS"); return; }
  server.streamFile(f, "text/html");
  f.close();
}

void handleStatus() {
  String json = "{";
  json += "\"mode1\":" + String(currentModeCh1) + ",";
  json += "\"mode2\":" + String(currentModeCh2) + ",";
  json += "\"thresh1\":" + String(thresholdCh1) + ",";
  json += "\"thresh2\":" + String(thresholdCh2) + ",";
  json += "\"ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"sta_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false");
  json += "}";
  server.send(200, "application/json", json);
}

void handleSetMode() {
  if (!server.hasArg("input") || !server.hasArg("mode")) {
    server.send(400, "text/plain", "parameter kurang"); return;
  }
  int input = server.arg("input").toInt();
  int mode  = server.arg("mode").toInt();

  if (input == 1 && mode >= 1 && mode <= MODE_COUNT_CH1) {
    currentModeCh1 = mode;
  } else if (input == 2 && mode >= 1 && mode <= MODE_COUNT_CH2) {
    currentModeCh2 = mode;
  } else {
    server.send(400, "text/plain", "input/mode tidak valid"); return;
  }
  server.send(200, "text/plain", "OK");
}

void handleSetThreshold() {
  if (!server.hasArg("ch") || !server.hasArg("value")) {
    server.send(400, "text/plain", "parameter kurang"); return;
  }
  int ch = server.arg("ch").toInt();
  int value = constrain(server.arg("value").toInt(), 0, 255);

  if (ch == 1) {
    thresholdCh1 = value;
    ledcWrite(LEDC_CH_TH1, thresholdCh1);
  } else if (ch == 2) {
    thresholdCh2 = value;
    ledcWrite(LEDC_CH_TH2, thresholdCh2);
  } else {
    server.send(400, "text/plain", "channel tidak valid"); return;
  }
  server.send(200, "text/plain", "OK");
}

// ------------------- WIFI SETUP -------------------
void setupWifi() {
  // Selalu nyalakan Access Point supaya modul selalu bisa diakses
  // walau tidak ada WiFi rumah/gedung tersedia.
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS);
  Serial.print("[WIFI] AP aktif, IP: ");
  Serial.println(WiFi.softAPIP());

  // Coba koneksi STA kalau ada file konfigurasi tersimpan
  if (LittleFS.exists("/wifi_cfg.txt")) {
    File f = LittleFS.open("/wifi_cfg.txt", "r");
    String ssid = f.readStringUntil('\n');
    String pass = f.readStringUntil('\n');
    ssid.trim(); pass.trim();
    f.close();

    if (ssid.length() > 0) {
      WiFi.begin(ssid.c_str(), pass.c_str());
      Serial.printf("[WIFI] Mencoba konek ke '%s' ...\n", ssid.c_str());
      unsigned long start = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
        delay(300);
        Serial.print(".");
      }
      if (WiFi.status() == WL_CONNECTED) {
        Serial.print("\n[WIFI] Terhubung, IP STA: ");
        Serial.println(WiFi.localIP());
      } else {
        Serial.println("\n[WIFI] Gagal konek STA, tetap pakai mode AP.");
      }
    }
  }
}

// endpoint untuk menyimpan SSID/password WiFi rumah dari web UI
void handleSetWifi() {
  if (!server.hasArg("ssid")) { server.send(400, "text/plain", "ssid kosong"); return; }
  String ssid = server.arg("ssid");
  String pass = server.hasArg("pass") ? server.arg("pass") : "";

  File f = LittleFS.open("/wifi_cfg.txt", "w");
  f.println(ssid);
  f.println(pass);
  f.close();

  server.send(200, "text/plain", "Tersimpan. Modul akan restart...");
  delay(500);
  ESP.restart();
}

// ------------------- SETUP -------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n[BOOT] Modul Bass Hadroh");

  pinMode(PIN_TRIG_CH1, INPUT);   // pull-up sudah dari resistor eksternal
  pinMode(PIN_TRIG_CH2, INPUT);
  pinMode(PIN_LED_STATUS, OUTPUT);
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);

  if (!LittleFS.begin(true)) {
    Serial.println("[FS] Gagal mount LittleFS!");
  }

  // setup PWM threshold (LEDC)
  ledcSetup(LEDC_CH_TH1, LEDC_FREQ, LEDC_RES_BITS);
  ledcAttachPin(PIN_THRESH_CH1, LEDC_CH_TH1);
  ledcWrite(LEDC_CH_TH1, thresholdCh1);

  ledcSetup(LEDC_CH_TH2, LEDC_FREQ, LEDC_RES_BITS);
  ledcAttachPin(PIN_THRESH_CH2, LEDC_CH_TH2);
  ledcWrite(LEDC_CH_TH2, thresholdCh2);

  // trigger interrupt (LM393 output open-collector, LOW saat trigger aktif)
  attachInterrupt(digitalPinToInterrupt(PIN_TRIG_CH1), isrTrigCh1, FALLING);
  attachInterrupt(digitalPinToInterrupt(PIN_TRIG_CH2), isrTrigCh2, FALLING);

  setupI2S();
  setupWifi();

  // routing web server
  server.on("/", handleRoot);
  server.on("/api/status", handleStatus);
  server.on("/api/mode", handleSetMode);
  server.on("/api/threshold", handleSetThreshold);
  server.on("/api/wifi", handleSetWifi);
  server.serveStatic("/index.html", LittleFS, "/index.html");
  server.begin();
  Serial.println("[WEB] Server aktif di port 80");

  // task audio dijalankan terpisah di core 0 supaya tidak keganggu web server
  xTaskCreatePinnedToCore(audioTask, "audioTask", 4096, NULL, 2, NULL, 0);

  digitalWrite(PIN_LED_STATUS, HIGH);
}

// ------------------- LOOP -------------------
void loop() {
  server.handleClient();
  // LED status berkedip pelan tanda sistem hidup normal
  static unsigned long lastBlink = 0;
  if (millis() - lastBlink > 1000) {
    lastBlink = millis();
    digitalWrite(PIN_LED_STATUS, !digitalRead(PIN_LED_STATUS));
  }
}
