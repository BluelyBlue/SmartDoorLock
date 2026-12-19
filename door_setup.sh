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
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
s8/nfwCT+OLoAEABAA==
