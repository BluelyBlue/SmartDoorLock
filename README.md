# 원격 디지털 도어락

## 명령 구조
웹에서 보내는 명령은 4개입니다.

| 웹 버튼 | HTTP 요청 | 라즈베리파이가 하는 일 | 아두이노 응답 |
|---|---|---|---|
| 문열림 | `POST /api/cmd/door_open` | 시리얼로 `DOOR_OPEN` 전송 → 서보(D8) 90도 + LED(D7) ON | `OK DOOR_OPEN` |
| 문닫힘 | `POST /api/cmd/door_close` | 시리얼로 `DOOR_CLOSE` 전송 → 서보 0도 + LED OFF | `OK DOOR_CLOSE` |
| 카메라연결 | `POST /api/cmd/cam_on` | 파이 카메라 켜고 웹에 영상 표시 | (시리얼 없음) |
| 카메라연결해제 | `POST /api/cmd/cam_off` | 카메라 끄고 웹에 "영상 연결 끊김" 표시 | (시리얼 없음) |

```
PC 브라우저 ─(Tailscale)─▶ 라즈베리파이 app.py ─┬─ USB 시리얼 9600 ─▶ 아두이노 ─▶ 서보(D8), LED(D7)
                                                 └─ Pi 카메라 ─▶ 웹 영상 (MJPEG /api/video)
```

## 1. 아두이노
`arduino/door_io/door_io.ino` 를 업로드합니다.
- 각도는 스케치 상단 `ANGLE_OPEN`, `ANGLE_CLOSED`
- Servo 라이브러리 필요 (arduino-cli: `arduino-cli lib install Servo`, Arduino IDE는 기본 포함)

시리얼 모니터(9600, 줄바꿈 LF)에서 `PING`, `STATUS`, `DOOR_OPEN`, `DOOR_CLOSE` 로 테스트할 수 있습니다.

## 새 라즈베리파이 빠른 설치 (door_setup.sh)
`door_setup.sh` 한 파일에 프로젝트 파일이 모두 들어 있습니다. 새 파이에서:

```bash
nano door_setup.sh        # door_setup.sh 내용을 붙여넣고 Ctrl+O, Enter, Ctrl+X
bash door_setup.sh        # 비밀번호 설정 시: DOOR_TOKEN=비밀번호 bash door_setup.sh
```
- 패키지 설치, 권한, Tailscale, 아두이노 Uno 업로드(Servo 포함), 부팅 시 자동 실행까지 한 번에 진행
- 직접 할 일은 Tailscale 로그인 링크를 PC 브라우저에서 여는 것뿐
- 아두이노가 연결되어 있지 않으면 업로드만 건너뜀 (연결 후 다시 실행)
- 여러 번 실행해도 됨 (접속 비밀번호 파일 유지)

코드를 고친 뒤에는 PC에서 `bash installer/build.sh` 로 `door_setup.sh` 를 다시 만듭니다.

## 2. 라즈베리파이 (수동 설치)
`raspberrypi` 폴더를 라즈베리파이로 복사한 뒤:

```bash
cd raspberrypi
python3 -m venv --system-site-packages venv && source venv/bin/activate
pip install -r requirements.txt
sudo apt install -y python3-picamera2   # 카메라 (venv는 --system-site-packages 로 만들어야 보임)
sudo usermod -aG dialout $USER     # 시리얼 권한 (한 번만, 재로그인 필요)

DOOR_TOKEN=원하는비밀번호 python3 app.py
```

- 포트 자동 탐색: `/dev/ttyACM*` → `/dev/ttyUSB*` → `/dev/serial0` 순으로 열어 보고 `PING`에 `PONG`으로 답하는 포트만 아두이노로 사용
  - 다른 USB 시리얼 장치가 같이 꽂혀 있어도 아두이노를 골라 잡음
  - USB를 뽑았다 꽂아 이름이 바뀌어도(`ttyACM0` → `ttyACM1`) 다음 명령 때 다시 찾음, 서버 재시작 불필요
  - 연결된 포트가 3번 연속 응답이 없으면 다른 포트를 다시 찾음
  - 아두이노를 못 찾으면 5초마다 다시 찾음 (오류 로그는 한 번만 기록)
- 직접 지정: `--port /dev/ttyACM0` (이 경우 그 포트만 사용, 다른 포트로 옮기지 않음)
- 아두이노·카메라 없이 UI만 확인: `python3 app.py --mock` (가짜 영상은 Pillow 필요)
- 카메라 해상도/프레임은 `app.py` 상단 `CAM_SIZE`, `CAM_FPS`

### 시리얼 통신 로그
pyserial로 아두이노와 주고받은 내용을 `raspberrypi/logs/serial.log` 에 저장합니다.
```
2026-12-05 16:52:49.742 [100.101.5.7] TX> DOOR_OPEN       ← 파이 → 아두이노
2026-12-05 16:52:49.743 [100.101.5.7] RX< OK DOOR_OPEN    ← 아두이노 → 파이
2026-12-05 16:52:49.743 SYS 문열림  [100.101.5.7]
2026-12-05 16:52:56.055 SYS 카메라연결  [100.101.5.7]
```
- `[ ]` 안은 명령을 보낸 접속자 (IP 또는 Tailscale 계정)
- 2초마다 하는 상태 조회(STATUS)는 결과가 바뀔 때만 기록
- 자정마다 `serial.log.2026-12-05` 처럼 날짜별 파일로 넘어가고 30일치 보관
- 웹 화면 맨 아래 **시리얼 통신 로그** 패널에서 실시간으로 보기 (2초마다 갱신, 최근 300줄, `통신만` 필터, `다운로드` 버튼으로 오늘자 파일 받기)
- 터미널에서 실시간 보기: `tail -f ~/raspberrypi/logs/serial.log`
- 옵션: `--log-dir /경로` (저장 폴더), `--log-days 90` (보관 일수)

## 3. 접속
같은 네트워크의 PC에서 `http://<라즈베리파이 IP>:5000` (IP 확인: 파이에서 `hostname -I`)

## 4. Tailscale로 어디서든 접속 (권장)
포트포워딩 없이, 같은 Tailscale 계정에 로그인한 기기에서만 접속할 수 있습니다.

**PC (Windows)** — 설치 후 트레이 아이콘에서 로그인
```powershell
winget install Tailscale.Tailscale
```
휴대폰도 쓰려면 앱스토어에서 Tailscale 앱 설치 후 같은 계정으로 로그인.

**라즈베리파이** — 설치·로그인·자동 실행까지 한 번에
```bash
cd raspberrypi
bash setup_pi.sh
```
- `sudo tailscale up` 단계에서 나오는 링크를 PC 브라우저로 열어 **PC와 같은 계정**으로 로그인
- 접속 방식 선택
  - `1` → `http://<100.x.x.x>:5000` 또는 `http://<파이이름>:5000` (MagicDNS)
  - `2` → `https://<파이이름>.<tailnet>.ts.net` (`tailscale serve`, HTTPS + 로그에 누가 열었는지 계정 표시)
- 이후 부팅하면 자동 실행됩니다: `systemctl status door`, 로그 `journalctl -u door -f`

수동 실행 시: `python3 app.py --host tailscale` (Tailscale IP에서만 열림 → 공유기 내부망·외부에서는 접근 불가)

**문제 해결**
- PC에서 `tailscale status` 에 파이가 보이는지 확인 → 안 보이면 두 기기 계정이 다른 것
- `tailscale ping <파이이름>` 으로 연결 확인
- 접속은 되는데 "아두이노 연결 끊김" → 파이에서 `ls /dev/ttyACM* /dev/ttyUSB*`, dialout 그룹 추가 후 재부팅했는지 확인. 포트는 있는데 계속 끊김이면 아두이노에 업로드한 스케치가 `PING`에 `PONG`으로 답하는지 확인 (웹 화면 시리얼 로그에 "아두이노를 찾지 못했습니다 (확인한 포트: …)"가 표시됨)

## API
| 메서드 | 경로 | 설명 |
|---|---|---|
| GET | `/api/status` | `{"connected": true, "door": false, "cam": false}` |
| POST | `/api/cmd/door_open` | 문열림 |
| POST | `/api/cmd/door_close` | 문닫힘 |
| POST | `/api/cmd/cam_on` | 카메라연결 |
| POST | `/api/cmd/cam_off` | 카메라연결해제 |
| GET | `/api/video` | 카메라 영상 (MJPEG) |
| GET | `/api/serial-log?since=<id>` | 시리얼 로그 최근 300줄 중 `id` 이후 항목 `{"entries": [...], "last": 번호}` |
| GET | `/api/serial-log/download` | 오늘자 `serial.log` 파일 내려받기 |

`DOOR_TOKEN` 을 설정했다면 요청 헤더에 `X-Token: <비밀번호>` (영상·다운로드는 `?token=<비밀번호>`) 를 넣어야 합니다.
