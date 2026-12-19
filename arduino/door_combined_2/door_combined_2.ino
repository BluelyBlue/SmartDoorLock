/*
 * =========================================================================
 * 아두이노 우노 올인원 스마트 도어락 (LCD 복구 + RFID 안정화 + 6명 인가 버전)
 * -------------------------------------------------------------------------
 * [필수 라이브러리] MFRC522 (GithubCommunity)
 * [시리얼 모니터] 9600 baud 설정 후 부팅 로그(RC522 버전) 확인 가능
 *                 (SERIAL_LOG 를 1 로 바꿨을 때만 로그가 나옴 - 아래 설명 참고)
 *
 * [라즈베리파이 서버 통신] USB 시리얼 9600bps, 한 줄 = 명령 1개 (끝에 \n)
 *   명령          동작                                    응답
 *   PING          연결 확인                               PONG
 *   STATUS        현재 상태 보고 (1 = 잠금 해제됨)         STATE DOOR=0 / STATE DOOR=1
 *   DOOR_OPEN     키패드·카드로 연 것과 똑같이 잠금 해제    OK DOOR_OPEN
 *   DOOR_CLOSE    즉시 잠금                               OK DOOR_CLOSE
 *   그 외                                                  ERR UNKNOWN
 *   - 서버는 명령 1개를 보내고 응답 1줄을 1초 동안만 기다림.
 *     그래서 아래 두 가지를 지킴
 *     1) 명령에 대한 응답 말고는 아무것도 보내지 않음 (SERIAL_LOG = 0)
 *     2) waitMs() 대신 waitMs() 를 써서, 기다리는 동안에도 명령에 바로 응답
 *   - DOOR_OPEN / DOOR_CLOSE 는 응답을 먼저 보내고, 진행 중이던 화면/소리가
 *     끝난 뒤 loop() 에서 실행함 (진행 중인 동작이 중간에 끊기지 않게)
 * =========================================================================
 */

// 1 로 바꾸면 시리얼 모니터에 동작 로그([KEY], DETECTED_UID 등)가 나옴.
// 카드 UID 를 확인할 때만 1 로 쓰고, 라즈베리파이에 연결할 때는 반드시 0 으로 둘 것
// (서버가 로그 줄을 명령 응답으로 잘못 읽음)
#define SERIAL_LOG 0

#if SERIAL_LOG
  #define LOG(...)   Serial.print(__VA_ARGS__)
  #define LOGLN(...) Serial.println(__VA_ARGS__)
#else
  #define LOG(...)   ((void)0)
  #define LOGLN(...) ((void)0)
#endif

#include <SPI.h>
#include <MFRC522.h>
#include <LiquidCrystal.h>
#include <Servo.h>

// =========================================================================
// 1. 핀 설정 (브레드보드 배선도와 1:1 일치)
// =========================================================================
const int LCD_RS_PIN = 2;
const int LCD_E_PIN  = 3;
LiquidCrystal lcd(LCD_RS_PIN, LCD_E_PIN, 4, 5, 6, 7);

// RC522 RFID (SPI 고정 핀: MOSI=D11, MISO=D12, SCK=D13 / 전원: 반드시 3.3V!)
#define SS_PIN  10
#define RST_PIN A3
MFRC522 mfrc522(SS_PIN, RST_PIN);

// 부저, 서보모터, 12mm 푸쉬버튼, 1핀 듀얼 LED
const int BUZZER_PIN   = 8;   // 5V 능동부저 (+)
const int SERVO_PIN    = 9;   // SG90 서보모터 신호선 (주황)
const int DOOR_SWITCH  = A1;  // 12mm 푸쉬버튼 (대각선 결선, INPUT_PULLUP)
const int DUAL_LED_PIN = A2;  // 1핀 듀얼 LED 공통 중간점 (LOW=빨강, HIGH=초록)

// 4x4 키패드(3x4 모드, 저항 0개): R1~R4는 LCD D4~D7과 공유, C1~C3는 내부 풀업
const byte rowPins[4] = {4, 5, 6, 7};
const byte colPins[3] = {A0, A4, A5};
const char keyMap[4][3] = {
  {'1', '2', '3'},
  {'4', '5', '6'},
  {'7', '8', '9'},
  {'*', '0', '#'}
};

// =========================================================================
// 2. 사용자 동작 옵션 & RFID 인가 리스트 (6명)
// =========================================================================
// true  : 12mm 푸쉬버튼으로 문 열림/닫힘 감지 (누름=닫힘, 뗌=열림)
// false : 버튼 없이 인증 후 5초 카운트다운 뒤 자동 잠금
const bool USE_DOOR_SWITCH = true;
const int  AUTO_CLOSE_SEC  = 5;
const unsigned long AUTO_RELOCK_TIMEOUT = 10000;

const int DOOR_CLOSE_ANGLE = 0;
const int DOOR_OPEN_ANGLE  = 90;

struct AuthorizedUser {
  const char* korName;
  const char* lcdName;
  byte uid[4];
};

const AuthorizedUser authUsers[] = {
  {"상민", "Sangmin", {0x03, 0x19, 0xA8, 0x2C}},
  {"우진", "Woojin",  {0x93, 0xB8, 0x0B, 0x2D}},
  {"정호", "Jungho",  {0xE3, 0x1D, 0x47, 0x0E}},
  {"진서", "Jinseo",  {0xB3, 0x69, 0xAC, 0x2C}},
  {"다훈", "Dahoon",  {0x13, 0xC5, 0xA2, 0x2C}},
  {"태현", "Taehyun", {0x23, 0x8F, 0xAF, 0x2C}}
};
const int AUTH_USER_COUNT = sizeof(authUsers) / sizeof(authUsers[0]);

String correctPW = "0822";
String inputPW   = "";

// =========================================================================
// 3. 내부 상태 변수
// =========================================================================
Servo doorServo;
char lastKey = '\0';

enum LockState {
  LOCKED,
  UNLOCKED_WAITING_OPEN,
  DOOR_OPENED
};

LockState currentState = LOCKED;
unsigned long unlockTimestamp = 0;
unsigned long lastRfidHealthCheck = 0;
int lastWaitSec = -1;

const unsigned long MASK_DELAY = 400;
bool maskPending = false;
int  maskIndex   = 0;
unsigned long maskStartTime = 0;

const unsigned long CHANGE_HOLD_TIME = 3000;
bool   isChangingPW    = false;
bool   waitStarRelease = false;
String newPW           = "";

bool starHolding     = false;
bool starHoldDisplay = false;
unsigned long starPressTime   = 0;
unsigned long starReleaseTime = 0;
int  lastRemSec      = 0;

// 라즈베리파이 서버 통신
const unsigned long SERIAL_BAUD = 9600;
String serialBuf;                 // 받는 중인 명령 한 줄

enum RemoteCmd {
  REMOTE_NONE,
  REMOTE_OPEN,
  REMOTE_CLOSE
};
RemoteCmd pendingRemote = REMOTE_NONE;  // 응답은 보냈고 아직 실행 안 한 원격 명령

// =========================================================================
// 4. 초기화 (setup) - 전원 안정화 후 LCD & RFID 순서대로 기동
// =========================================================================
void setup() {
  Serial.begin(SERIAL_BAUD);
  serialBuf.reserve(32);
  waitMs(200);
  LOGLN("\n=== SMART DOOR LOCK BOOTING ===");

  // 출력 장치 & SPI SS 핀 고정
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(DUAL_LED_PIN, OUTPUT);
  digitalWrite(DUAL_LED_PIN, LOW);  // 빨간 LED ON (닫힘)
  pinMode(SS_PIN, OUTPUT);
  digitalWrite(SS_PIN, HIGH);

  // 버튼 & 키패드 열 내부 풀업
  pinMode(DOOR_SWITCH, INPUT_PULLUP);
  for (byte c = 0; c < 3; c++) {
    pinMode(colPins[c], INPUT_PULLUP);
  }

  // [1단계] 서보모터를 먼저 잠금 위치로 이동 후 전압 안정화 대기
  doorServo.attach(SERVO_PIN);
  doorServo.write(DOOR_CLOSE_ANGLE);
  waitMs(500);

  // [2단계] 전압 안정화 후 1602 LCD 초기화
  syncLCD();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("System Booting..");

  // [3단계] SPI 및 RC522 초기화 + 연결 상태 자가 진단
  SPI.begin();
  waitMs(50);
  initRFID();

  byte rfidVer = mfrc522.PCD_ReadRegister(mfrc522.VersionReg);
  LOG("RC522 Firmware Version: 0x");
  LOGLN(rfidVer, HEX);

  if (rfidVer == 0x00 || rfidVer == 0xFF) {
    LOGLN("[ERROR] RC522 통신 실패! 3.3V/GND/D10~D13/A3 배선 및 납땜 확인 필요");
    lcd.setCursor(0, 1);
    lcd.print("RFID Check Wire!");
    waitMs(1500);
  } else {
    LOGLN("[OK] RC522 정상 연결됨 (카드를 태그해 보세요)");
    lcd.setCursor(0, 1);
    lcd.print("RFID OK (0x");
    lcd.print(rfidVer, HEX);
    lcd.print(")");
    waitMs(1000);
  }

  // [4단계] 대기 화면 진입
  currentState = LOCKED;
  resetScreen();
  LOGLN("[STATE] READY (LOCKED)");
}

// =========================================================================
// 5. 메인 루프 (loop)
// =========================================================================
void loop() {
  serviceSerial();         // 서버 명령 수신 + 즉시 응답
  applyRemoteCommand();    // 받아 둔 DOOR_OPEN / DOOR_CLOSE 실행

  bool isButtonPressed = (digitalRead(DOOR_SWITCH) == LOW);

  switch (currentState) {
    case LOCKED:
      handleKeypad();

      // 비번 변경 중이 아니면 항상 RFID 스캔 (키패드 오인식으로 막히지 않음)
      if (!isChangingPW) {
        checkRFID();

        // 5초마다 RC522 안테나 꺼짐(전원 노이즈 리셋) 확인 후 자동 복구
        if (millis() - lastRfidHealthCheck >= 5000) {
          lastRfidHealthCheck = millis();
          byte txCtrl = mfrc522.PCD_ReadRegister(mfrc522.TxControlReg);
          if ((txCtrl & 0x03) != 0x03) {
            LOGLN("[INFO] RC522 안테나 자동 복구 실행");
            initRFID();
          }
        }
      }
      break;

    case UNLOCKED_WAITING_OPEN: {
      if (getSharedKey() == '#') {
        beep(1, 50, 0);
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Manual Locked");
        waitMs(800);
        resetToLockedState();
        break;
      }

      if (USE_DOOR_SWITCH) {
        if (!isButtonPressed) {
          waitMs(50);
          if (digitalRead(DOOR_SWITCH) == HIGH) {
            currentState = DOOR_OPENED;
            lcd.clear();
            lcd.setCursor(0, 0);
            lcd.print("Door is Open");
            lcd.setCursor(0, 1);
            lcd.print("Close to Lock");
            LOGLN("[EVENT] DOOR_OPENED (Button Released)");
            break;
          }
        }

        if (millis() - unlockTimestamp >= AUTO_RELOCK_TIMEOUT) {
          LOGLN("[TIMEOUT] AUTO_RELOCKED");
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Time Out!");
          lcd.setCursor(0, 1);
          lcd.print("Auto Locked");
          beep(1, 150, 0);
          waitMs(1000);
          resetToLockedState();
        }
      } else {
        unsigned long elapsed = millis() - unlockTimestamp;
        unsigned long limitMs = (unsigned long)AUTO_CLOSE_SEC * 1000UL;

        if (elapsed >= limitMs) {
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Auto Locked");
          beep(1, 150, 0);
          waitMs(1000);
          resetToLockedState();
        } else {
          int remSec = (int)((limitMs - elapsed + 999) / 1000);
          if (remSec != lastWaitSec) {
            lastWaitSec = remSec;
            lcd.setCursor(0, 1);
            lcd.print("Door Open (");
            lcd.print(remSec);
            lcd.print("s)  ");
          }
        }
      }
      break;
    }

    case DOOR_OPENED:
      if (isButtonPressed) {
        waitMs(50);
        if (digitalRead(DOOR_SWITCH) == LOW) {
          LOGLN("[EVENT] DOOR_CLOSED (Button Pressed) -> AUTO_LOCKED");
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Door Closed");
          lcd.setCursor(0, 1);
          lcd.print("Auto Locked");
          beep(1, 150, 0);
          waitMs(1000);
          resetToLockedState();
        }
      }
      break;
  }
}

// =========================================================================
// 5-1. 라즈베리파이 서버 통신
// =========================================================================
// 서버에 보고하는 문 상태: 잠금 해제(문 열림 대기 / 문 열림) = 1, 잠김 = 0
// 아직 실행 전인 원격 명령이 있으면 그 결과를 미리 보고함
int doorStatus() {
  if (pendingRemote == REMOTE_OPEN)  return 1;
  if (pendingRemote == REMOTE_CLOSE) return 0;
  return (currentState == LOCKED) ? 0 : 1;
}

// 명령 1개 처리: 여기서는 응답만 보내고, 문 동작은 applyRemoteCommand() 에서 실행
void handleCommand(String cmd) {
  cmd.trim();
  if (cmd.length() == 0) return;

  if (cmd == "PING") {
    Serial.println("PONG");
  } else if (cmd == "STATUS") {
    Serial.print("STATE DOOR=");
    Serial.println(doorStatus());
  } else if (cmd == "DOOR_OPEN") {
    pendingRemote = REMOTE_OPEN;
    Serial.println("OK DOOR_OPEN");
  } else if (cmd == "DOOR_CLOSE") {
    pendingRemote = REMOTE_CLOSE;
    Serial.println("OK DOOR_CLOSE");
  } else {
    Serial.println("ERR UNKNOWN");
  }
}

// 들어온 글자를 모아 줄 단위로 처리 (loop() 와 waitMs() 에서 계속 호출)
void serviceSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n') {
      handleCommand(serialBuf);
      serialBuf = "";
    } else if (c != '\r') {
      if (serialBuf.length() < 31) serialBuf += c;  // 비정상적으로 긴 줄은 잘라서 버림
    }
  }
}

// delay() 대신 사용: 기다리는 동안에도 서버 명령에 바로 응답함
void waitMs(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    serviceSerial();
  }
}

// 받아 둔 원격 명령 실행 (loop() 맨 앞에서만 호출 → 진행 중인 화면/소리를 끊지 않음)
void applyRemoteCommand() {
  RemoteCmd cmd = pendingRemote;
  pendingRemote = REMOTE_NONE;

  if (cmd == REMOTE_OPEN) {
    if (currentState == LOCKED) {
      isChangingPW = false;        // 비밀번호 변경 중이었으면 취소
      starHolding = false;
      waitStarRelease = false;
      unlockDoor("Remote (Server)", "Remote Unlocked");
    }
  } else if (cmd == REMOTE_CLOSE) {
    if (currentState != LOCKED) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Remote Locked");
      beep(1, 150, 0);
      waitMs(800);
      resetToLockedState();
    }
  }
}

// =========================================================================
// 6. LCD & RFID 안전 초기화 헬퍼 함수
// =========================================================================
void syncLCD() {
  for (byte r = 0; r < 4; r++) {
    pinMode(rowPins[r], OUTPUT);
  }
  lcd.begin(16, 2);
  waitMs(20);
}

void initRFID() {
  mfrc522.PCD_Init();
  waitMs(30);
  mfrc522.PCD_SetAntennaGain(mfrc522.RxGain_max);
}

// =========================================================================
// 7. LCD(D4~D7) 공유 디지털 키패드 스캔
// =========================================================================
char readRawSharedKey() {
  char detected = '\0';

  // LCD Enable(D3) 핀을 확실히 LOW로 유지한 상태에서 D4~D7 스캔
  digitalWrite(LCD_E_PIN, LOW);

  for (byte r = 0; r < 4; r++) {
    pinMode(rowPins[r], INPUT);
  }

  for (byte r = 0; r < 4; r++) {
    pinMode(rowPins[r], OUTPUT);
    digitalWrite(rowPins[r], LOW);
    delayMicroseconds(20);

    for (byte c = 0; c < 3; c++) {
      if (digitalRead(colPins[c]) == LOW) {
        detected = keyMap[r][c];
        break;
      }
    }

    pinMode(rowPins[r], INPUT);
    if (detected != '\0') break;
  }

  for (byte r = 0; r < 4; r++) {
    pinMode(rowPins[r], OUTPUT);
    digitalWrite(rowPins[r], LOW);
  }

  return detected;
}

char getSharedKey() {
  char firstRead = readRawSharedKey();
  if (firstRead == '\0') {
    lastKey = '\0';
    return '\0';
  }

  waitMs(15);
  char secondRead = readRawSharedKey();
  if (secondRead == '\0' || secondRead != firstRead) {
    return '\0';
  }

  if (secondRead != lastKey) {
    lastKey = secondRead;
    LOG("[KEY] Pressed: ");
    LOGLN(secondRead);
    return secondRead;
  }
  return '\0';
}

// =========================================================================
// 8. 키패드 입력, 0.4초 마스킹 & '*' 3초 비밀번호 변경 처리
// =========================================================================
void handleKeypad() {
  if (!isChangingPW && maskPending && (millis() - maskStartTime >= MASK_DELAY)) {
    lcd.setCursor(7 + maskIndex, 1);
    lcd.print('*');
    maskPending = false;
  }

  if (!isChangingPW && starHolding) {
    char raw = readRawSharedKey();
    unsigned long heldTime = millis() - starPressTime;

    if (raw == '*') {
      starReleaseTime = 0;
      if (heldTime >= CHANGE_HOLD_TIME) {
        starHolding = false;
        waitStarRelease = true;
        startChangePasswordMode();
        return;
      } else if (heldTime >= 600) {
        if (!starHoldDisplay) {
          starHoldDisplay = true;
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Change PW Mode");
        }
        int remSec = (int)((CHANGE_HOLD_TIME - heldTime + 999) / 1000);
        if (remSec != lastRemSec) {
          lastRemSec = remSec;
          lcd.setCursor(0, 1);
          lcd.print("Hold * (");
          lcd.print(remSec);
          lcd.print("s)...   ");
        }
      }
    } else {
      if (starReleaseTime == 0) {
        starReleaseTime = millis();
      } else if (millis() - starReleaseTime >= 100) {
        starHolding = false;
        starReleaseTime = 0;
        if (starHoldDisplay) {
          resetScreen();
        }
      }
    }
  }

  if (isChangingPW && waitStarRelease) {
    if (readRawSharedKey() == '\0') {
      waitMs(30);
      if (readRawSharedKey() == '\0') {
        waitStarRelease = false;
        lastKey = '\0';
      }
    }
    return;
  }

  char key = getSharedKey();
  if (key == '\0') return;

  beep(1, 50, 0);

  if (isChangingPW) {
    handlePasswordChangeKey(key);
    return;
  }

  if (key == '*') {
    resetScreen();
    starHolding = true;
    starHoldDisplay = false;
    starPressTime = millis();
    starReleaseTime = 0;
    lastRemSec = 0;
  } else if (key == '#') {
    starHolding = false;
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Already Locked");
    waitMs(800);
    resetScreen();
  } else {
    starHolding = false;

    if (maskPending) {
      lcd.setCursor(7 + maskIndex, 1);
      lcd.print('*');
      maskPending = false;
    }

    int currentIdx = inputPW.length();
    inputPW += key;
    lcd.setCursor(7 + currentIdx, 1);
    lcd.print(key);

    if (inputPW.length() == 4) {
      waitMs(MASK_DELAY);
      lcd.setCursor(7 + currentIdx, 1);
      lcd.print('*');
      waitMs(250);

      if (inputPW == correctPW) {
        unlockDoor("PW Authorized", "HELLO! Unlocked");
      } else {
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Wrong Password!");
        lcd.setCursor(0, 1);
        lcd.print("Access Denied");
        beep(1, 700, 0);
        waitMs(1500);
        resetScreen();
      }
    } else {
      maskPending = true;
      maskIndex = currentIdx;
      maskStartTime = millis();
    }
  }
}

void startChangePasswordMode() {
  isChangingPW = true;
  newPW = "";
  maskPending = false;
  starHoldDisplay = false;

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("New Password:");
  lcd.setCursor(0, 1);
  lcd.print("New: ");

  beep(2, 80, 60);
  LOGLN("[MODE] PASSWORD_CHANGE_START");
}

void handlePasswordChangeKey(char key) {
  if (key == '*') {
    isChangingPW = false;
    newPW = "";
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Change Canceled");
    waitMs(1000);
    resetScreen();
  } else if (key >= '0' && key <= '9') {
    int idx = newPW.length();
    newPW += key;
    lcd.setCursor(5 + idx, 1);
    lcd.print(key);

    if (newPW.length() == 4) {
      waitMs(500);
      correctPW = newPW;

      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("PW Changed!");
      lcd.setCursor(0, 1);
      lcd.print("New PW: ");
      lcd.print(correctPW);

      beep(3, 80, 60);
      LOGLN("[MODE] PASSWORD_CHANGED: " + correctPW);
      waitMs(1500);

      isChangingPW = false;
      resetScreen();
    }
  }
}

// =========================================================================
// 9. RC522 RFID 다중 인가 카드 인식 처리 (6명 허용 / 그 외 차단)
// =========================================================================
void checkRFID() {
  if (!mfrc522.PICC_IsNewCardPresent()) return;
  if (!mfrc522.PICC_ReadCardSerial()) return;

  LOG("DETECTED_UID:");
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    LOG(" ");
    if (mfrc522.uid.uidByte[i] < 0x10) LOG("0");
    LOG(mfrc522.uid.uidByte[i], HEX);
  }
  LOGLN();

  int matchedIndex = -1;
  if (mfrc522.uid.size == 4) {
    for (int i = 0; i < AUTH_USER_COUNT; i++) {
      if (memcmp(mfrc522.uid.uidByte, authUsers[i].uid, 4) == 0) {
        matchedIndex = i;
        break;
      }
    }
  }

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();

  if (matchedIndex != -1) {
    String logMsg  = "RFID Authorized (" + String(authUsers[matchedIndex].korName) + ")";
    String lcdLine = "HELLO! " + String(authUsers[matchedIndex].lcdName);
    unlockDoor(logMsg, lcdLine);
  } else {
    LOGLN("ACCESS_DENIED:RFID (Unregistered Card)");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Invalid Card!");
    lcd.setCursor(0, 1);
    lcd.print("Access Denied");
    beep(1, 700, 0);
    waitMs(1500);
    initRFID();
    resetScreen();
  }
}

// =========================================================================
// 10. 도어락 상태 전환, 듀얼 LED(A2), LCD 및 부저 공통 함수
// =========================================================================
void unlockDoor(String method, String lcdTopLine) {
  (void)method;  // SERIAL_LOG 가 0 이면 로그에만 쓰이는 값이라 사용 안 함
  currentState = UNLOCKED_WAITING_OPEN;
  unlockTimestamp = millis();
  lastWaitSec = -1;

  beep(2, 100, 80);
  setDoorState(true); // 서보 90° + 초록 LED ON + LCD 자동 복구

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(lcdTopLine);
  if (USE_DOOR_SWITCH) {
    lcd.setCursor(0, 1);
    lcd.print("Open the Door");
  }

  LOGLN("DOOR_UNLOCKED: " + method);
}

void resetToLockedState() {
  currentState = LOCKED;
  unlockTimestamp = 0;
  isChangingPW = false;
  starHolding = false;
  waitStarRelease = false;

  setDoorState(false); // 서보 0° + 빨간 LED ON + LCD 자동 복구
  initRFID();          // 서보 노이즈 후 RFID 재안정화

  resetScreen();
  LOGLN("[STATE] LOCKED & SYSTEM RESET");
}

void setDoorState(bool isOpen) {
  if (isOpen) {
    doorServo.write(DOOR_OPEN_ANGLE);
    digitalWrite(DUAL_LED_PIN, HIGH); // 초록 LED ON
  } else {
    doorServo.write(DOOR_CLOSE_ANGLE);
    digitalWrite(DUAL_LED_PIN, LOW);  // 빨간 LED ON
  }
  waitMs(300); // 서보 이동 전압 강하 대기
  syncLCD();  // LCD 화면 깨짐/꺼짐 방지
}

void resetScreen() {
  inputPW = "";
  maskPending = false;
  starHoldDisplay = false;
  lastRemSec = 0;
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Enter Password:");
  lcd.setCursor(0, 1);
  lcd.print("Input: ");
}

void beep(int count, int onTime, int offTime) {
  for (int i = 0; i < count; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    waitMs(onTime);
    digitalWrite(BUZZER_PIN, LOW);
    if (i < count - 1) {
      waitMs(offTime);
    }
  }
}