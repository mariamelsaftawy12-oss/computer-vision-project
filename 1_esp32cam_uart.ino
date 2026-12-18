// بوردة 1: ESP32-CAM - بتحدد اللون وتبعته للـ DevKit عن طريق UART
// بتبعت سطر كل فريم: C:R (أحمر) أو C:G (أخضر) أو C:N (unknown)
// التوصيل: TX الكام (GPIO1) ← RX2 (GPIO16) في الـ DevKit + GND مشترك

#include "esp_camera.h"

#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

#define STATUS_LED       33   // LOW = منوّر

// ---------- إعدادات كشف اللون ----------
const int ROI_SIZE      = 40;
const int MIN_SAT       = 100;
const int MIN_VAL       = 60;
const float MIN_RATIO   = 0.25;
const int RED_H1_MAX    = 15;
const int RED_H2_MIN    = 345;
const int GREEN_H_MIN   = 75;
const int GREEN_H_MAX   = 165;

// ---------- التمليس ----------
const int HISTORY   = 7;
const int MIN_VOTES = 4;

enum Color { UNKNOWN = 0, RED = 1, GREEN = 2 };
Color history[HISTORY];
int histIdx = 0;
Color stableState = UNKNOWN;

void setupCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size   = FRAMESIZE_QQVGA;
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_LATEST;
  config.fb_location  = CAMERA_FB_IN_PSRAM;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    while (true) delay(1000);
  }

  sensor_t *s = esp_camera_sensor_get();
  s->set_whitebal(s, 0);
  s->set_awb_gain(s, 0);
  s->set_exposure_ctrl(s, 0);
  s->set_aec_value(s, 300);
  s->set_gain_ctrl(s, 0);
  s->set_agc_gain(s, 5);
  s->set_brightness(s, 0);
  s->set_saturation(s, 1);

  delay(500);
  for (int i = 0; i < 5; i++) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
  }
}

void rgbToHsv(uint8_t r, uint8_t g, uint8_t b, int &h, int &s, int &v) {
  int mx = max(r, max(g, b));
  int mn = min(r, min(g, b));
  int d = mx - mn;
  v = mx;
  s = (mx == 0) ? 0 : (d * 255) / mx;
  if (d == 0) { h = 0; return; }
  if (mx == r)      h = 60 * (g - b) / d;
  else if (mx == g) h = 120 + 60 * (b - r) / d;
  else              h = 240 + 60 * (r - g) / d;
  if (h < 0) h += 360;
}

Color detectFrame(camera_fb_t *fb, float &redRatio, float &greenRatio) {
  int w = fb->width, hgt = fb->height;
  int x0 = (w - ROI_SIZE) / 2;
  int y0 = (hgt - ROI_SIZE) / 2;
  int redCnt = 0, greenCnt = 0, total = ROI_SIZE * ROI_SIZE;

  for (int y = y0; y < y0 + ROI_SIZE; y++) {
    for (int x = x0; x < x0 + ROI_SIZE; x++) {
      int i = (y * w + x) * 2;
      uint16_t p = (fb->buf[i] << 8) | fb->buf[i + 1];
      uint8_t r = ((p >> 11) & 0x1F) << 3;
      uint8_t g = ((p >> 5)  & 0x3F) << 2;
      uint8_t b = (p & 0x1F) << 3;

      int h, s, v;
      rgbToHsv(r, g, b, h, s, v);
      if (s < MIN_SAT || v < MIN_VAL) continue;

      if (h <= RED_H1_MAX || h >= RED_H2_MIN) redCnt++;
      else if (h >= GREEN_H_MIN && h <= GREEN_H_MAX) greenCnt++;
    }
  }

  redRatio   = (float)redCnt / total;
  greenRatio = (float)greenCnt / total;

  if (redRatio >= MIN_RATIO && redRatio > greenRatio)   return RED;
  if (greenRatio >= MIN_RATIO && greenRatio > redRatio) return GREEN;
  return UNKNOWN;
}

Color smooth(Color c) {
  history[histIdx] = c;
  histIdx = (histIdx + 1) % HISTORY;

  int votes[3] = {0, 0, 0};
  for (int i = 0; i < HISTORY; i++) votes[history[i]]++;

  for (int k = 1; k <= 2; k++) {
    if (votes[k] >= MIN_VOTES) { stableState = (Color)k; return stableState; }
  }
  if (votes[UNKNOWN] >= MIN_VOTES) stableState = UNKNOWN;
  return stableState;
}

void setup() {
  Serial.begin(115200);

  pinMode(STATUS_LED, OUTPUT);
  digitalWrite(STATUS_LED, HIGH);
  // وميض 3 مرات = الكام اشتغلت والكود بدأ
  for (int i = 0; i < 3; i++) {
    digitalWrite(STATUS_LED, LOW);  delay(200);
    digitalWrite(STATUS_LED, HIGH); delay(200);
  }

  for (int i = 0; i < HISTORY; i++) history[i] = UNKNOWN;
  setupCamera();
  Serial.println("Ready");
}

void loop() {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) { Serial.println("Capture failed"); delay(100); return; }

  float rr, gr;
  Color raw = detectFrame(fb, rr, gr);
  esp_camera_fb_return(fb);

  Color result = smooth(raw);

  Serial.println(result == RED ? "C:R" : (result == GREEN ? "C:G" : "C:N"));
  digitalWrite(STATUS_LED,    result == UNKNOWN ? HIGH : LOW);

  const char *names[] = {"unknown", "RED", "GREEN"};
  Serial.printf("red=%.2f green=%.2f stable=%s\n", rr, gr, names[result]);

  delay(100);
}
