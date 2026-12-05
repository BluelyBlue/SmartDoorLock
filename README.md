# 원격 디지털 도어락

```
PC/폰 브라우저 ──HTTP──▶ 라즈베리파이 (Flask, app.py) ──USB 시리얼 9600──▶ 아두이노 (door_io.ino) ──IO──▶ 릴레이/도어락
```

## 1. 아두이노
`arduino/door_io/door_io.ino` 를 업로드합니다.
- 출력 핀: `OUTPUT_PINS` (기본 2,3,4,5,6,7,8,13)
- 릴레이가 LOW에서 동작하면 `ACTIVE_LOW = true`

시리얼 모니터(9600, 줄바꿈 LF)에서 `PING`, `GET`, `SET 13 1`, `PULSE 7 3000` 으로 테스트할 수 있습니다.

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
- 핀 이름 / 도어락 핀 / 기본 열림 시간은 `app.py` 상단 `PINS`, `LOCK_PIN`, `UNLOCK_MS`

## 3. 접속
같은 네트워크의 PC에서 `http://<라즈베리파이 IP>:5000` (IP 확인: 파이에서 `hostname -I`)

## API
| 메서드 | 경로 | 본문 |
|---|---|---|
| GET | `/api/status` | – |
| POST | `/api/unlock` | `{"ms": 3000}` |
| POST | `/api/lock` | – |
| POST | `/api/pin` | `{"pin": 13, "value": 1}` |
| POST | `/api/pulse` | `{"pin": 6, "ms": 500}` |
| POST | `/api/alloff` | – |

`DOOR_TOKEN` 을 설정했다면 요청 헤더에 `X-Token: <비밀번호>` 를 넣어야 합니다.
