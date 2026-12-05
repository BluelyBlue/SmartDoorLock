/*
 * 원격 디지털 도어락 - 아두이노 IO 제어 스케치
 * 라즈베리파이와 USB 시리얼(9600bps)로 줄 단위 명령을 주고받습니다.
 *
 * 명령 (끝에 \n)            응답
 *   PING                     PONG
 *   SET <pin> <0|1>          OK SET <pin> <val>
 *   PULSE <pin> <ms>         OK PULSE <pin> <ms>   (ms 동안 HIGH 후 자동 LOW, 논블로킹)
 *   GET                      STATE 2:0,3:1,...
 *   그 외                     ERR ...
 */

const unsigned long BAUD = 9600;

// 라즈베리파이 app.py 의 PINS 와 동일하게 맞추세요
const byte OUTPUT_PINS[] = {2, 3, 4, 5, 6, 7, 8, 13};
const byte N_PINS = sizeof(OUTPUT_PINS);

// 릴레이 모듈이 LOW 에서 동작(Active-LOW)하면 true 로 바꾸세요
const bool ACTIVE_LOW = false;

byte          pinState[N_PINS];   // 논리 상태 (1 = 켜짐)
unsigned long pulseEnd[N_PINS];   // 0 이면 펄스 없음

String buf;

int indexOf(int pin) {
  for (byte i = 0; i < N_PINS; i++) if (OUTPUT_PINS[i] == pin) return i;
  return -1;
}

void writePin(byte i, byte on) {
  pinState[i] = on;
  digitalWrite(OUTPUT_PINS[i], (on ^ ACTIVE_LOW) ? HIGH : LOW);
}

void setup() {
  Serial.begin(BAUD);
  for (byte i = 0; i < N_PINS; i++) {
    pinMode(OUTPUT_PINS[i], OUTPUT);
    writePin(i, 0);
    pulseEnd[i] = 0;
  }
  buf.reserve(32);
}

void handle(String line) {
  line.trim();
  if (line.length() == 0) return;

  int s1 = line.indexOf(' ');
  String cmd = (s1 < 0) ? line : line.substring(0, s1);
  cmd.toUpperCase();
  String rest = (s1 < 0) ? "" : line.substring(s1 + 1);
  int s2 = rest.indexOf(' ');
  long a = rest.substring(0, s2 < 0 ? rest.length() : s2).toInt();
  long b = (s2 < 0) ? 0 : rest.substring(s2 + 1).toInt();

  if (cmd == "PING") {
    Serial.println("PONG");
  } else if (cmd == "GET") {
    Serial.print("STATE ");
    for (byte i = 0; i < N_PINS; i++) {
      if (i) Serial.print(',');
      Serial.print(OUTPUT_PINS[i]); Serial.print(':'); Serial.print(pinState[i]);
    }
    Serial.println();
  } else if (cmd == "SET" || cmd == "PULSE") {
    int i = indexOf(a);
    if (i < 0) { Serial.println("ERR PIN"); return; }
    if (cmd == "SET") {
      pulseEnd[i] = 0;
      writePin(i, b ? 1 : 0);
      Serial.print("OK SET "); Serial.print(a); Serial.print(' '); Serial.println(b ? 1 : 0);
    } else {
      if (b < 10) b = 10;
      writePin(i, 1);
      pulseEnd[i] = millis() + (unsigned long)b;
      if (pulseEnd[i] == 0) pulseEnd[i] = 1;
      Serial.print("OK PULSE "); Serial.print(a); Serial.print(' '); Serial.println(b);
    }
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

  unsigned long now = millis();
  for (byte i = 0; i < N_PINS; i++) {
    if (pulseEnd[i] && (long)(now - pulseEnd[i]) >= 0) {
      pulseEnd[i] = 0;
      writePin(i, 0);
    }
  }
}
