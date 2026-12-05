"""
원격 디지털 도어락 - 라즈베리파이 웹 서버
PC 브라우저 → (HTTP) → 라즈베리파이 Flask 서버 → (Serial) → 아두이노 IO

실행:
    python3 app.py                 # 시리얼 포트 자동 탐색
    python3 app.py --port /dev/ttyACM0
    python3 app.py --mock          # 아두이노 없이 UI 테스트

접속:  http://<라즈베리파이 IP>:5000
"""
import argparse
import glob
import os
import threading
import time
from collections import deque
from datetime import datetime

from flask import Flask, jsonify, request, send_from_directory

# ───────────────────────── 설정 ─────────────────────────
BAUD = 9600
# 웹 UI에 표시할 출력 핀과 이름 (아두이노 스케치의 OUTPUT_PINS 와 맞춰주세요)
PINS = {
    2: "출력 D2",
    3: "출력 D3",
    4: "출력 D4",
    5: "출력 D5",
    6: "부저",
    7: "도어락 릴레이",
    8: "출력 D8",
    13: "보드 LED",
}
LOCK_PIN = 7            # 도어락 릴레이가 연결된 핀
UNLOCK_MS = 3000        # 열림 유지 시간(ms) 기본값
# 접속 비밀번호. 환경변수 DOOR_TOKEN 이 비어 있으면 인증 없이 동작
TOKEN = os.environ.get("DOOR_TOKEN", "")

app = Flask(__name__, static_folder="static")
logs = deque(maxlen=200)


def tailscale_ip():
    """이 기기의 Tailscale IPv4 (100.x.x.x). 없으면 None."""
    import subprocess
    try:
        out = subprocess.run(["tailscale", "ip", "-4"], capture_output=True,
                             text=True, timeout=5).stdout.split()
        return out[0] if out else None
    except Exception:
        return None


def who():
    """tailscale serve 로 접속하면 요청자의 Tailscale 계정이 헤더로 들어옴"""
    try:
        return request.headers.get("Tailscale-User-Login") or request.remote_addr
    except RuntimeError:  # 요청 컨텍스트 밖
        return None


def log(msg, kind="info"):
    user = who()
    if user:
        msg = f"{msg}  [{user}]"
    entry = {"t": datetime.now().strftime("%H:%M:%S"), "msg": msg, "kind": kind}
    logs.append(entry)
    try:
        print(f"[{entry['t']}] {msg}", flush=True)
    except UnicodeEncodeError:  # 일부 콘솔(cp949 등)에서 이모지 출력 불가
        print(f"[{entry['t']}] {msg}".encode("ascii", "replace").decode(), flush=True)


# ───────────────────────── 시리얼 ─────────────────────────
class Arduino:
    """줄 단위 텍스트 프로토콜. 명령 1줄 보내고 응답 1줄 받음."""

    def __init__(self, port=None, mock=False):
        self.port = port
        self.mock = mock
        self.ser = None
        self.lock = threading.Lock()
        self.mock_state = {p: 0 for p in PINS}

    @property
    def connected(self):
        return self.mock or (self.ser is not None and self.ser.is_open)

    def connect(self):
        if self.mock:
            log("MOCK 모드로 시작 (아두이노 없이 동작)", "warn")
            return True
        import serial  # pyserial

        port = self.port or self._find_port()
        if not port:
            log("아두이노 시리얼 포트를 찾지 못했습니다", "error")
            return False
        try:
            self.ser = serial.Serial(port, BAUD, timeout=1)
            time.sleep(2)  # 포트를 열면 아두이노가 리셋되므로 부팅 대기
            self.ser.reset_input_buffer()
            self.port = port
            log(f"시리얼 연결됨: {port} @ {BAUD}", "ok")
            return True
        except Exception as e:
            self.ser = None
            log(f"시리얼 연결 실패 ({port}): {e}", "error")
            return False

    @staticmethod
    def _find_port():
        for pattern in ("/dev/ttyACM*", "/dev/ttyUSB*", "/dev/serial0"):
            found = sorted(glob.glob(pattern))
            if found:
                return found[0]
        return None

    def send(self, cmd):
        with self.lock:
            if self.mock:
                return self._mock_reply(cmd)
            if not self.connected and not self.connect():
                raise RuntimeError("아두이노가 연결되어 있지 않습니다")
            try:
                self.ser.write((cmd + "\n").encode())
                reply = self.ser.readline().decode(errors="ignore").strip()
            except Exception as e:
                try:
                    self.ser.close()
                except Exception:
                    pass
                self.ser = None
                raise RuntimeError(f"시리얼 통신 오류: {e}")
            if not reply:
                raise RuntimeError("아두이노 응답 없음 (timeout)")
            return reply

    def _mock_reply(self, cmd):
        parts = cmd.split()
        op = parts[0]
        if op == "PING":
            return "PONG"
        if op == "SET":
            self.mock_state[int(parts[1])] = int(parts[2])
            return f"OK SET {parts[1]} {parts[2]}"
        if op == "PULSE":
            pin, ms = int(parts[1]), int(parts[2])
            self.mock_state[pin] = 1

            def off():
                time.sleep(ms / 1000)
                self.mock_state[pin] = 0
            threading.Thread(target=off, daemon=True).start()
            return f"OK PULSE {pin} {ms}"
        if op == "GET":
            return "STATE " + ",".join(f"{p}:{v}" for p, v in self.mock_state.items())
        return "ERR UNKNOWN"


arduino: Arduino = None  # main 에서 생성


def parse_state(reply):
    """'STATE 2:0,3:1,...' → {2:0, 3:1, ...}"""
    if not reply.startswith("STATE"):
        raise RuntimeError(f"잘못된 응답: {reply}")
    body = reply[5:].strip()
    out = {}
    for item in filter(None, body.split(",")):
        p, v = item.split(":")
        out[int(p)] = int(v)
    return out


# ───────────────────────── 인증 ─────────────────────────
@app.before_request
def check_token():
    if not TOKEN or not request.path.startswith("/api/") or request.path == "/api/auth":
        return None
    if request.headers.get("X-Token") != TOKEN:
        return jsonify(ok=False, error="인증 필요"), 401
    return None


def fail(e, code=500):
    log(str(e), "error")
    return jsonify(ok=False, error=str(e)), code


# ───────────────────────── API ─────────────────────────
@app.get("/")
def index():
    return send_from_directory(app.static_folder, "index.html")


@app.get("/api/auth")
def auth_info():
    required = bool(TOKEN)
    valid = (not required) or request.headers.get("X-Token") == TOKEN
    return jsonify(required=required, valid=valid)


@app.get("/api/config")
def config():
    return jsonify(
        pins=[{"pin": p, "name": n} for p, n in PINS.items()],
        lockPin=LOCK_PIN,
        unlockMs=UNLOCK_MS,
    )


@app.get("/api/status")
def status():
    try:
        state = parse_state(arduino.send("GET"))
        return jsonify(ok=True, connected=True, mock=arduino.mock,
                       port=arduino.port, state=state)
    except Exception as e:
        return jsonify(ok=False, connected=False, mock=arduino.mock,
                       port=arduino.port, error=str(e))


@app.get("/api/log")
def get_log():
    return jsonify(list(logs))


@app.post("/api/pin")
def set_pin():
    data = request.get_json(force=True)
    pin, value = int(data["pin"]), 1 if data.get("value") else 0
    if pin not in PINS:
        return fail(f"허용되지 않은 핀: {pin}", 400)
    try:
        reply = arduino.send(f"SET {pin} {value}")
        log(f"D{pin} ({PINS[pin]}) → {'HIGH' if value else 'LOW'}", "ok")
        return jsonify(ok=True, reply=reply)
    except Exception as e:
        return fail(e)


@app.post("/api/pulse")
def pulse():
    data = request.get_json(force=True)
    pin = int(data["pin"])
    ms = max(10, min(int(data.get("ms", 500)), 60000))
    if pin not in PINS:
        return fail(f"허용되지 않은 핀: {pin}", 400)
    try:
        reply = arduino.send(f"PULSE {pin} {ms}")
        log(f"D{pin} ({PINS[pin]}) 펄스 {ms}ms", "ok")
        return jsonify(ok=True, reply=reply)
    except Exception as e:
        return fail(e)


@app.post("/api/unlock")
def unlock():
    data = request.get_json(silent=True) or {}
    ms = max(100, min(int(data.get("ms", UNLOCK_MS)), 60000))
    try:
        reply = arduino.send(f"PULSE {LOCK_PIN} {ms}")
        log(f"🔓 도어락 열림 ({ms / 1000:.1f}초)", "ok")
        return jsonify(ok=True, reply=reply, ms=ms)
    except Exception as e:
        return fail(e)


@app.post("/api/lock")
def lock_now():
    try:
        reply = arduino.send(f"SET {LOCK_PIN} 0")
        log("🔒 도어락 잠금", "ok")
        return jsonify(ok=True, reply=reply)
    except Exception as e:
        return fail(e)


@app.post("/api/alloff")
def all_off():
    try:
        for p in PINS:
            arduino.send(f"SET {p} 0")
        log("모든 출력 OFF", "warn")
        return jsonify(ok=True)
    except Exception as e:
        return fail(e)


@app.post("/api/reconnect")
def reconnect():
    with arduino.lock:
        if arduino.ser:
            try:
                arduino.ser.close()
            except Exception:
                pass
            arduino.ser = None
    ok = arduino.connect()
    return jsonify(ok=ok)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", help="시리얼 포트 (예: /dev/ttyACM0). 생략 시 자동 탐색")
    ap.add_argument("--mock", action="store_true", help="아두이노 없이 가짜 응답으로 실행")
    ap.add_argument("--host", default="0.0.0.0",
                    help="바인딩 주소. 'tailscale' = Tailscale IP에서만 접속 허용, "
                         "'127.0.0.1' = tailscale serve(HTTPS) 뒤에서 사용")
    ap.add_argument("--http-port", type=int, default=int(os.environ.get("PORT", 5000)))
    args = ap.parse_args()

    arduino = Arduino(port=args.port, mock=args.mock)
    arduino.connect()
    if TOKEN:
        log("접속 비밀번호 사용 중 (DOOR_TOKEN)", "info")
    else:
        log("접속 비밀번호 없음 — 외부 공개 시 DOOR_TOKEN 설정 권장", "warn")
    host = args.host
    if host == "tailscale":
        host = tailscale_ip()
        if not host:
            raise SystemExit("Tailscale IP를 찾지 못했습니다. 'sudo tailscale up' 으로 로그인했는지 확인하세요.")
        log(f"Tailscale 전용 모드: http://{host}:{args.http_port}", "ok")
    app.run(host=host, port=args.http_port, threaded=True)
