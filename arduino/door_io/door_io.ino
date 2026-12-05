/*
 * 원격 디지털 도어락 - 아두이노 스케치 (서보모터 + LED)
 *
 * 문 열기: 서보 90도 + LED ON
 * 문 닫기: 서보 0도  + LED OFF
 *
 * 배선
 *   D8  → 서보 신호선 (주황/노랑)
 *   5V  → 서보 전원선 (빨강)      ※ 서보가 버벅이거나 아두이노가 재부팅되면 외부 5V 전원 사용 (GND는 아두이노와 공통)
 *   GND → 서보 접지선 (갈색/검정)
 *   D7  → 저항(220Ω) → LED 긴 다리(+),  LED 짧은 다리(−) → GND
 *
 * 라즈베리파이와 USB 시리얼(9600bps)로 한 줄 명령을 주고받습니다.
 *   명령                   응답
 *   SET 7 1  또는 OPEN     OK SET 7 1     (문 열기)
 *   SET 7 0  또는 CLOSE    OK SET 7 0     (문 닫기)
 *   GET                    STATE 7:0  /  STATE 7:1
 *   PING                   PONG
 */
#include <Servo.h>

const unsigned long BAUD = 9600;

const byte LED_PIN   = 7;    // 문 열림 표시 LED
const byte SERVO_PIN = 8;    // 서보모터 신호선
const byte DOOR_ID   = 7;    // 라즈베리파이가 보내는 SET 7 x 의 7 (app.py 의 LOCK_PIN)

const int ANGLE_CLOSED = 0;  // 닫힘 각도
const int ANGLE_OPEN   = 90; // 열림 각도

Servo servo;
bool doorOpen = false;
String buf;

void setDoor(bool open) {
  doorOpen = open;
  servo.write(open ? ANGLE_OPEN : ANGLE_CLOSED);
  digitalWrite(LED_PIN, open ? HIGH : LOW);
  digitalWrite(LED_BUILTIN, open ? HIGH : LOW);   // 보드의 L LED도 같이 (확인용)
}

void setup() {
  Serial.begin(BAUD);
  pinMode(LED_PIN, OUTPUT);
  pinMode(LED_BUILTIN, OUTPUT);
  servo.attach(SERVO_PIN);
  setDoor(false);            // 전원 켜지면 닫힘 상태로 시작
  buf.reserve(32);
}

void reply(bool open) {
  Serial.print("OK SET ");
  Serial.print(DOOR_ID);
  Serial.print(' ');
  Serial.println(open ? 1 : 0);
}

void handle(String line) {
  line.trim();
  if (line.length() == 0) return;
  line.toUpperCase();

  if (line == "PING") {
    Serial.println("PONG");
  } else if (line == "GET") {
    Serial.print("STATE ");
    Serial.print(DOOR_ID);
    Serial.print(':');
    Serial.println(doorOpen ? 1 : 0);
  } else if (line == "OPEN") {
    setDoor(true);  reply(true);
  } else if (line == "CLOSE") {
    setDoor(false); reply(false);
  } else if (line.startsWith("SET ")) {
    // "SET 7 1" 형식
    String rest = line.substring(4);
    int sp = rest.indexOf(' ');
    if (sp < 0) { Serial.println("ERR FORMAT"); return; }
    int id  = rest.substring(0, sp).toInt();
    int val = rest.substring(sp + 1).toInt();
    if (id != DOOR_ID) { Serial.println("ERR PIN"); return; }
    setDoor(val != 0);
    reply(val != 0);
  } else {
    Serial.println("ERR UNKNOWN");
  }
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
