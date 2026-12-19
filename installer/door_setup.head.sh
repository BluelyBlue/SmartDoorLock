#!/usr/bin/env bash
# ============================================================================
#  원격 디지털 도어락 - 라즈베리파이 원클릭 설치
#
#  사용법 (sudo 없이 실행):
#      bash door_setup.sh
#
#  옵션 (앞에 붙여서 실행):
#      DOOR_TOKEN=비밀번호 bash door_setup.sh   # 웹 접속 비밀번호 설정
#      SKIP_ARDUINO=1 bash door_setup.sh        # 아두이노 업로드 건너뛰기
#      ARDUINO_PORT=/dev/ttyUSB1 bash door_setup.sh  # 업로드할 포트 직접 지정 (보통은 자동)
#
#  하는 일
#    1. 프로젝트 파일 풀기 (~/raspberrypi, ~/arduino/door_io)
#    2. Flask, pyserial, picamera2 설치
#    3. 시리얼·카메라 사용 권한
#    4. Tailscale 설치 + 로그인 (링크만 직접 열기)
#    5. arduino-cli + Servo 라이브러리 설치, 아두이노 Uno 업로드
#    6. 부팅 시 자동 실행 서비스(door) 등록 + 시작
#
#  여러 번 실행해도 됩니다 (이미 된 단계는 건너뜀, 접속 비밀번호 파일은 유지).
# ============================================================================
set -euo pipefail

BOARD="arduino:avr:uno"
HTTP_PORT=5000

say()  { printf '\n\033[1;36m== %s\033[0m\n' "$*"; }
ok()   { printf '   \033[32m✓\033[0m %s\n' "$*"; }
warn() { printf '   \033[33m! %s\033[0m\n' "$*"; }
die()  { printf '\n\033[31m설치 중단: %s\033[0m\n' "$*"; exit 1; }

[ "$(id -u)" -eq 0 ] && die "sudo 없이 실행하세요:  bash $0"
command -v sudo >/dev/null || die "sudo 가 없습니다"
SELF="$(readlink -f "$0")"
[ -f "$SELF" ] || die "파일로 저장한 뒤 실행하세요:  bash door_setup.sh"

USER_NAME="$(whoami)"
APP_DIR="$HOME/raspberrypi"
SKETCH_DIR="$HOME/arduino/door_io"
export PATH="$HOME/.local/bin:$PATH"

sudo -v || die "sudo 권한이 필요합니다"

# ─── 1. 프로젝트 파일 ───────────────────────────────────────────────
say "1/6 프로젝트 파일 풀기"
sudo systemctl stop door 2>/dev/null || true
pkill -f "raspberrypi/app.py" 2>/dev/null || true
sed -n '/^__DOOR_PAYLOAD_BELOW__$/,$p' "$SELF" | tail -n +2 | base64 -d | tar xzf - -C "$HOME" \
  || die "내장 파일이 손상되었습니다. door_setup.sh 를 다시 받아 주세요"
mkdir -p "$APP_DIR/logs"
ok "$APP_DIR"
ok "$SKETCH_DIR"

# ─── 2. 파이썬 패키지 ───────────────────────────────────────────────
say "2/6 파이썬 패키지 설치 (몇 분 걸릴 수 있음)"
sudo apt-get update -qq
sudo apt-get install -y -qq curl python3-flask python3-serial >/dev/null
ok "Flask, pyserial"
if sudo apt-get install -y -qq python3-picamera2 >/dev/null 2>&1; then
  ok "picamera2 (카메라)"
else
  warn "picamera2 설치 실패 - 카메라 기능만 동작하지 않습니다"
fi

# ─── 3. 권한 ────────────────────────────────────────────────────────
say "3/6 시리얼·카메라 권한"
NEED_REBOOT=0
for g in dialout video; do
  if id -nG "$USER_NAME" | tr ' ' '\n' | grep -qx "$g"; then
    ok "$g 그룹 이미 있음"
  else
    sudo usermod -aG "$g" "$USER_NAME"; NEED_REBOOT=1; ok "$g 그룹 추가"
  fi
done

# ─── 4. Tailscale ───────────────────────────────────────────────────
say "4/6 Tailscale"
if ! command -v tailscale >/dev/null; then
  curl -fsSL https://tailscale.com/install.sh | sh
fi
if ! tailscale ip -4 >/dev/null 2>&1; then
  echo
  echo "   아래에 나오는 https://login.tailscale.com/... 링크를"
  echo "   PC 브라우저에서 열고, PC와 같은 Tailscale 계정으로 로그인하세요."
  echo "   로그인하면 자동으로 다음 단계로 넘어갑니다."
  echo
  sudo tailscale up
fi
TS_IP="$(tailscale ip -4 | head -1)"
[ -n "$TS_IP" ] || die "Tailscale IP 를 얻지 못했습니다"
ok "Tailscale IP: $TS_IP"

# ─── 5. 아두이노 업로드 ─────────────────────────────────────────────
say "5/6 아두이노 업로드"
ARD_PORT="$(ls /dev/ttyACM* /dev/ttyUSB* 2>/dev/null | head -1 || true)"
if [ "${SKIP_ARDUINO:-0}" = "1" ]; then
  warn "SKIP_ARDUINO=1 - 건너뜀"
elif [ -z "$ARD_PORT" ]; then
  warn "아두이노가 연결되어 있지 않아 건너뜀 (연결 후 다시 실행하면 업로드됩니다)"
else
  if ! command -v arduino-cli >/dev/null; then
    mkdir -p "$HOME/.local/bin"
    curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh \
      | BINDIR="$HOME/.local/bin" sh >/dev/null 2>&1 || true
  fi
  CLI="$(command -v arduino-cli || true)"
  LOG="$HOME/door_upload.log"
  : > "$LOG"
  if [ -z "$CLI" ]; then
    warn "arduino-cli 설치 실패 - 아두이노 업로드 건너뜀"
  elif "$CLI" core update-index >>"$LOG" 2>&1 \
    && "$CLI" core install arduino:avr >>"$LOG" 2>&1 \
    && "$CLI" lib update-index >>"$LOG" 2>&1 \
    && "$CLI" lib install Servo >>"$LOG" 2>&1; then
    ok "arduino-cli + Uno 보드 지원 + Servo 라이브러리"
    # 포트 고르기: 직접 지정 > arduino-cli 가 Uno 로 알아본 포트 > 첫 번째 USB 시리얼
    if [ -n "${ARDUINO_PORT:-}" ]; then
      ARD_PORT="$ARDUINO_PORT"; ok "지정한 포트 사용: $ARD_PORT"
    else
      UNO_PORT="$("$CLI" board list 2>/dev/null | awk '/arduino:avr:uno/ {print $1; exit}')"
      if [ -n "$UNO_PORT" ]; then
        ARD_PORT="$UNO_PORT"; ok "Uno 를 찾았습니다: $ARD_PORT"
      else
        N_PORTS="$(ls /dev/ttyACM* /dev/ttyUSB* 2>/dev/null | wc -l)"
        if [ "$N_PORTS" -gt 1 ]; then
          warn "USB 시리얼 장치가 ${N_PORTS}개라 $ARD_PORT 를 사용합니다 (다르면 ARDUINO_PORT=/dev/... 로 지정)"
        else
          ok "포트: $ARD_PORT (호환 보드)"
        fi
      fi
    fi
    # 방금 추가한 dialout 권한은 재로그인 전이라 sg 로 적용해서 업로드
    if sg dialout -c "'$CLI' compile --upload -b '$BOARD' -p '$ARD_PORT' '$SKETCH_DIR'" >>"$LOG" 2>&1; then
      ok "업로드 완료 ($ARD_PORT)"
    else
      warn "업로드 실패 - 자세한 내용: cat $LOG"
    fi
  else
    warn "보드/라이브러리 설치 실패 - 자세한 내용: cat $LOG"
  fi
fi

# ─── 6. 자동 실행 서비스 ────────────────────────────────────────────
say "6/6 부팅 시 자동 실행 등록"
if [ -n "${DOOR_TOKEN:-}" ]; then
  echo "DOOR_TOKEN=$DOOR_TOKEN" > "$APP_DIR/door.env"; chmod 600 "$APP_DIR/door.env"
  ok "접속 비밀번호 저장"
elif [ -f "$APP_DIR/door.env" ]; then
  ok "기존 접속 비밀번호 유지"
else
  warn "접속 비밀번호 없음 (설정: DOOR_TOKEN=비밀번호 bash door_setup.sh)"
fi

sudo tee /etc/systemd/system/door.service >/dev/null <<EOF
[Unit]
Description=Remote door lock web server
After=network-online.target tailscaled.service
Wants=network-online.target tailscaled.service

[Service]
User=$USER_NAME
SupplementaryGroups=dialout video
WorkingDirectory=$APP_DIR
EnvironmentFile=-$APP_DIR/door.env
ExecStart=/usr/bin/python3 $APP_DIR/app.py --host tailscale --http-port $HTTP_PORT
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable door >/dev/null 2>&1
sudo systemctl restart door
ok "door 서비스 등록 + 시작"

# ─── 확인 ───────────────────────────────────────────────────────────
say "동작 확인"
UP=0
for _ in $(seq 15); do
  if curl -fs "http://$TS_IP:$HTTP_PORT/api/auth" >/dev/null 2>&1; then UP=1; break; fi
  sleep 1
done
if [ "$UP" = "1" ]; then
  ok "웹 서버 응답 정상"
else
  warn "웹 서버가 아직 응답하지 않습니다 - 확인: journalctl -u door -n 30 --no-pager"
fi

printf '\n\033[1;32m설치 완료!\033[0m\n'
echo "   PC(같은 Tailscale 계정)에서 접속:  http://$TS_IP:$HTTP_PORT"
echo "   서버 상태:   systemctl status door --no-pager"
echo "   시리얼 로그: tail -f $APP_DIR/logs/serial.log"
if [ "$NEED_REBOOT" = "1" ]; then
  echo "   ※ 권한이 새로 추가되었습니다. 서버는 이미 동작하지만, 터미널에서 직접"
  echo "     아두이노 명령을 쓰려면 'sudo reboot' 한 번 해주세요."
fi
exit 0

__DOOR_PAYLOAD_BELOW__
