/*
 * D5, D6 출력 핀 LED 테스트
 *
 * 배선 (LED 2개):
 *   D5 -> 220Ω -> LED(+ 긴 다리) , LED(- 짧은 다리) -> GND
 *   D6 -> 220Ω -> LED(+ 긴 다리) , LED(- 짧은 다리) -> GND
 *
 * 1.5초마다 4가지 상태를 차례로 바꿈:
 *   1) 둘 다 끔   2) D5만 켬   3) D6만 켬   4) 둘 다 켬
 *
 * 시리얼 모니터(9600 baud)에는 "보낸 값"과, 핀에서 실제로 읽힌 값을 같이 출력.
 * 출력으로 설정된 핀도 digitalRead 하면 실제 핀 전압을 읽을 수 있음.
 * 정상이라면 LED 와 읽힌 값이 보낸 값과 항상 같아야 함.
 * "D5만 켬"인데 D6 LED 도 켜지거나(희미하게라도) 읽힌 값이 다르면 그 핀이 고장.
 */

const byte LED_A = 5;
const byte LED_B = 6;

const char* const NAMES[4] = {"둘 다 끔", "D5만 켬", "D6만 켬", "둘 다 켬"};

void setup() {
  Serial.begin(9600);
  pinMode(LED_A, OUTPUT);
  pinMode(LED_B, OUTPUT);
  Serial.println();
  Serial.println(F("=== D5 / D6 LED 테스트 ==="));
}

void loop() {
  for (byte s = 0; s < 4; s++) {
    byte a = s & 1;          // D5
    byte b = (s >> 1) & 1;   // D6
    digitalWrite(LED_A, a);
    digitalWrite(LED_B, b);
    delay(5);

    byte ra = digitalRead(LED_A);
    byte rb = digitalRead(LED_B);

    Serial.print(NAMES[s]);
    Serial.print(F("  | 보낸 값 D5="));
    Serial.print(a);
    Serial.print(F(" D6="));
    Serial.print(b);
    Serial.print(F("  | 읽힌 값 D5="));
    Serial.print(ra);
    Serial.print(F(" D6="));
    Serial.print(rb);
    Serial.println((ra == a && rb == b) ? F("  정상") : F("  <-- 이상"));

    delay(1500);
  }
}
