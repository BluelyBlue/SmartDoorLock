// D2~D7 핀끼리 쇼트(서로 붙음) 여부 진단
// 방법: 한 핀만 LOW 로 내리고 나머지는 내부 풀업(HIGH)으로 둔 뒤,
//       다른 핀이 LOW 로 따라 내려가면 두 핀이 붙어 있는 것.
// 시리얼 모니터 9600 baud 로 결과 확인. 아두이노 RESET 버튼을 누르면 다시 검사.

const byte PINS[] = {2, 3, 4, 5, 6, 7};
const byte N = sizeof(PINS);

void setup() {
  Serial.begin(9600);
  delay(500);
  Serial.println();
  Serial.println(F("=== D2~D7 쇼트 검사 ==="));

  int shorts = 0;
  for (byte i = 0; i < N; i++) {
    for (byte k = 0; k < N; k++) pinMode(PINS[k], INPUT_PULLUP);
    pinMode(PINS[i], OUTPUT);
    digitalWrite(PINS[i], LOW);
    delay(5);
    for (byte j = i + 1; j < N; j++) {
      if (digitalRead(PINS[j]) == LOW) {
        Serial.print(F("쇼트 발견: D"));
        Serial.print(PINS[i]);
        Serial.print(F(" <-> D"));
        Serial.println(PINS[j]);
        shorts++;
      }
    }
  }
  for (byte k = 0; k < N; k++) pinMode(PINS[k], INPUT);

  if (shorts == 0) Serial.println(F("쇼트 없음 (D2~D7 모두 따로 떨어져 있음)"));
  Serial.println(F("=== 검사 끝 ==="));
}

void loop() {}
