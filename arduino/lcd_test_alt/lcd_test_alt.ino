/*
 * 1602 LCD 데이터선을 다른 핀으로 옮겨서 하는 비교 테스트 (LCD 만 연결)
 *
 * 배선 (RS, E 는 그대로, 데이터선 4개만 옮김):
 *   LCD RS -> D2      LCD E  -> D3
 *   LCD D4 -> A0      LCD D5 -> A1
 *   LCD D6 -> A2      LCD D7 -> A3
 *   (아두이노 D4~D7 에는 아무것도 꽂지 않음)
 *
 * 정상이라면:
 *   1줄: 0123456789:;<=>?
 *   2줄: @ABCDEFGHIJKLMNO
 * 업로드 전 USB 를 뽑았다 꽂아서 LCD 도 새로 켜진 상태에서 확인할 것.
 */
#include <LiquidCrystal.h>

LiquidCrystal lcd(2, 3, A0, A1, A2, A3);

void setup() {
  delay(200);          // LCD 전원 안정화 대기
  lcd.begin(16, 2);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("0123456789:;<=>?");
  lcd.setCursor(0, 1);
  lcd.print("@ABCDEFGHIJKLMNO");
}

void loop() {}
