/*
 * 1602 LCD 배선 진단용 테스트 스케치 (LCD 만 연결한 상태에서 사용)
 *
 * 핀: door_keypad_io.ino 와 동일 → RS=D2, E=D3, D4~D7 = D4~D7
 *
 * 정상이라면 화면이 이렇게 나와야 함
 *   1줄: 0123456789:;<=>?
 *   2줄: @ABCDEFGHIJKLMNO
 * 1줄은 하위 4비트 0~F 를 모두, 2줄은 상위 4비트가 다른 글자를 보여주므로
 * 실제로 보이는 글자를 알려주면 어느 데이터선이 바뀌었는지 역추적할 수 있음.
 *
 * 2초마다 같은 내용을 다시 씀:
 *   - 글자가 매번 똑같이 틀림  → 데이터선 순서가 바뀜 (배선 순서 문제)
 *   - 글자가 매번 다르게 틀림  → 접촉 불량 (헐거운 점퍼선 / 브레드보드)
 */
#include <LiquidCrystal.h>

LiquidCrystal lcd(2, 3, 4, 5, 6, 7);

void setup() {
  delay(200);          // LCD 전원 안정화 대기
  lcd.begin(16, 2);
}

void loop() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("0123456789:;<=>?");
  lcd.setCursor(0, 1);
  lcd.print("@ABCDEFGHIJKLMNO");
  delay(2000);
}
