"""
원격 디지털 도어락 - 라즈베리파이 웹 서버

  웹 명령 4개
    문열림 / 문닫힘            → 시리얼로 아두이노에 DOOR_OPEN / DOOR_CLOSE
    카메라연결 / 카메라연결해제 → 라즈베리파이 카메라 영상 스트리밍 시작 / 중지

실행:
    python3 app.py --host tailscale    # Tailscale 주소에서만 접속 허용
    python3 app.py --port /dev/ttyACM0 # 시리얼 포트 직접 지정 (생략 시 자동 탐색)
    python3 app.py --mock              # 아두이노·카메라 없이 UI 테스트

시리얼 송수신 로그:  logs/serial.log  (확인: tail -f logs/serial.log)
접속:  http://<라즈베리파이 IP>:5000
"""
import argparse
import glob
import io
import logging
import os
import re
import threading
import time
from collections import deque
from datetime import datetime
from logging.handlers import TimedRotatingFileHandler

from flask import Flask, Response, jsonify, request, send_from_directory

# ───────────────────────── 설정 ─────────────────────────
BAUD = 9600
RESCAN_SEC = 5          # 아두이노를 못 찾았을 때 다시 찾는 간격(초)
MAX_TIMEOUTS = 3        # 연속으로 응답이 없으면 포트를 다시 찾는 기준

# 문 명령 → 아두이노 시리얼 명령
DOOR_COMMANDS = {
    "door_open":  ("DOOR_OPEN",  "문열림"),
    "door_close": ("DOOR_CLOSE", "문닫힘"),
}
STATUS_CMD = "STATUS"            # 아두이노 응답 "STATE DOOR=0"

CAM_SIZE = (640, 480)            # 카메라 해상도
CAM_FPS = 15

# 접속 비밀번호. 환경변수 DOOR_TOKEN 이 비어 있으면 인증 없이 동작
TOKEN = os.environ.get("DOOR_TOKEN", "")

app = Flask(__name__, static_folder="static")

# ───────────────────────── 시리얼 로그 파일 ─────────────────────────
# logs/serial.log 에 기록, 자정마다 serial.log.YYYY-MM-DD 로 넘어가고 LOG_KEEP_DAYS 일치 보관
LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "logs")
LOG_KEEP_DAYS = 30
serial_log = logging.getLogger("serial")
serial_log.setLevel(logging.INFO)
serial_log.propagate = False


LOG_VIEW_MAX = 300          # 웹 UI 에 보여줄 최근 로그 줄 수
LOG_LINE_RE = re.compile(r"^(?:\[(?P<user>[^\]]*)\] )?(?P<kind>TX>|RX<|ERR|SYS) ?(?P<text>.*)$")
log_path_current = None


class LogBuffer(logging.Handler):
    """시리얼 로그를 메모리에도 보관 → 웹 UI 가 /api/serial-log 로 가져감"""

    def __init__(self):
        super().__init__()
        self.entries = deque(maxlen=LOG_VIEW_MAX)
        self.next_id = 1
        self.lock_ = threading.Lock()

    def add(self, stamp, message):
        m = LOG_LINE_RE.match(message)
        if not m:
            return
        kind = {"TX>": "tx", "RX<": "rx", "ERR": "err", "SYS": "sys"}[m.group("kind")]
        with self.lock_:
            self.entries.append({"id": self.next_id, "t": stamp, "kind": kind,
                                 "user": m.group("user") or "", "text": m.group("text")})
            self.next_id += 1

    def emit(self, record):
        t = datetime.fromtimestamp(record.created)
        self.add(f"{t:%Y-%m-%d %H:%M:%S}.{int(record.msecs):03d}", record.getMessage())

    def since(self, last_id):
        with self.lock_:
            return [e for e in self.entries if e["id"] > last_id]

    def preload(self, path):
        """서버 재시작 후에도 화면에 이전 기록이 보이도록 파일 끝부분을 읽어 둠"""
        try:
            with open(path, encoding="utf-8", errors="replace") as f:
                lines = deque(f, maxlen=LOG_VIEW_MAX)
        except FileNotFoundError:
            return
        for line in lines:
            line = line.rstrip("\r\n")
            if len(line) > 24:
                self.add(line[:23], line[24:])


log_buffer = LogBuffer()


def setup_serial_log(log_dir=LOG_DIR, keep_days=LOG_KEEP_DAYS):
    global log_path_current
    os.makedirs(log_dir, exist_ok=True)
    path = os.path.join(log_dir, "serial.log")
    log_buffer.preload(path)
    handler = TimedRotatingFileHandler(path, when="midnight",
                                       backupCount=keep_days, encoding="utf-8")
    handler.setFormatter(logging.Formatter("%(asctime)s.%(msecs)03d %(message)s",
                                           "%Y-%m-%d %H:%M:%S"))
    serial_log.addHandler(handler)
    serial_log.addHandler(log_buffer)
    log_path_current = path
    return path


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
    serial_log.info(f"SYS {msg}")
    line = f"[{datetime.now():%H:%M:%S}] {msg}"
    try:
        print(line, flush=True)
    except UnicodeEncodeError:  # 일부 콘솔(cp949 등)에서 한글/기호 출력 불가
        print(line.encode("ascii", "replace").decode(), flush=True)


# ───────────────────────── 아두이노 (시리얼) ─────────────────────────
class Arduino:
    """줄 단위 텍스트 프로토콜. 명령 1줄 보내고 응답 1줄 받음."""

    def __init__(self, port=None, mock=False):
        self.fixed_port = port      # --port 로 직접 지정한 포트 (없으면 자동 탐색)
        self.port = port
        self.mock = mock
        self.ser = None
        self.lock = threading.Lock()
        self.mock_door = 0
        self._last_status = None
        self._next_scan = 0.0       # 다음 탐색 가능 시각 (실패 후 너무 자주 찾지 않도록)
        self._miss_logged = False   # "못 찾음" 로그를 한 번만 남기기 위함
        self._timeouts = 0          # 연속 응답 없음 횟수

    @property
    def connected(self):
        return self.mock or (self.ser is not None and self.ser.is_open)

    def connect(self):
        """포트 후보마다 PING 을 보내 PONG 이 오는 포트를 아두이노로 사용"""
        if self.mock:
            log("MOCK 모드로 시작 (아두이노 없이 동작)", "warn")
            return True
        if time.time() < self._next_scan:
            return False
        import serial  # pyserial

        candidates = [self.fixed_port] if self.fixed_port else self._candidates()
        for port in candidates:
            ser = self._probe(serial, port)
            if ser:
                self.ser, self.port = ser, port
                self._miss_logged, self._timeouts = False, 0
                log(f"시리얼 연결됨: {port} @ {BAUD} (PING→PONG 확인)", "ok")
                return True

        self.port = self.fixed_port
        self._next_scan = time.time() + RESCAN_SEC
        if not self._miss_logged:
            tried = ", ".join(candidates) or "후보 없음"
            log(f"아두이노를 찾지 못했습니다 (확인한 포트: {tried}). {RESCAN_SEC}초마다 다시 찾습니다", "error")
            self._miss_logged = True
        return False

    @staticmethod
    def _candidates():
        """아두이노가 붙을 수 있는 포트: USB 보드(ttyACM), 호환 보드(ttyUSB), GPIO 시리얼(serial0)"""
        ports = sorted(glob.glob("/dev/ttyACM*")) + sorted(glob.glob("/dev/ttyUSB*"))
        if os.path.exists("/dev/serial0"):
            ports.append("/dev/serial0")
        return ports

    @staticmethod
    def _probe(serial, port):
        """포트를 열고 PING → PONG 이 오면 열린 포트를, 아니면 None"""
        try:
            ser = serial.Serial(port, BAUD, timeout=1)
        except Exception:
            return None
        try:
            time.sleep(2)  # 포트를 열면 아두이노가 리셋되므로 부팅 대기
            ser.reset_input_buffer()
            for _ in range(2):
                ser.write(b"PING\n")
                if ser.readline().decode(errors="ignore").strip() == "PONG":
                    serial_log.info(f"[-] TX> PING  ({port})")
                    serial_log.info(f"[-] RX< PONG  ({port})")
                    return ser
            ser.close()
        except Exception:
            try:
                ser.close()
            except Exception:
                pass
        return None

    def _drop(self):
        """연결을 끊고, 자동 탐색이면 다음 명령 때 포트를 처음부터 다시 찾게 함"""
        try:
            if self.ser:
                self.ser.close()
        except Exception:
            pass
        self.ser = None
        self.port = self.fixed_port
        self._timeouts = 0
        self._next_scan = 0.0

    def send(self, cmd):
        """명령 전송 + 시리얼 로그 파일 기록"""
        with self.lock:
            user = who() or "-"
            try:
                reply = self._transfer(cmd)
            except Exception as e:
                # 상태 조회 오류도 같은 오류가 반복되면 처음 한 번만 기록
                key = f"ERR {e}"
                if cmd != STATUS_CMD or key != self._last_status:
                    serial_log.info(f"[{user}] TX> {cmd}")
                    serial_log.info(f"[{user}] ERR {e}")
                self._last_status = key if cmd == STATUS_CMD else None
                raise
            # 상태 조회(STATUS)는 2초마다 오므로 응답이 바뀌었을 때만 기록
            if cmd != STATUS_CMD or reply != self._last_status:
                serial_log.info(f"[{user}] TX> {cmd}")
                serial_log.info(f"[{user}] RX< {reply}")
            if cmd == STATUS_CMD:
                self._last_status = reply
            return reply

    def _transfer(self, cmd):
        if self.mock:
            return self._mock_reply(cmd)
        # USB 를 뽑으면 장치 파일이 사라짐 → 끊고 다시 찾기
        if self.ser is not None and self.port and not os.path.exists(self.port):
            log(f"시리얼 포트가 사라졌습니다: {self.port} (다시 찾는 중)", "warn")
            self._drop()
        if not self.connected and not self.connect():
            raise RuntimeError("아두이노가 연결되어 있지 않습니다")
        try:
            self.ser.write((cmd + "\n").encode())
            reply = self.ser.readline().decode(errors="ignore").strip()
        except Exception as e:
            self._drop()
            raise RuntimeError(f"시리얼 통신 오류: {e}")
        if not reply:
            self._timeouts += 1
            if self._timeouts >= MAX_TIMEOUTS:   # 계속 응답이 없으면 다른 포트를 다시 찾아봄
                log(f"{self.port} 에서 {MAX_TIMEOUTS}번 연속 응답이 없어 포트를 다시 찾습니다", "warn")
                self._drop()
            raise RuntimeError("아두이노 응답 없음 (timeout)")
        self._timeouts = 0
        return reply

    def _mock_reply(self, cmd):
        if cmd == "PING":
            return "PONG"
        if cmd in ("DOOR_OPEN", "DOOR_CLOSE"):
            self.mock_door = 1 if cmd == "DOOR_OPEN" else 0
            return f"OK {cmd}"
        if cmd == STATUS_CMD:
            return f"STATE DOOR={self.mock_door}"
        return "ERR UNKNOWN"


def parse_state(reply):
    """'STATE DOOR=1' → {'DOOR': 1}"""
    if not reply.startswith("STATE"):
        raise RuntimeError(f"잘못된 응답: {reply}")
    out = {}
    for item in reply[5:].split():
        k, _, v = item.partition("=")
        out[k.upper()] = int(v or 0)
    return out


# ───────────────────────── 라즈베리파이 카메라 ─────────────────────────
class FrameBuffer(io.BufferedIOBase):
    """picamera2 JPEG 인코더가 프레임을 써 넣으면 최신 프레임을 보관하고 대기 중인 시청자에게 알림"""

    def __init__(self):
        self.frame = None
        self.cond = threading.Condition()

    def write(self, buf):
        with self.cond:
            self.frame = bytes(buf)
            self.cond.notify_all()
        return len(buf)


class Camera:
    def __init__(self, mock=False):
        self.mock = mock
        self.running = False
        self.buffer = FrameBuffer()
        self.picam = None
        self.lock = threading.Lock()

    def start(self):
        with self.lock:
            if self.running:
                return
            self.buffer = FrameBuffer()
            if self.mock:
                self.running = True
                threading.Thread(target=self._mock_loop, daemon=True).start()
                return
            try:
                from picamera2 import Picamera2
                from picamera2.encoders import JpegEncoder
                from picamera2.outputs import FileOutput
            except ImportError:
                raise RuntimeError("picamera2 가 없습니다: sudo apt install -y python3-picamera2")
            try:
                self.picam = Picamera2()
                cfg = self.picam.create_video_configuration(
                    main={"size": CAM_SIZE},
                    controls={"FrameRate": CAM_FPS})
                self.picam.configure(cfg)
                self.picam.start_recording(JpegEncoder(), FileOutput(self.buffer))
                self.running = True
            except Exception as e:
                self._close()
                raise RuntimeError(f"카메라를 열 수 없습니다: {e}")

    def stop(self):
        with self.lock:
            self.running = False
            self._close()
            with self.buffer.cond:          # 영상을 보고 있던 연결을 깨워서 종료시킴
                self.buffer.cond.notify_all()

    def _close(self):
        if self.picam:
            try:
                self.picam.stop_recording()
            except Exception:
                pass
            try:
                self.picam.close()
            except Exception:
                pass
            self.picam = None

    def frames(self):
        """MJPEG 스트림 생성기. 카메라가 꺼지면 끝남 → 브라우저 영상 끊김"""
        buf = self.buffer
        while self.running and self.buffer is buf:   # 껐다 켜면 새 버퍼가 생기므로 옛 연결은 종료
            with buf.cond:
                buf.cond.wait(timeout=2)
                frame = buf.frame
            if not self.running or frame is None:
                continue
            yield (b"--frame\r\nContent-Type: image/jpeg\r\n"
                   b"Content-Length: " + str(len(frame)).encode() + b"\r\n\r\n" + frame + b"\r\n")

    def _mock_loop(self):
        """카메라 없는 PC 테스트용: Pillow 로 시계 화면을 그려서 보냄"""
        try:
            from PIL import Image, ImageDraw
        except ImportError:
            log("MOCK 카메라에는 Pillow 가 필요합니다 (pip install pillow)", "warn")
            return
        buf = self.buffer
        n = 0
        while self.running:
            img = Image.new("RGB", CAM_SIZE, (30 + n % 60, 40, 70))
            d = ImageDraw.Draw(img)
            d.rectangle([40 + (n * 8) % 520, 200, 120 + (n * 8) % 520, 280], fill=(80, 200, 120))
            d.text((20, 20), f"MOCK CAMERA  {datetime.now():%H:%M:%S}  frame {n}", fill=(255, 255, 255))
            out = io.BytesIO()
            img.save(out, "JPEG", quality=70)
            buf.write(out.getvalue())
            n += 1
            time.sleep(1 / CAM_FPS)


arduino: Arduino = None  # main 에서 생성
camera: Camera = None


# ───────────────────────── 인증 ─────────────────────────
@app.before_request
def check_token():
    if not TOKEN or not request.path.startswith("/api/") or request.path == "/api/auth":
        return None
    # 영상(<img>)은 헤더를 못 붙이므로 ?token= 으로도 허용
    if TOKEN in (request.headers.get("X-Token"), request.args.get("token")):
        return None
    return jsonify(ok=False, error="인증 필요"), 401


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


@app.get("/api/status")
def status():
    res = {"mock": arduino.mock, "cam": camera.running}
    try:
        state = parse_state(arduino.send(STATUS_CMD))
        res.update(connected=True, door=bool(state.get("DOOR", 0)))
    except Exception as e:
        res.update(connected=False, door=False, error=str(e))
    return jsonify(res)


@app.post("/api/cmd/<name>")
def command(name):
    """웹 명령 4개: door_open / door_close / cam_on / cam_off"""
    try:
        if name in DOOR_COMMANDS:
            serial_cmd, label = DOOR_COMMANDS[name]
            reply = arduino.send(serial_cmd)
            if reply != f"OK {serial_cmd}":
                raise RuntimeError(f"아두이노 응답 오류: {reply}")
        elif name == "cam_on":
            camera.start()
            label = "카메라연결"
        elif name == "cam_off":
            camera.stop()
            label = "카메라연결해제"
        else:
            return fail(f"알 수 없는 명령: {name}", 400)
        log(label, "ok")
        return jsonify(ok=True, cmd=name)
    except Exception as e:
        return fail(e)


@app.get("/api/serial-log")
def serial_log_view():
    """웹 UI 용 최근 시리얼 로그. ?since=<마지막으로 받은 id> 이면 그 뒤 것만"""
    try:
        since = int(request.args.get("since", 0))
    except ValueError:
        since = 0
    # last: 서버가 재시작되면 번호가 1부터 다시 시작하므로 화면이 이를 알아채는 데 씀
    return jsonify(entries=log_buffer.since(since), last=log_buffer.next_id - 1)


@app.get("/api/serial-log/download")
def serial_log_download():
    """오늘자 serial.log 파일 내려받기"""
    if not log_path_current or not os.path.exists(log_path_current):
        return jsonify(ok=False, error="로그 파일이 없습니다"), 404
    return send_from_directory(os.path.dirname(log_path_current), "serial.log",
                               as_attachment=True,
                               download_name=f"serial-{datetime.now():%Y%m%d-%H%M}.log",
                               max_age=0)


@app.get("/api/video")
def video():
    if not camera.running:
        return jsonify(ok=False, error="카메라가 연결되어 있지 않습니다"), 503
    return Response(camera.frames(), mimetype="multipart/x-mixed-replace; boundary=frame",
                    headers={"Cache-Control": "no-store"})


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", help="시리얼 포트 (예: /dev/ttyACM0). 생략 시 자동 탐색")
    ap.add_argument("--mock", action="store_true", help="아두이노·카메라 없이 가짜 응답으로 실행")
    ap.add_argument("--host", default="0.0.0.0",
                    help="바인딩 주소. 'tailscale' = Tailscale IP에서만 접속 허용, "
                         "'127.0.0.1' = tailscale serve(HTTPS) 뒤에서 사용")
    ap.add_argument("--http-port", type=int, default=int(os.environ.get("PORT", 5000)))
    ap.add_argument("--log-dir", default=LOG_DIR, help="시리얼 로그 저장 폴더 (기본: app.py 옆 logs/)")
    ap.add_argument("--log-days", type=int, default=LOG_KEEP_DAYS, help="로그 보관 일수")
    args = ap.parse_args()

    log_path = setup_serial_log(args.log_dir, args.log_days)
    log(f"시리얼 로그 기록: {log_path}")
    arduino = Arduino(port=args.port, mock=args.mock)
    arduino.connect()
    camera = Camera(mock=args.mock)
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
