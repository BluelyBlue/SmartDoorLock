/*
 * 원격 디지털 도어락 - 아두이노 스케치
 * (카메라는 라즈베리파이가 직접 처리하므로 아두이노는 문만 담당)
 *
 * 라즈베리파이 → 아두이노 시리얼 명령 (9600bps, 한 줄 = 명령 1개, 끝에 \n)
 *
 *   명령          동작                         응답
 *   DOOR_OPEN     서보(D8) 90도 + LED(D7) ON   OK DOOR_OPEN
 *   DOOR_CLOSE    서보(D8) 0도  + LED(D7) OFF  OK DOOR_CLOSE
 *   STATUS        현재 상태 보고               STATE DOOR=0
 *   PING          연결 확인                    PONG
 *   그 외                                      ERR UNKNOWN
 *
 * 배선
 *   D8  → 서보 신호선 (주황/노랑),  5V → 서보 빨강,  GND → 서보 갈색/검정
 *   D7  → 저항 220Ω → LED 긴 다리(+),  LED 짧은 다리(−) → GND
 */
#include <Servo.h>

const unsigned long BAUD = 9600;

const byte LED_PIN   = 7;    // 문 열림 표시 LED
const byte SERVO_PIN = 8;    // 서보모터 신호선

const int ANGLE_CLOSED = 0;  // 닫힘 각도
const int ANGLE_OPEN   = 90; // 열림 각도

Servo servo;
bool doorOpen = false;
String buf;

void setDoor(bool open) {
  doorOpen = open;
  servo.write(open ? ANGLE_OPEN : ANGLE_CLOSED);
  digitalWrite(LED_PIN, open ? HIGH : LOW);
  digitalWrite(LED_BUILTIN, open ? HIGH : LOW);   // 보드 L LED도 같이 (확인용)
}

void setup() {
  Serial.begin(BAUD);
  pinMode(LED_PIN, OUTPUT);
  pinMode(LED_BUILTIN, OUTPUT);
  servo.attach(SERVO_PIN);
  setDoor(false);   // 전원 켜지면 문 닫힘
  buf.reserve(32);
}

void handle(String cmd) {
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if      (cmd == "DOOR_OPEN")  { setDoor(true);  Serial.println("OK DOOR_OPEN"); }
  else if (cmd == "DOOR_CLOSE") { setDoor(false); Serial.println("OK DOOR_CLOSE"); }
  else if (cmd == "STATUS")     { Serial.print("STATE DOOR="); Serial.println(doorOpen ? 1 : 0); }
  else if (cmd == "PING")       { Serial.println("PONG"); }
  else                          { Serial.println("ERR UNKNOWN"); }
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (buf.length()) { handle(buf); buf = ""; }
    } else if (buf.length() < 31) {
      buf += c;
    }
  }
}
