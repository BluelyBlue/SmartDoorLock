# 원격 디지털 도어락

```
PC/폰 브라우저 ──HTTP──▶ 라즈베리파이 (Flask, app.py) ──USB 시리얼 9600──▶ 아두이노 (door_io.ino) ──IO──▶ 릴레이/도어락
```

## 1. 아두이노
`arduino/door_io/door_io.ino` 를 업로드합니다.
- 문 열기: 서보(D8) 90도 + LED(D7) ON / 문 닫기: 서보 0도 + LED OFF
- 각도는 스케치 상단 `ANGLE_OPEN`, `ANGLE_CLOSED`
- Servo 라이브러리 필요 (arduino-cli: `arduino-cli lib install Servo`, Arduino IDE는 기본 포함)

시리얼 모니터(9600, 줄바꿈 LF)에서 `PING`, `GET`, `OPEN`, `CLOSE` (또는 `SET 7 1`, `SET 7 0`) 로 테스트할 수 있습니다.

## 2. 라즈베리파이
`raspberrypi` 폴더를 라즈베리파이로 복사한 뒤:

```bash
cd raspberrypi
python3 -m venv venv && source venv/bin/activate
pip install -r requirements.txt
sudo usermod -aG dialout $USER     # 시리얼 권한 (한 번만, 재로그인 필요)

DOOR_TOKEN=원하는비밀번호 python3 app.py
```

- 포트는 `/dev/ttyACM*`, `/dev/ttyUSB*` 순으로 자동 탐색. 직접 지정: `--port /dev/ttyACM0`
- 아두이노 없이 UI만 확인: `python3 app.py --mock`
- 도어락 핀은 `app.py` 상단 `LOCK_PIN` (기본 D7)

### 시리얼 통신 로그
pyserial로 아두이노와 주고받은 내용을 `raspberrypi/logs/serial.log` 에 저장합니다.
```
2026-12-05 16:10:03.821 [100.101.5.7] TX> SET 7 1        ← 파이 → 아두이노
2026-12-05 16:10:03.821 [100.101.5.7] RX< OK SET 7 1     ← 아두이노 → 파이
2026-12-05 16:10:03.821 SYS 문 열기  [100.101.5.7]
```
- `[ ]` 안은 명령을 보낸 접속자 (IP 또는 Tailscale 계정)
- 2초마다 하는 상태 조회(GET)는 결과가 바뀔 때만 기록
- 자정마다 `serial.log.2026-12-05` 처럼 날짜별 파일로 넘어가고 30일치 보관
- 실시간 보기: `tail -f ~/raspberrypi/logs/serial.log`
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
- 접속은 되는데 "아두이노 연결 끊김" → 파이에서 `ls /dev/ttyACM* /dev/ttyUSB*`, dialout 그룹 추가 후 재부팅했는지 확인

## API
| 메서드 | 경로 | 본문 |
|---|---|---|
| GET | `/api/status` | – (`{"connected": true, "open": false}`) |
| POST | `/api/open` | – (도어락 핀 HIGH) |
| POST | `/api/close` | – (도어락 핀 LOW) |

`DOOR_TOKEN` 을 설정했다면 요청 헤더에 `X-Token: <비밀번호>` 를 넣어야 합니다.
