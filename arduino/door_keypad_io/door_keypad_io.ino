#include <LiquidCrystal.h>
#include <Keypad.h>
#include <Servo.h>

// 1. 16핀 일반형 1602 LCD 핀 설정: (RS, E, D4, D5, D6, D7)
LiquidCrystal lcd(2, 3, 4, 5, 6, 7);

// 2. 5V 능동부저, 서보모터 & 상태 LED 핀 설정
const int BUZZER_PIN = 8;
const int SERVO_PIN = 9;
const int RED_LED_PIN = A4;    // 문 닫힘 상태 LED (빨강)
const int GREEN_LED_PIN = A5;  // 문 열림 상태 LED (초록)

// 문 열림/닫힘 각도 및 자동 닫힘 시간 (초)
const int DOOR_CLOSE_ANGLE = 0;
const int DOOR_OPEN_ANGLE = 90;
const int AUTO_CLOSE_SEC = 5;

Servo doorServo;

// 3. 4x4 키패드 모듈로 3x4 키패드 구현 (C4 미연결)
const byte ROWS = 4;
const byte COLS = 3;

char keys[ROWS][COLS] = {
  {'1', '2', '3'},
  {'4', '5', '6'},
  {'7', '8', '9'},
  {'*', '0', '#'}
};

byte rowPins[ROWS] = {A0, A1, A2, A3}; // R1~R4
byte colPins[COLS] = {10, 11, 12};     // C1~C3

Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// 4. 비밀번호 및 마스킹('*' 가림) 설정
const String CORRECT_PW = "0822";
String inputPW = "";

const unsigned long MASK_DELAY = 400; // 숫자가 보이는 시간 (0.4초)
bool maskPending = false;
int maskIndex = 0;
unsigned long maskStartTime = 0;

void setup() {
  // 부저 & 상태 LED 초기화
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);

  // 서보모터 초기화 (시작 시 문 닫힘 -> 빨간 LED ON, 초록 LED OFF)
  doorServo.attach(SERVO_PIN);
  setDoorState(false);

  // 1602 LCD 초기화
  lcd.begin(16, 2);
  resetScreen();
}

void loop() {
  // 일정 시간(0.4초) 경과 시 방금 입력한 숫자를 '*'로 가리기
  if (maskPending && (millis() - maskStartTime >= MASK_DELAY)) {
    lcd.setCursor(7 + maskIndex, 1);
    lcd.print('*');
    maskPending = false;
  }

  char key = keypad.getKey();

  if (key) {
    beep(1, 50, 0); // 키 입력 클릭음

    if (key == '*') {
      // '*' 키: 입력 초기화
      resetScreen();
    }
    else if (key == '#') {
      // '#' 키: 수동으로 문 닫기(잠금)
      maskPending = false;
      setDoorState(false); // 문 닫힘 + 빨간 LED ON
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Door Locked");
      delay(1000);
      resetScreen();
    }
    else {
      // 이전 숫자가 아직 안 가려졌다면 새 숫자 입력과 동시에 즉시 '*'로 가림
      if (maskPending) {
        lcd.setCursor(7 + maskIndex, 1);
        lcd.print('*');
        maskPending = false;
      }

      // 새 숫자 저장 및 LCD에 잠깐 표시
      int currentIdx = inputPW.length();
      inputPW += key;
      lcd.setCursor(7 + currentIdx, 1);
      lcd.print(key);

      if (inputPW.length() == 4) {
        // 4번째 숫자도 잠깐 보여준 뒤 '*'로 가리고 비밀번호 판별
        delay(MASK_DELAY);
        lcd.setCursor(7 + currentIdx, 1);
        lcd.print('*');
        delay(250);
        checkPassword();
      } else {
        maskPending = true;
        maskIndex = currentIdx;
        maskStartTime = millis();
      }
    }
  }
}

// 문 열림/닫힘과 빨간·초록 LED를 항상 동기화하는 함수
void setDoorState(bool isOpen) {
  if (isOpen) {
    doorServo.write(DOOR_OPEN_ANGLE);
    digitalWrite(RED_LED_PIN, LOW);
    digitalWrite(GREEN_LED_PIN, HIGH);
  } else {
    doorServo.write(DOOR_CLOSE_ANGLE);
    digitalWrite(RED_LED_PIN, HIGH);
    digitalWrite(GREEN_LED_PIN, LOW);
  }
}

// 비밀번호 검증 및 문/LED/부저 제어 함수
void checkPassword() {
  lcd.clear();

  if (inputPW == CORRECT_PW) {
    // 올바른 비밀번호(0822) -> 문 열림 + 초록 LED ON + HELLO! 출력
    lcd.setCursor(0, 0);
    lcd.print("HELLO!");

    setDoorState(true);
    beep(2, 100, 80); // 삐-삐-

    // 5초 카운트다운 표시
    for (int sec = AUTO_CLOSE_SEC; sec > 0; sec--) {
      lcd.setCursor(0, 1);
      lcd.print("Door Open (");
      lcd.print(sec);
      lcd.print("s)  ");
      delay(1000);
    }

    // 5초 경과 후 자동 닫힘 -> 빨간 LED ON
    setDoorState(false);
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Auto Locked");
    beep(1, 150, 0); // 잠금 알림음
    delay(1000);
  } else {
    // 올바르지 않은 비밀번호 -> 문 닫힘 유지 + 빨간 LED ON
    lcd.setCursor(0, 0);
    lcd.print("Wrong Password!");
    lcd.setCursor(0, 1);
    lcd.print("Door Closed");

    setDoorState(false);
    beep(1, 700, 0); // 삐---
    delay(1500);
  }

  resetScreen();
}

// LCD 입력 대기 화면 초기화
void resetScreen() {
  inputPW = "";
  maskPending = false;
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Enter Password:");
  lcd.setCursor(0, 1);
  lcd.print("Input: ");
}

// 5V 능동부저 제어
void beep(int count, int onTime, int offTime) {
  for (int i = 0; i < count; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(onTime);
    digitalWrite(BUZZER_PIN, LOW);
    if (i < count - 1) {
      delay(offTime);
    }
  }
}
