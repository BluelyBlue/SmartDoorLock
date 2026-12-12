/*
 * 원격 디지털 도어락 - 통합 스케치 (키패드 + RFID + 라즈베리파이 원격 제어)
 *
 * 문을 여는 방법 세 가지
 *   1) 키패드로 올바른 비밀번호 입력      → 문 열림, 5초 뒤 자동 닫힘
 *   2) 등록된 RFID 카드/태그를 RC522 에 댐 → 문 열림, 5초 뒤 자동 닫힘
 *   3) 라즈베리파이가 시리얼로 DOOR_OPEN  → 문 열림, DOOR_CLOSE 가 올 때까지 유지
 *
 * 라즈베리파이 → 아두이노 시리얼 명령 (9600bps, 한 줄 = 명령 1개, 끝에 \n)
 *   명령          동작                          응답
 *   DOOR_OPEN     서보 90도 + LED ON            OK DOOR_OPEN
 *   DOOR_CLOSE    서보 0도  + LED OFF           OK DOOR_CLOSE
 *   STATUS        현재 상태 보고                STATE DOOR=0 (키패드/카드로 연 경우도 반영)
 *   PING          연결 확인                     PONG
 *   그 외                                       ERR UNKNOWN
 *   ※ 아두이노는 명령에 대한 응답만 보냄 (파이가 명령 1개당 응답 1줄을 1초 안에 기다리므로
 *     키패드/카드 이벤트를 먼저 보내지 않고, delay()로 오래 멈추지도 않음)
 *
 * 키패드 조작
 *   숫자 4자리  비밀번호 입력 (숫자는 0.4초 보였다가 '*'로 가려짐)
 *   *           입력 초기화
 *   #           즉시 문 닫기(잠금) - 문이 열려 있을 때도 동작
 *
 * 카드 등록
 *   등록 안 된 카드를 대면 LCD 2번째 줄에 UID 가 3초간 표시됨 → 아래 CARDS[] 에 추가
 *
 * 핀 배치 (이 보드는 D5, D6 출력이 고장 나서 두 핀은 쓰지 않음)
 *   D0, D1  시리얼 (라즈베리파이 USB)
 *   D2, D3  LCD RS, E
 *   D4      키패드 C1
 *   D5, D6  사용 안 함 (고장 - 아무것도 연결하지 말 것)
 *   D7      키패드 C2
 *   D8      5V 능동부저
 *   D9      서보모터 신호선
 *   D10     RC522 SDA(SS)
 *   D11     RC522 MOSI
 *   D12     RC522 MISO
 *   D13     RC522 SCK
 *   A0~A3   LCD D4~D7  +  키패드 R1~R4 (공유, 키패드 쪽 선마다 220Ω~1kΩ 직렬저항)
 *   A4      키패드 C3
 *   A5      문 열림 표시 LED (+220Ω)
 *   RC522 RST 는 핀 대신 3.3V 에 직접 연결 (라이브러리가 소프트웨어 리셋을 사용)
 *   ※ RC522 전원은 3.3V. D13 은 SPI 클럭이라 보드 L LED 는 상태 표시에 쓰지 않음.
 *
 * 필요한 라이브러리: LiquidCrystal, Keypad, Servo, MFRC522 (라이브러리 매니저에서 "MFRC522" 설치)
 */
#include <LiquidCrystal.h>
#include <Keypad.h>
#include <Servo.h>
#include <SPI.h>
#include <MFRC522.h>

// ---------------- 핀 설정 ----------------
const byte LCD_RS = 2, LCD_E = 3;
const byte SHARED_PINS[4] = {A0, A1, A2, A3};   // LCD D4~D7 = 키패드 R1~R4
LiquidCrystal lcd(LCD_RS, LCD_E, A0, A1, A2, A3);

const byte BUZZER_PIN = 8;
const byte SERVO_PIN  = 9;
const byte RFID_SS    = 10;
const byte LED_PIN    = A5;

const byte ROWS = 4;
const byte COLS = 3;
char keys[ROWS][COLS] = {
  {'1', '2', '3'},
  {'4', '5', '6'},
  {'7', '8', '9'},
  {'*', '0', '#'}
};
byte rowPins[ROWS] = {A0, A1, A2, A3};  // R1~R4 (LCD 데이터선과 공유)
byte colPins[COLS] = {4, 7, A4};        // C1~C3 (D5, D6 은 고장이라 건너뜀)
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

MFRC522 rfid(RFID_SS, MFRC522::UNUSED_PIN);  // RST 핀은 3.3V 직결 → 소프트웨어 리셋

// ---------------- 동작 설정 ----------------
const unsigned long BAUD = 9600;

const int DOOR_CLOSE_ANGLE = 0;
const int DOOR_OPEN_ANGLE  = 90;

const unsigned long AUTO_CLOSE_MS  = 5000; // 키패드/카드로 연 뒤 자동 닫힘까지
const unsigned long MASK_DELAY     = 400;  // 숫자가 보이는 시간
const unsigned long VERIFY_DELAY   = 650;  // 4번째 숫자 입력 후 판별까지 (0.4초 표시 + 0.25초)
const unsigned long RFID_INTERVAL  = 150;  // 카드 확인 주기

const String CORRECT_PW = "0822";

// 등록된 카드 UID (등록 안 된 카드를 대면 LCD 에 UID 가 나오니 그 값을 여기에 추가)
struct Card {
  byte size;
  byte uid[7];
};
const Card CARDS[] = {
  {4, {0x00, 0x00, 0x00, 0x00}},   // ← 예시. 실제 카드 UID 로 바꾸세요
};
const byte CARD_COUNT = sizeof(CARDS) / sizeof(CARDS[0]);

// ---------------- 상태 ----------------
Servo doorServo;
bool doorOpen = false;

// 화면/입력 상태
enum UiState {
  UI_INPUT,    // 비밀번호 입력 대기 (카드도 이때만 받음)
  UI_VERIFY,   // 4자리 입력 완료, 잠깐 보여준 뒤 판별
  UI_OPEN,     // 문 열림 (키패드/카드: 카운트다운 / 원격: 닫힘 명령까지 유지)
  UI_MESSAGE   // 안내 문구를 잠깐 띄운 뒤 입력 화면으로 복귀
};
UiState ui = UI_INPUT;
unsigned long uiStart = 0;     // 현재 상태가 시작된 시각
unsigned long uiDuration = 0;  // UI_VERIFY / UI_MESSAGE 유지 시간

bool autoClose = false;        // true: 키패드/카드로 열림(자동 닫힘), false: 원격으로 열림
int shownSec = -1;             // LCD 에 표시 중인 남은 초

String inputPW = "";
bool maskPending = false;
int maskIndex = 0;
unsigned long maskStartTime = 0;

unsigned long lastRfidCheck = 0;

String serialBuf;

// 부저 (delay 없이 동작)
int beepLeft = 0;
bool beepOn = false;
unsigned int beepOnTime = 0, beepOffTime = 0;
unsigned long beepStart = 0;

// ---------------- 공통 함수 ----------------
// 키패드 스캔이 A0~A3 을 입력(풀업)으로 바꿔 두므로, LCD 를 쓰기 전에 출력으로 되돌린다.
// (LiquidCrystal 은 begin() 에서만 pinMode(OUTPUT) 을 하기 때문)
void restoreLcdBus() {
  for (byte i = 0; i < 4; i++) {
    pinMode(SHARED_PINS[i], OUTPUT);
  }
}

void setDoor(bool open) {
  doorOpen = open;
  doorServo.write(open ? DOOR_OPEN_ANGLE : DOOR_CLOSE_ANGLE);
  digitalWrite(LED_PIN, open ? HIGH : LOW);
}

void beep(int count, unsigned int onTime, unsigned int offTime) {
  beepLeft = count;
  beepOnTime = onTime;
  beepOffTime = offTime;
  beepOn = true;
  beepStart = millis();
  digitalWrite(BUZZER_PIN, HIGH);
}

void updateBeeper() {
  if (beepLeft == 0) return;
  unsigned long now = millis();
  if (beepOn) {
    if (now - beepStart >= beepOnTime) {
      digitalWrite(BUZZER_PIN, LOW);
      beepOn = false;
      beepStart = now;
      beepLeft--;
    }
  } else if (now - beepStart >= beepOffTime) {
    digitalWrite(BUZZER_PIN, HIGH);
    beepOn = true;
    beepStart = now;
  }
}

void setUi(UiState s, unsigned long duration) {
  ui = s;
  uiStart = millis();
  uiDuration = duration;
}

void lcdLines(const char *line0, const char *line1) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line0);
  if (line1) {
    lcd.setCursor(0, 1);
    lcd.print(line1);
  }
}

// LCD 입력 대기 화면 초기화
void resetScreen() {
  inputPW = "";
  maskPending = false;
  lcdLines("Enter Password:", "Input: ");
  setUi(UI_INPUT, 0);
}

// 안내 문구를 duration 동안 띄운 뒤 입력 화면으로 복귀
void showMessage(const char *line0, const char *line1, unsigned long duration) {
  inputPW = "";
  maskPending = false;
  lcdLines(line0, line1);
  setUi(UI_MESSAGE, duration);
}

// ---------------- 문 열기/닫기 ----------------
// 키패드/카드로 열기: 5초 카운트다운 후 자동 닫힘
void openLocal(const char *title) {
  setDoor(true);
  autoClose = true;
  shownSec = -1;
  inputPW = "";
  maskPending = false;
  lcdLines(title, NULL);
  beep(2, 100, 80); // 삐-삐-
  setUi(UI_OPEN, 0);
}

void openByRemote() {
  setDoor(true);
  autoClose = false; // 서버가 DOOR_CLOSE 를 보낼 때까지 열어 둠
  inputPW = "";
  maskPending = false;
  lcdLines("Remote Open", "Door Open");
  beep(2, 100, 80);
  setUi(UI_OPEN, 0);
}

void closeDoor(const char *message, bool withBeep) {
  setDoor(false);
  autoClose = false;
  if (withBeep) beep(1, 150, 0); // 잠금 알림음
  showMessage(message, NULL, 1000);
}

void checkPassword() {
  if (inputPW == CORRECT_PW) {
    openLocal("HELLO!");
  } else {
    setDoor(false);
    beep(1, 700, 0); // 삐---
    showMessage("Wrong Password!", "Door Closed", 1500);
  }
}

// ---------------- 키패드 ----------------
void handleKey(char key) {
  beep(1, 50, 0); // 키 입력 클릭음

  // '#' : 언제든 즉시 잠금
  if (key == '#') {
    closeDoor("Door Locked", false);
    return;
  }

  // 숫자/'*' 는 입력 대기 화면에서만 받음
  if (ui != UI_INPUT) return;

  if (key == '*') {
    resetScreen();
    return;
  }

  // 이전 숫자가 아직 안 가려졌다면 즉시 '*'로 가림
  if (maskPending) {
    lcd.setCursor(7 + maskIndex, 1);
    lcd.print('*');
    maskPending = false;
  }

  int currentIdx = inputPW.length();
  inputPW += key;
  lcd.setCursor(7 + currentIdx, 1);
  lcd.print(key);

  maskPending = true;
  maskIndex = currentIdx;
  maskStartTime = millis();

  if (inputPW.length() == 4) {
    setUi(UI_VERIFY, VERIFY_DELAY);
  }
}

// ---------------- RFID ----------------
bool isRegistered(const MFRC522::Uid &id) {
  for (byte i = 0; i < CARD_COUNT; i++) {
    if (CARDS[i].size != id.size) continue;
    if (memcmp(CARDS[i].uid, id.uidByte, id.size) == 0) return true;
  }
  return false;
}

void checkRfid() {
  if (ui != UI_INPUT) return;
  if (millis() - lastRfidCheck < RFID_INTERVAL) return;
  lastRfidCheck = millis();

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  if (isRegistered(rfid.uid)) {
    openLocal("Card OK!");
  } else {
    // 등록용으로 UID 를 LCD 에 표시 (최대 7바이트 = 16진수 14자리)
    char hex[15];
    byte n = rfid.uid.size > 7 ? 7 : rfid.uid.size;
    for (byte i = 0; i < n; i++) {
      sprintf(hex + i * 2, "%02X", rfid.uid.uidByte[i]);
    }
    hex[n * 2] = '\0';
    setDoor(false);
    beep(1, 700, 0);
    showMessage("Unknown Card", hex, 3000);
  }

  rfid.PICC_HaltA();       // 같은 카드는 뗐다가 다시 대야 또 읽힘
  rfid.PCD_StopCrypto1();
}

// ---------------- 시리얼 (라즈베리파이) ----------------
void handleCommand(String cmd) {
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if (cmd == "DOOR_OPEN") {
    openByRemote();
    Serial.println("OK DOOR_OPEN");
  } else if (cmd == "DOOR_CLOSE") {
    closeDoor("Remote Locked", true);
    Serial.println("OK DOOR_CLOSE");
  } else if (cmd == "STATUS") {
    Serial.print("STATE DOOR=");
    Serial.println(doorOpen ? 1 : 0);
  } else if (cmd == "PING") {
    Serial.println("PONG");
  } else {
    Serial.println("ERR UNKNOWN");
  }
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialBuf.length()) {
        handleCommand(serialBuf);
        serialBuf = "";
      }
    } else if (serialBuf.length() < 31) {
      serialBuf += c;
    }
  }
}

// ---------------- 화면 상태 갱신 ----------------
void updateUi() {
  unsigned long now = millis();

  // 입력한 숫자를 0.4초 뒤 '*'로 가리기
  if (maskPending && (now - maskStartTime >= MASK_DELAY)) {
    lcd.setCursor(7 + maskIndex, 1);
    lcd.print('*');
    maskPending = false;
  }

  switch (ui) {
    case UI_VERIFY:
      if (now - uiStart >= uiDuration) checkPassword();
      break;

    case UI_OPEN:
      if (autoClose) {
        unsigned long elapsed = now - uiStart;
        if (elapsed >= AUTO_CLOSE_MS) {
          closeDoor("Auto Locked", true);
        } else {
          int sec = (AUTO_CLOSE_MS - elapsed + 999) / 1000; // 남은 초 (올림)
          if (sec != shownSec) {
            shownSec = sec;
            lcd.setCursor(0, 1);
            lcd.print("Door Open (");
            lcd.print(sec);
            lcd.print("s)  ");
          }
        }
      }
      break;

    case UI_MESSAGE:
      if (now - uiStart >= uiDuration) resetScreen();
      break;

    default:
      break;
  }
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(BAUD);
  serialBuf.reserve(32);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(LED_PIN, OUTPUT);

  doorServo.attach(SERVO_PIN);
  setDoor(false); // 전원 켜지면 문 닫힘

  SPI.begin();
  rfid.PCD_Init();

  lcd.begin(16, 2);
  resetScreen();
}

void loop() {
  readSerial();

  // 키패드 스캔 직후 반드시 A0~A3 을 출력으로 복원 (이 사이에 LCD 를 쓰지 않음)
  char key = keypad.getKey();
  restoreLcdBus();
  if (key) handleKey(key);

  checkRfid();
  updateUi();
  updateBeeper();
}
