# 원격 디지털 도어락

아두이노 우노와 라즈베리파이로 만든 디지털 도어락입니다. 문을 여는 방법은 세 가지예요.

| 방법 | 어디서 | 처리하는 곳 |
|---|---|---|
| **키패드** 4자리 비밀번호 | 문 앞 | 아두이노 |
| **RFID 카드/태그** (등록된 6장) | 문 앞 | 아두이노 |
| **웹 브라우저** 문열림 버튼 (카메라 영상 확인 가능) | 어디서든 (Tailscale) | 라즈베리파이 → 아두이노 |

아두이노가 도어락 하드웨어(LCD, 키패드, RFID, 서보, 부저, LED, 문 스위치)를 모두 직접 제어합니다. 라즈베리파이는 웹 서버, 카메라, 원격 명령 전달을 맡아요. 둘은 **USB 케이블 하나(시리얼 9600bps)** 로 연결됩니다.

---

## 목차
1. [전체 시스템 구성도](#1-전체-시스템-구성도)
2. [하드웨어 구성](#2-하드웨어-구성)
3. [결선도](#3-결선도)
4. [소프트웨어 구성](#4-소프트웨어-구성)
5. [통신 방식](#5-통신-방식)
6. [동작 방식 (사용법)](#6-동작-방식-사용법)
7. [설치](#7-설치)
8. [웹 API](#8-웹-api)
9. [시리얼 통신 로그](#9-시리얼-통신-로그)
10. [문제 해결](#10-문제-해결)
11. [폴더 구조와 파일 설명](#11-폴더-구조와-파일-설명)

---

## 1. 전체 시스템 구성도

```mermaid
flowchart LR
    subgraph USER["사용자 기기"]
        PC["PC / 휴대폰 브라우저"]
    end

    subgraph PI["라즈베리파이"]
        APP["app.py<br/>(Flask 웹 서버 :5000)"]
        CAM["Pi 카메라<br/>(picamera2)"]
        LOG[("logs/serial.log")]
    end

    subgraph ARD["아두이노 우노 (door_combined_2.ino)"]
        MCU["ATmega328P"]
    end

    subgraph HW["도어락 하드웨어"]
        LCD["1602 LCD"]
        KEY["3x4 키패드"]
        RFID["RFID-RC522"]
        SERVO["SG90 서보<br/>(잠금장치)"]
        BUZ["능동 부저"]
        LED["듀얼 LED<br/>(빨강/초록)"]
        SW["문 감지 버튼"]
    end

    PC -- "HTTP/JSON + MJPEG 영상<br/>(Tailscale VPN)" --> APP
    APP -- "USB 시리얼 9600bps<br/>PING / STATUS / DOOR_OPEN / DOOR_CLOSE" --> MCU
    CAM -- "CSI 리본 케이블" --> APP
    APP --> LOG
    MCU --- LCD
    MCU --- KEY
    MCU -- "SPI" --- RFID
    MCU -- "PWM" --> SERVO
    MCU --> BUZ
    MCU --> LED
    SW --> MCU
```

GitHub가 아닌 곳에서 위 그림이 안 보이면 아래 그림을 참고하세요.

```
┌──────────────┐   Tailscale VPN    ┌──────────────────────────┐   USB 시리얼 9600bps   ┌──────────────────┐
│ PC / 휴대폰    │ ── HTTP/JSON ───▶ │ 라즈베리파이                │ ── 텍스트 명령 1줄 ──▶ │ 아두이노 우노       │
│ 웹 브라우저    │ ◀── MJPEG 영상 ── │  app.py (Flask :5000)      │ ◀── 응답 1줄 ──────── │ door_combined_2  │
└──────────────┘                    │  Pi 카메라 (CSI)            │                       └────────┬─────────┘
                                    │  logs/serial.log           │                                │
                                    └──────────────────────────┘          ┌─────────┬─────────┼─────────┬─────────┬─────────┐
                                                                         1602 LCD  3x4 키패드  RC522(SPI)  SG90 서보  부저   듀얼 LED, 문 버튼
```

**역할 분담**
- **아두이노**: 실시간으로 처리해야 하는 일. 키 입력, 카드 인식, 잠금장치 구동, 화면, 소리를 맡습니다. 라즈베리파이가 꺼져 있어도 키패드와 카드로는 계속 열 수 있어요.
- **라즈베리파이**: 네트워크 쪽 일. 웹 화면, 접속 비밀번호, 카메라 영상, 통신 로그를 맡습니다. 문을 직접 움직이지 않고 아두이노에 명령만 보내요.

---

## 2. 하드웨어 구성

| 부품 | 수량 | 용도 | 비고 |
|---|---|---|---|
| Arduino Uno R3 | 1 | 도어락 제어 | 라즈베리파이와 USB로 연결 (전원도 USB로 공급) |
| Raspberry Pi (카메라 커넥터 있는 모델) | 1 | 웹 서버, 카메라 | Raspberry Pi OS, `picamera2` 사용 |
| Raspberry Pi 카메라 모듈 | 1 | 문 앞 영상 | CSI 리본 케이블 |
| 1602 LCD (16핀 일반형, I2C 아님) | 1 | 안내 문구 표시 | 4비트 모드 |
| 10kΩ 가변저항 | 1 | LCD 명암 조절 | 없으면 V0–GND에 1~2kΩ 고정저항 |
| 220Ω 저항 | 1~2 | LCD 백라이트, LED 전류 제한 | |
| 4x4 매트릭스 키패드 | 1 | 비밀번호 입력 | **3x4로 사용** (A~D 열 미사용) |
| RFID-RC522 모듈 + 카드/태그 | 1 | 카드 인증 | **3.3V 전용** |
| SG90 서보모터 | 1 | 잠금장치 | 0° 잠김 / 90° 열림 |
| 5V 능동 부저 | 1 | 키 입력음, 정답/오답음 | 극성 있음 |
| 듀얼 컬러 LED (빨강/초록) | 1 | 잠금 상태 표시 | 핀 하나로 HIGH=초록, LOW=빨강 |
| 12mm 푸시버튼 | 1 | 문 열림/닫힘 감지 | 문이 닫혀 있으면 눌린 상태 |
| 브레드보드, 점퍼선 | – | | |

---

## 3. 결선도

### 3-1. 아두이노 핀 배치 (현재 스케치 `door_combined_2.ino` 기준)

우노 핀이 모자라서 **LCD 데이터선 D4~D7과 키패드 4개 행을 같은 핀에 함께 연결합니다.** LCD의 RW를 GND에 고정해 쓰기 전용으로 두고, LCD는 E 핀에 펄스가 올 때만 데이터를 읽습니다. 그래서 E가 LOW인 동안에는 같은 핀으로 키패드를 스캔할 수 있어요.

| 아두이노 핀 | 연결 대상 | 설명 |
|---|---|---|
| **D0 / D1** | USB (라즈베리파이) | 하드웨어 시리얼. 다른 부품을 꽂으면 안 됨 |
| **D2** | LCD 4번 RS | 명령/데이터 선택 |
| **D3** | LCD 6번 E | Enable |
| **D4** | LCD 11번 D4 + 키패드 R1 (1,2,3) | 공유 |
| **D5** | LCD 12번 D5 + 키패드 R2 (4,5,6) | 공유 |
| **D6** | LCD 13번 D6 + 키패드 R3 (7,8,9) | 공유 |
| **D7** | LCD 14번 D7 + 키패드 R4 (*,0,#) | 공유 |
| **D8** | 능동 부저 + (긴 다리) | 부저 − 는 GND |
| **D9** | SG90 서보 신호선 (주황) | PWM. 빨강 = 5V, 갈색 = GND |
| **D10** | RC522 SDA(SS) | SPI 칩 선택 |
| **D11** | RC522 MOSI | SPI 고정 핀 |
| **D12** | RC522 MISO | SPI 고정 핀 |
| **D13** | RC522 SCK | SPI 고정 핀 |
| **A0** | 키패드 C1 (1,4,7,*) | 내부 풀업 입력 |
| **A1** | 문 감지 푸시버튼 | 내부 풀업. 버튼 반대쪽은 GND (눌림 = 문 닫힘) |
| **A2** | 듀얼 LED 공통 중간점 | HIGH = 초록(열림), LOW = 빨강(잠김) |
| **A3** | RC522 RST | |
| **A4** | 키패드 C2 (2,5,8,0) | 내부 풀업 입력 |
| **A5** | 키패드 C3 (3,6,9,#) | 내부 풀업 입력 |
| **5V** | 브레드보드 + 레일 | LCD, 서보, 가변저항 |
| **3.3V** | RC522 3.3V | ⚠ 5V에 연결하면 모듈이 망가짐 |
| **GND** | 브레드보드 − 레일 | 모든 부품 공통 접지 |

### 3-2. 부품별 결선

**1602 LCD (16핀)**
```
LCD 핀 :  1   2   3    4   5   6   7~10  11  12  13  14  15        16
이름   : VSS VDD V0   RS  RW  E   D0~D3 D4  D5  D6  D7  A(LED+)   K(LED-)
연결   : GND 5V  가변 D2  GND D3  미연결 D4  D5  D6  D7  220Ω→5V   GND
                 저항
                 가운데
10kΩ 가변저항: 한쪽 끝 = 5V, 가운데 = LCD V0, 다른 끝 = GND  (돌려서 글자 명암 조절)
```

**3x4 키패드** (숫자가 보이는 면 기준 왼쪽 핀부터 R1 R2 R3 R4 C1 C2 C3 C4)
```
R1 → D4   R2 → D5   R3 → D6   R4 → D7      (LCD D4~D7과 같은 브레드보드 줄)
C1 → A0   C2 → A4   C3 → A5   C4 → 미연결  (A, B, C, D 키는 쓰지 않음)
```

**RFID-RC522** (모듈 헤더 순서: SDA SCK MOSI MISO IRQ GND RST 3.3V)
```
SDA → D10   SCK → D13   MOSI → D11   MISO → D12
IRQ → 미연결   GND → GND   RST → A3   3.3V → 아두이노 3.3V (5V 금지)
```

**출력 장치와 문 감지 버튼**
```
부저 +(긴 다리) → D8,  부저 −(짧은 다리) → GND
서보 주황 → D9,  서보 빨강 → 5V,  서보 갈색 → GND
듀얼 LED 공통 핀 → A2 (전류 제한 저항 포함 모듈 기준)
푸시버튼 한쪽 → A1,  대각선 반대쪽 → GND   (INPUT_PULLUP이라 별도 저항 불필요)
```

**라즈베리파이**
```
아두이노 USB-B ─── USB 케이블 ─── 라즈베리파이 USB 포트   (통신 + 아두이노 전원)
Pi 카메라 ─────── CSI 리본 케이블 ─── 라즈베리파이 CAMERA 커넥터
```

### 3-3. 주의 사항
- **RC522는 3.3V 전용**입니다. 5V 레일에 꽂으면 모듈이 손상될 수 있어요.
- 서보가 움직일 때 전압이 순간적으로 떨어지면 LCD 화면이 깨지거나 RC522가 멈출 수 있습니다. 스케치는 서보를 움직인 뒤 LCD와 RFID를 자동으로 다시 초기화하고, 5초마다 RC522 안테나 상태를 확인해 복구합니다. 그래도 문제가 계속되면 서보에 별도 5V 전원을 쓰고 GND를 공통으로 묶으세요.
- 부저와 LED는 극성이 있어요. 긴 다리가 + 입니다.

### 3-4. 인터랙티브 결선도 (`wiring/door_combined_wiring.html`)
브라우저로 열면 부품별로 선을 강조해 보여 주고, 37개 배선 체크리스트도 제공합니다.

> ⚠ 이 HTML 결선도는 **이전 버전 스케치 `door_combined.ino`** 기준이라 위 표와 핀 배치가 다릅니다. 당시 아두이노 D5·D6 핀이 고장이라 LCD/키패드 공유선을 A0~A3으로 옮기고 키패드 행에 220Ω 보호저항을 넣은 배치예요. 서보 D9, 부저 D8, RC522 RST는 3.3V 직결, LED는 A5입니다. `door_combined.ino`를 쓸 때는 이 HTML을 따르고, `door_combined_2.ino`를 쓸 때는 [3-1의 표](#3-1-아두이노-핀-배치-현재-스케치-door_combined_2ino-기준)를 따르세요.

---

## 4. 소프트웨어 구성

```mermaid
flowchart TB
    subgraph Browser["브라우저: static/index.html"]
        UI["문열림/문닫힘 버튼<br/>카메라 켜기/끄기<br/>상태 표시 (2초 폴링)<br/>시리얼 로그 패널"]
    end
    subgraph Flask["라즈베리파이: app.py"]
        AUTH["check_token()<br/>DOOR_TOKEN 인증"]
        API["/api/* 라우트"]
        ARDC["Arduino 클래스<br/>포트 자동 탐색, 명령 송수신, 재연결"]
        CAMC["Camera 클래스<br/>picamera2 → JPEG → MJPEG"]
        LOGC["serial_log<br/>파일(자정 회전) + 메모리 버퍼 300줄"]
    end
    subgraph Uno["아두이노: door_combined_2.ino"]
        SER["serviceSerial()<br/>명령 수신 → 즉시 응답"]
        FSM["상태 머신<br/>LOCKED / UNLOCKED_WAITING_OPEN / DOOR_OPENED"]
        IO["키패드 스캔, RFID 확인<br/>LCD, 부저, 서보, LED"]
    end
    UI -->|fetch + X-Token| AUTH --> API
    API --> ARDC -->|pyserial| SER --> FSM --> IO
    API --> CAMC
    ARDC --> LOGC
```

### 4-1. 아두이노 스케치 (`arduino/door_combined_2/door_combined_2.ino`)

| 항목 | 내용 |
|---|---|
| 필요 라이브러리 | `MFRC522` (라이브러리 매니저에서 설치), `LiquidCrystal`, `Servo`, `SPI` (IDE 기본 포함) |
| 키패드 | `Keypad` 라이브러리 없이 직접 스캔 (`readRawSharedKey()`). LCD E 핀을 LOW로 둔 채 행을 하나씩 LOW로 만들고 열(A0, A4, A5)을 읽음 |
| 비밀번호 | 초기값 `0822`. RAM에만 저장되므로 **전원을 끄면 0822로 돌아감** |
| RFID 인가 목록 | `authUsers[]` 배열에 4바이트 UID 6개 |
| 주요 설정값 | `USE_DOOR_SWITCH` (문 감지 버튼 사용 여부), `AUTO_CLOSE_SEC`=5, `AUTO_RELOCK_TIMEOUT`=10초, `DOOR_OPEN_ANGLE`=90, `DOOR_CLOSE_ANGLE`=0 |
| `SERIAL_LOG` | 0 = 시리얼로 명령 응답만 보냄 (**라즈베리파이 연결 시 반드시 0**). 1 = 디버그 로그 출력 (카드 UID 확인용) |
| `waitMs()` | `delay()` 대신 사용. 기다리는 동안에도 시리얼 명령에 바로 응답하기 위함 |

**잠금 상태 머신**

```mermaid
stateDiagram-v2
    [*] --> LOCKED: 부팅 (서보 0°, 빨간 LED)
    LOCKED --> UNLOCKED_WAITING_OPEN: 비밀번호 일치 / 등록 카드 / DOOR_OPEN
    UNLOCKED_WAITING_OPEN --> DOOR_OPENED: 문 감지 버튼에서 손을 뗌 (문 열림)
    UNLOCKED_WAITING_OPEN --> LOCKED: 10초 동안 문을 안 열면 자동 잠금
    UNLOCKED_WAITING_OPEN --> LOCKED: # 키 (수동 잠금) / DOOR_CLOSE
    DOOR_OPENED --> LOCKED: 버튼이 다시 눌림 (문 닫힘) / DOOR_CLOSE
```
- `USE_DOOR_SWITCH = false`이면 문 감지 버튼 없이, 열린 뒤 5초가 지나면 자동으로 잠깁니다.
- 잠금 해제 상태(`UNLOCKED_WAITING_OPEN`, `DOOR_OPENED`)에서는 서보 90°에 초록 LED, 잠김(`LOCKED`)에서는 서보 0°에 빨간 LED입니다.

### 4-2. 라즈베리파이 서버 (`raspberrypi/app.py`)

| 구성 요소 | 하는 일 |
|---|---|
| Flask 앱 | `/` 에서 `static/index.html` 제공, `/api/*` JSON API |
| `check_token()` | `DOOR_TOKEN` 환경변수가 있으면 모든 `/api/*` 요청에 `X-Token` 헤더(또는 `?token=`) 검사 |
| `Arduino` 클래스 | 시리얼 포트 자동 탐색 (PING→PONG 확인), 명령 1개 전송 후 응답 1줄 대기 (timeout 1초), 끊기면 자동 재탐색, `threading.Lock`으로 동시 요청 직렬화 |
| `Camera` 클래스 | `picamera2`로 640x480 15fps JPEG 인코딩 → `FrameBuffer`에 최신 프레임 보관 → `/api/video`로 MJPEG 스트리밍 |
| 로그 | `logs/serial.log`에 송수신 기록 (자정마다 날짜별 파일로 분리, 30일 보관). 메모리에 최근 300줄을 두고 웹 패널로 제공 |
| `--mock` | 아두이노·카메라 없이 가짜 응답과 가짜 영상으로 UI 테스트 |
| `--host tailscale` | Tailscale IP에만 바인딩해서 공유기 내부망이나 외부에서 직접 접근하지 못하게 함 |

파이썬 패키지는 `flask`, `pyserial`(`requirements.txt`)이고, 카메라용 `python3-picamera2`는 apt로 설치합니다.

### 4-3. 웹 화면 (`raspberrypi/static/index.html`)
- 별도 프레임워크가 없는 HTML 파일 하나입니다 (바닐라 JS).
- 2초마다 `/api/status`를 불러 **아두이노 연결 여부, 문 상태, 카메라 상태**를 표시합니다.
- 버튼은 문열림, 문닫힘, 카메라연결, 카메라연결해제 4개입니다.
- 영상은 `<img src="/api/video?token=...">`로 MJPEG을 그대로 보여 줍니다.
- 맨 아래 **시리얼 통신 로그** 패널은 2초마다 갱신되고, `통신만` 필터와 오늘자 로그 다운로드를 지원합니다.
- 접속 비밀번호는 브라우저 `localStorage`에 저장되어 다음 접속 때 다시 묻지 않습니다.

### 4-4. 설치 도구
| 파일 | 역할 |
|---|---|
| `raspberrypi/setup_pi.sh` | Tailscale 설치·로그인, venv, 접속 비밀번호, systemd 서비스(`door`) 등록 |
| `installer/door_setup.head.sh` | 새 라즈베리파이 전체 자동 설치 스크립트 본문 |
| `installer/build.sh` | `door_setup.head.sh` 뒤에 `raspberrypi/`와 `arduino/` 폴더를 tar+base64로 붙여 **파일 하나짜리 설치기 `door_setup.sh`** 생성 |
| `door_setup.sh` | 위에서 만든 결과물. 파이에 이 파일 하나만 옮겨 실행하면 됨 |

---

## 5. 통신 방식

통신은 세 구간으로 나뉩니다.

| 구간 | 방식 | 형식 |
|---|---|---|
| ① 브라우저 ↔ 라즈베리파이 | HTTP (Tailscale VPN 위) | JSON API + MJPEG 스트림 |
| ② 라즈베리파이 ↔ 아두이노 | USB 시리얼 (UART), 9600bps 8N1 | 텍스트 한 줄 명령/응답 (`\n`으로 끝남) |
| ③ 아두이노 ↔ RC522 | SPI (D10~D13) | MFRC522 라이브러리 |

### 5-1. ① 브라우저 ↔ 라즈베리파이 (HTTP)
- **Tailscale**: 포트포워딩 없이, 같은 Tailscale 계정에 로그인한 기기에서만 접속할 수 있는 VPN입니다. 라즈베리파이는 `100.x.x.x` 주소를 받습니다.
- 접속 방식은 두 가지예요.
  1. `http://<100.x.x.x 또는 파이이름>:5000` (app.py가 Tailscale IP에 직접 바인딩)
  2. `https://<파이이름>.<tailnet>.ts.net` (`tailscale serve`가 HTTPS 처리 후 127.0.0.1:5000으로 전달하고, 요청 헤더 `Tailscale-User-Login`으로 누가 접속했는지 로그에 남김)
- **인증**: `DOOR_TOKEN`을 설정하면 모든 API 요청에 `X-Token: <비밀번호>` 헤더가 필요합니다. `<img>` 태그는 헤더를 붙일 수 없어서 영상과 다운로드는 `?token=<비밀번호>`로 받습니다.
- **상태 갱신**: 서버가 먼저 알려 주는 방식(WebSocket)이 아니라 브라우저가 2초마다 물어보는 **폴링** 방식입니다.

### 5-2. ② 라즈베리파이 ↔ 아두이노 (시리얼 프로토콜)

규칙: **라즈베리파이가 명령 한 줄을 보내면 아두이노가 응답 한 줄을 보냅니다.** 아두이노가 먼저 말을 거는 일은 없어요.

| 명령 (파이 → 아두이노) | 아두이노 동작 | 응답 (아두이노 → 파이) |
|---|---|---|
| `PING` | 없음 (연결 확인용) | `PONG` |
| `STATUS` | 현재 상태 보고 | `STATE DOOR=0` (잠김) / `STATE DOOR=1` (잠금 해제) |
| `DOOR_OPEN` | 키패드나 카드로 연 것과 똑같이 잠금 해제 | `OK DOOR_OPEN` |
| `DOOR_CLOSE` | 즉시 잠금 | `OK DOOR_CLOSE` |
| 그 외 | 없음 | `ERR UNKNOWN` |

- 서버는 명령을 보낸 뒤 **1초 동안** 응답을 기다립니다. 응답이 없는 일이 3번 연속 생기면 포트를 다시 찾아요.
- 그래서 아두이노는 (1) 응답 외에는 아무것도 출력하지 않고(`SERIAL_LOG 0`), (2) LCD 메시지나 부저를 기다리는 중에도 `waitMs()` 안에서 명령을 받아 바로 응답합니다.
- `DOOR_OPEN`과 `DOOR_CLOSE`는 **응답을 먼저 보내고**, 진행 중이던 화면이나 소리가 끝난 뒤 `loop()`에서 실제로 실행합니다. 이 사이에 `STATUS`가 오면 곧 바뀔 상태를 미리 보고합니다.
- 상태는 아두이노에만 있습니다. 키패드나 카드로 연 경우도 `STATUS`에 반영되니, 웹 화면에는 2초 안에 표시돼요.

**포트 자동 탐색**: `/dev/ttyACM*` → `/dev/ttyUSB*` → `/dev/serial0` 순서로 열어 보고, `PING`에 `PONG`이라고 답하는 포트만 아두이노로 씁니다. 아두이노 우노는 USB에 연결하면 자동으로 리셋되기 때문에 포트를 연 뒤 잠깐 기다렸다가 PING을 보냅니다.

### 5-3. 웹에서 문열림을 누를 때의 흐름

```mermaid
sequenceDiagram
    participant B as 브라우저
    participant P as 라즈베리파이 (app.py)
    participant A as 아두이노
    participant H as 서보 / LED / LCD

    B->>P: POST /api/cmd/door_open  (X-Token)
    P->>P: 토큰 확인, serial.log에 TX 기록
    P->>A: "DOOR_OPEN\n"
    A-->>P: "OK DOOR_OPEN\n"
    P-->>B: {"ok": true, "cmd": "door_open"}
    A->>H: 서보 90°, 초록 LED, 부저, LCD 표시
    loop 2초마다
        B->>P: GET /api/status
        P->>A: "STATUS\n"
        A-->>P: "STATE DOOR=1\n"
        P-->>B: {"connected": true, "door": true, "cam": false}
    end
    Note over A,H: 10초 안에 문을 안 열면 자동 잠금 → 다음 STATUS에서 DOOR=0
```

### 5-4. 카메라 영상 (MJPEG)
```
Pi 카메라 ─CSI→ picamera2 ─JPEG 인코더→ FrameBuffer(최신 1장) ─▶ GET /api/video
                                                                  Content-Type: multipart/x-mixed-replace; boundary=frame
```
카메라는 웹에서 **카메라연결**을 눌렀을 때만 켜지고, **카메라연결해제**를 누르면 꺼집니다. 카메라는 시리얼 통신을 쓰지 않아요.

---

## 6. 동작 방식 (사용법)

**키패드**
- LCD에 `Enter Password:`가 뜬 상태에서 숫자 4자리를 누르면 자동으로 확인합니다. 누른 숫자는 0.4초 보였다가 `*`로 가려져요.
- 맞으면 잠금이 풀리고(서보 90°, 초록 LED, 삐-삐-), 틀리면 `Wrong Password!`와 함께 긴 경고음이 납니다.
- **비밀번호 변경**: `*`를 3초 동안 누르고 있으면 `New Password:` 화면이 나옵니다. 새 4자리를 입력하면 변경되고, 도중에 `*`를 누르면 취소돼요. (재부팅하면 `0822`로 돌아감)
- 잠금이 풀린 상태에서 `#`을 누르면 바로 다시 잠깁니다.

**RFID**: `authUsers[]`에 등록된 카드를 대면 LCD에 이름이 표시되고 잠금이 풀립니다. 등록되지 않은 카드는 거부돼요.
- 새 카드 등록 방법: `SERIAL_LOG`를 1로 바꿔 업로드 → 시리얼 모니터에서 카드를 대고 `DETECTED_UID` 확인 → `authUsers[]`에 추가 → `SERIAL_LOG`를 0으로 되돌려 다시 업로드

**문 감지 버튼** (`USE_DOOR_SWITCH = true`)
- 잠금 해제 후 10초 안에 문을 열지 않으면(버튼이 눌린 채로 있으면) 자동으로 다시 잠깁니다.
- 문을 열었다가(버튼에서 떨어짐) 다시 닫으면(버튼 눌림) 자동으로 잠깁니다.

**웹**: 문열림과 문닫힘 버튼, 카메라 켜기/끄기, 상태와 로그 확인이 가능합니다. 웹으로 연 경우에도 위의 자동 잠금 규칙은 똑같이 적용돼요.

---

## 7. 설치

### 7-1. 아두이노
1. Arduino IDE에서 라이브러리 매니저로 **MFRC522**를 설치합니다.
2. `arduino/door_combined_2/door_combined_2.ino`를 우노에 업로드합니다.
3. 시리얼 모니터(9600, 줄바꿈 LF)에서 `PING`, `STATUS`, `DOOR_OPEN`, `DOOR_CLOSE`로 테스트할 수 있어요.

> 참고: 자동 설치기(`door_setup.sh`)는 현재 **`arduino/door_io`**(서보와 LED만 있는 단순 버전)를 업로드하고 Servo 라이브러리만 설치합니다. 완성 버전을 쓰려면 위처럼 직접 업로드하거나, `installer/door_setup.head.sh`의 `SKETCH_DIR`을 바꾸고 `lib install MFRC522`를 추가한 뒤 `build.sh`를 다시 실행하세요.

### 7-2. 새 라즈베리파이 빠른 설치 (`door_setup.sh`)
`door_setup.sh` 한 파일에 프로젝트 파일이 모두 들어 있습니다. 새 파이에서:

```bash
nano door_setup.sh        # door_setup.sh 내용을 붙여넣고 Ctrl+O, Enter, Ctrl+X
bash door_setup.sh        # 비밀번호 설정 시: DOOR_TOKEN=비밀번호 bash door_setup.sh
```
- 패키지 설치, 권한, Tailscale, 아두이노 업로드, 부팅 시 자동 실행까지 한 번에 진행합니다.
- 직접 할 일은 Tailscale 로그인 링크를 PC 브라우저에서 여는 것뿐이에요.
- 아두이노가 연결되어 있지 않으면 업로드만 건너뜁니다 (연결 후 다시 실행).
- 여러 번 실행해도 됩니다 (접속 비밀번호 파일은 유지).

코드를 고친 뒤에는 PC에서 `bash installer/build.sh`로 `door_setup.sh`를 다시 만듭니다.

### 7-3. 라즈베리파이 수동 설치
`raspberrypi` 폴더를 라즈베리파이로 복사한 뒤:

```bash
cd raspberrypi
python3 -m venv --system-site-packages venv && source venv/bin/activate
pip install -r requirements.txt
sudo apt install -y python3-picamera2   # 카메라 (venv는 --system-site-packages 로 만들어야 보임)
sudo usermod -aG dialout $USER          # 시리얼 권한 (한 번만, 재로그인 필요)

DOOR_TOKEN=원하는비밀번호 python3 app.py
```

| 실행 옵션 | 설명 |
|---|---|
| `--port /dev/ttyACM0` | 시리얼 포트 직접 지정 (자동 탐색 안 함) |
| `--mock` | 아두이노·카메라 없이 UI만 확인 (가짜 영상은 Pillow 필요) |
| `--host tailscale` | Tailscale IP에서만 접속 허용 |
| `--host 127.0.0.1` | `tailscale serve`(HTTPS) 뒤에서 사용 |
| `--http-port 5000` | 웹 포트 (기본 5000, 환경변수 `PORT`) |
| `--log-dir /경로`, `--log-days 90` | 로그 저장 폴더, 보관 일수 |

카메라 해상도와 프레임은 `app.py` 상단의 `CAM_SIZE`, `CAM_FPS`에서 바꿉니다.

### 7-4. Tailscale로 어디서든 접속 (권장)
**PC (Windows)**: 설치 후 트레이 아이콘에서 로그인
```powershell
winget install Tailscale.Tailscale
```
휴대폰도 쓰려면 앱스토어에서 Tailscale 앱을 설치하고 같은 계정으로 로그인하세요.

**라즈베리파이**: 설치, 로그인, 자동 실행까지 한 번에
```bash
cd raspberrypi
bash setup_pi.sh
```
- `sudo tailscale up` 단계에서 나오는 링크를 PC 브라우저로 열어 **PC와 같은 계정**으로 로그인합니다.
- 접속 방식을 선택합니다.
  - `1` → `http://<100.x.x.x>:5000` 또는 `http://<파이이름>:5000` (MagicDNS)
  - `2` → `https://<파이이름>.<tailnet>.ts.net` (HTTPS, 로그에 접속자 계정 표시)
- 이후 부팅하면 자동으로 실행됩니다: `systemctl status door`, 로그는 `journalctl -u door -f`

같은 공유기 안에서만 쓸 때는 `http://<라즈베리파이 IP>:5000`으로 접속합니다 (IP 확인: 파이에서 `hostname -I`).

---

## 8. 웹 API

| 메서드 | 경로 | 설명 |
|---|---|---|
| GET | `/` | 웹 화면 (`static/index.html`) |
| GET | `/api/auth` | 비밀번호 필요 여부 `{"required": true, "valid": false}` (인증 없이 호출 가능) |
| GET | `/api/status` | `{"connected": true, "door": false, "cam": false, "mock": false}` |
| POST | `/api/cmd/door_open` | 문열림 (시리얼 `DOOR_OPEN`) |
| POST | `/api/cmd/door_close` | 문닫힘 (시리얼 `DOOR_CLOSE`) |
| POST | `/api/cmd/cam_on` | 카메라 켜기 |
| POST | `/api/cmd/cam_off` | 카메라 끄기 |
| GET | `/api/video` | 카메라 영상 (MJPEG). 카메라가 꺼져 있으면 503 |
| GET | `/api/serial-log?since=<id>` | 최근 로그 300줄 중 `id` 이후 항목 `{"entries": [...], "last": 번호}` |
| GET | `/api/serial-log/download` | 오늘자 `serial.log` 내려받기 |

`DOOR_TOKEN`을 설정했다면 `X-Token: <비밀번호>` 헤더가 필요합니다 (영상과 다운로드는 `?token=<비밀번호>`). 실패하면 `401 {"ok": false, "error": "인증 필요"}`를 돌려줍니다.

명령 API 응답 예시:
```json
{"ok": true, "cmd": "door_open"}
{"ok": false, "error": "아두이노가 연결되어 있지 않습니다"}
```

---

## 9. 시리얼 통신 로그

pyserial로 아두이노와 주고받은 내용을 `raspberrypi/logs/serial.log`에 저장합니다.
```
2026-12-05 16:52:49.742 [100.x.x.x] TX> DOOR_OPEN       ← 파이 → 아두이노
2026-12-05 16:52:49.743 [100.x.x.x] RX< OK DOOR_OPEN    ← 아두이노 → 파이
2026-12-05 16:52:49.743 SYS 문열림  [100.x.x.x]
2026-12-05 16:52:56.055 SYS 카메라연결  [100.x.x.x]
```
- `[ ]` 안은 명령을 보낸 접속자입니다 (IP 또는 Tailscale 계정).
- 2초마다 하는 상태 조회(STATUS)는 결과가 바뀔 때만 기록합니다.
- 자정마다 `serial.log.2026-12-05`처럼 날짜별 파일로 넘어가고, 30일치를 보관합니다.
- 웹 화면 맨 아래 **시리얼 통신 로그** 패널에서 실시간으로 볼 수 있어요.
- 터미널에서 실시간 보기: `tail -f ~/raspberrypi/logs/serial.log`

---

## 10. 문제 해결

| 증상 | 확인할 것 |
|---|---|
| 웹에 접속이 안 됨 | PC에서 `tailscale status`에 파이가 보이는지 확인 (안 보이면 두 기기의 계정이 다름), `tailscale ping <파이이름>` |
| 웹에 "아두이노 연결 끊김" | 파이에서 `ls /dev/ttyACM* /dev/ttyUSB*`, dialout 그룹 추가 후 재로그인했는지 확인. 시리얼 로그에 "아두이노를 찾지 못했습니다 (확인한 포트: …)"가 보이면 스케치가 `PING`에 `PONG`으로 답하는지 확인 |
| 가끔 "응답 없음 (timeout)" | 아두이노 스케치의 `SERIAL_LOG`가 0인지 확인 (디버그 출력이 응답 자리를 차지함) |
| LCD에 글자가 안 보임 | 가변저항을 돌려 명암 조절, LCD 5번 RW가 GND인지 확인 |
| LCD 글자가 깨짐 | 데이터선 D4~D7 순서와 접촉 확인 (`arduino/lcd_test` 스케치로 진단) |
| 부팅 화면에 `RFID Check Wire!` | RC522 3.3V, GND, D10~D13, A3 배선과 납땜 확인 |
| 키가 눌리지 않거나 다른 키가 눌림 | 키패드 핀 방향 확인 (숫자 면 기준 왼쪽부터 R1~R4, C1~C3) |
| 열리자마자 다시 잠김 | `USE_DOOR_SWITCH = true`인데 문 감지 버튼이 연결되지 않음 → 버튼을 연결하거나 `false`로 변경 |

---

## 11. 폴더 구조와 파일 설명

```
원격 디지털 도어락/
├── README.md
├── door_setup.sh                 # 파일 하나짜리 라즈베리파이 자동 설치기 (build.sh 결과물)
├── pi_install.txt                # 라즈베리파이 설치 메모
├── arduino/
│   ├── door_combined_2/          # ★ 현재 버전: 키패드 + RFID(6명) + 문 감지 버튼 + 듀얼 LED + 원격 제어
│   ├── door_combined/            # 이전 통합 버전 (D5·D6 고장 대응, A0~A3 공유 배선) ← wiring/ HTML 결선도 기준
│   ├── door_keypad_io/           # 키패드 + LCD + 서보 버전 (원격 제어 없음)
│   ├── door_io/                  # 원격 제어 전용 최소 버전 (서보 D8, LED D7) ← 자동 설치기가 업로드
│   ├── lcd_test/, lcd_test_alt/  # LCD 배선 진단
│   ├── led_d5_d6_test/           # D5·D6 핀 고장 진단
│   └── pin_short_test/           # D2~D7 핀 쇼트 진단
├── raspberrypi/
│   ├── app.py                    # Flask 웹 서버 + 시리얼 + 카메라
│   ├── requirements.txt          # flask, pyserial
│   ├── setup_pi.sh               # Tailscale + 자동 실행 설정
│   └── static/index.html         # 웹 화면
├── installer/
│   ├── door_setup.head.sh        # 설치기 본문
│   └── build.sh                  # door_setup.sh 생성
└── wiring/
    └── door_combined_wiring.html # 인터랙티브 결선도 + 배선 체크리스트 (door_combined 기준)
```
