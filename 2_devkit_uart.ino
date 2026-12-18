// بوردة 2: ESP32 DevKit - نسخة جديدة على نفس التوصيلات
// محتاجة مكتبة: ESP32Servo (من Library Manager)
// التغيير: السرعة بتتحكم فيها بـ ESP32PWM (من نفس المكتبة) بدل analogWrite
// عشان ميحصلش تعارض مع السيرفوهات

#include <ESP32Servo.h>

// ---------- الدرايفر L298N (نفس التوصيلات) ----------
#define IN1_PIN   25
#define IN2_PIN   26
#define ENA_PIN   27
#define IN3_PIN   18
#define IN4_PIN   19
#define ENB_PIN   23

const bool MOTOR_FORWARD = true;   // لو السير بيلف ناحية غلط، خليها false

// سرعة السير من 0 لـ 255. ابدأي بـ 200 وقلّليها لو عايزاه أبطأ
const int MOTOR_SPEED = 180;
// دفعة بداية بسرعة كاملة عشان المواتير تتحرك (بالمللي ثانية)
const unsigned long KICK_MS = 400;

// ---------- الكام عن طريق UART2 ----------
#define CAM_RX_PIN       16   // RX2: يتوصل بـ TX (GPIO1) في الكام

// ---------- السنسورات والسيرفوهات ----------
#define IR_RED_PIN       32
#define IR_GREEN_PIN     33
#define SERVO_RED_PIN    21
#define SERVO_GREEN_PIN  22

const int IR_ACTIVE = LOW;    // لو السنسور بيدي HIGH لما يشوف جسم، خليها HIGH

// ---------- إعدادات السيرفو ----------
const int SERVO_REST = 0;
const int SERVO_PUSH = 90;
const unsigned long PUSH_MS = 600;
const unsigned long COOLDOWN_MS = 1500;
const unsigned long COLOR_HOLD_MS = 3000;

enum Color { UNKNOWN = 0, RED = 1, GREEN = 2 };

struct Pusher {
  Servo servo;
  bool pushing = false;
  unsigned long pushStart = 0;
  unsigned long lastTrigger = 0;
};
Pusher redP, greenP;

ESP32PWM pwmA, pwmB;

Color lastColor = UNKNOWN;
unsigned long lastColorTime = 0;

void startPush(Pusher &p, unsigned long now) {
  p.servo.write(SERVO_PUSH);
  p.pushing = true;
  p.pushStart = now;
  p.lastTrigger = now;
}

void updatePusher(Pusher &p, unsigned long now) {
  if (p.pushing && now - p.pushStart >= PUSH_MS) {
    p.servo.write(SERVO_REST);
    p.pushing = false;
  }
}

void startConveyor() {
  pinMode(IN1_PIN, OUTPUT);
  pinMode(IN2_PIN, OUTPUT);
  pinMode(IN3_PIN, OUTPUT);
  pinMode(IN4_PIN, OUTPUT);

  digitalWrite(IN1_PIN, MOTOR_FORWARD ? HIGH : LOW);
  digitalWrite(IN2_PIN, MOTOR_FORWARD ? LOW : HIGH);
  digitalWrite(IN3_PIN, MOTOR_FORWARD ? HIGH : LOW);
  digitalWrite(IN4_PIN, MOTOR_FORWARD ? LOW : HIGH);

  pwmA.attachPin(ENA_PIN, 1000, 8);   // 1kHz, 8 bit (0-255)
  pwmB.attachPin(ENB_PIN, 1000, 8);

  // دفعة بداية بسرعة كاملة ثم نزول للسرعة المطلوبة
  pwmA.write(255);
  pwmB.write(255);
  delay(KICK_MS);
  pwmA.write(MOTOR_SPEED);
  pwmB.write(MOTOR_SPEED);
}

// قراءة سطور الكام: C:R أو C:G أو C:N
String camLine = "";
void readCamera(unsigned long now) {
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c == '\n') {
      camLine.trim();
      if (camLine == "C:R")      { lastColor = RED;   lastColorTime = now; Serial.println("got RED"); }
      else if (camLine == "C:G") { lastColor = GREEN; lastColorTime = now; Serial.println("got GREEN"); }
      camLine = "";
    } else if (c != '\r') {
      if (camLine.length() < 40) camLine += c;
      else camLine = "";
    }
  }
}

void setup() {
  Serial.begin(115200);

  Serial2.begin(115200, SERIAL_8N1, CAM_RX_PIN, -1);   // استقبال بس
  pinMode(IR_RED_PIN, INPUT);
  pinMode(IR_GREEN_PIN, INPUT);

  // نفتح كل التايمرات: السيرفوهات والمواتير ياخدوا براحتهم
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);

  redP.servo.setPeriodHertz(50);
  greenP.servo.setPeriodHertz(50);
  redP.servo.attach(SERVO_RED_PIN, 500, 2400);
  greenP.servo.attach(SERVO_GREEN_PIN, 500, 2400);
  redP.servo.write(SERVO_REST);
  greenP.servo.write(SERVO_REST);

  startConveyor();   // السير يشتغل

  Serial.println("Ready");
}

void loop() {
  unsigned long now = millis();

  // 1) اللون القادم من الكام
  readCamera(now);

  Color active = (now - lastColorTime <= COLOR_HOLD_MS) ? lastColor : UNKNOWN;

  // 2) السنسورات
  bool irRed   = (digitalRead(IR_RED_PIN)   == IR_ACTIVE);
  bool irGreen = (digitalRead(IR_GREEN_PIN) == IR_ACTIVE);

  // طباعة للتشخيص كل 300ms (احذفيها بعد ما تخلصي الضبط)
  static unsigned long t = 0;
  if (now - t > 300) {
    t = now;
    Serial.printf("IR1=%d IR2=%d color=%d\n", irRed, irGreen, active);
  }

  // أحمر + IR1 → سيرفو1
  if (irRed && active == RED && !redP.pushing && now - redP.lastTrigger > COOLDOWN_MS) {
    startPush(redP, now);
    lastColor = UNKNOWN;
    Serial.println(">> RED servo push");
  }

  // أخضر + IR2 → سيرفو2
  if (irGreen && active == GREEN && !greenP.pushing && now - greenP.lastTrigger > COOLDOWN_MS) {
    startPush(greenP, now);
    lastColor = UNKNOWN;
    Serial.println(">> GREEN servo push");
  }

  updatePusher(redP, now);
  updatePusher(greenP, now);
}
