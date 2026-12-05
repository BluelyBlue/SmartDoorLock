#!/usr/bin/env bash
# 라즈베리파이 원클릭 설정: Tailscale 설치/로그인 + 파이썬 환경 + 부팅 시 자동 실행
# 사용법:  cd raspberrypi && bash setup_pi.sh
set -e

DIR="$(cd "$(dirname "$0")" && pwd)"
USER_NAME="$(whoami)"
PORT=5000

echo "== 1/4 Tailscale 설치 =="
if ! command -v tailscale >/dev/null 2>&1; then
  curl -fsSL https://tailscale.com/install.sh | sh
else
  echo "이미 설치됨: $(tailscale version | head -1)"
fi

echo "== 2/4 Tailscale 로그인 =="
if ! tailscale ip -4 >/dev/null 2>&1; then
  echo "아래에 나오는 링크를 PC 브라우저에서 열어 로그인하세요 (PC와 같은 계정)."
  sudo tailscale up
fi
sudo tailscale set --operator="$USER_NAME" 2>/dev/null || true
TS_IP="$(tailscale ip -4 | head -1)"
echo "Tailscale IP: $TS_IP"

echo "== 3/4 파이썬 환경 =="
sudo apt-get install -y python3-venv python3-picamera2 >/dev/null
# picamera2 는 apt 로만 설치되므로 venv 에서 시스템 패키지를 볼 수 있게 생성
python3 -m venv --system-site-packages "$DIR/venv"
"$DIR/venv/bin/pip" install -q -r "$DIR/requirements.txt"
sudo usermod -aG dialout "$USER_NAME"

if [ ! -f "$DIR/door.env" ]; then
  read -rsp "접속 비밀번호(DOOR_TOKEN, 비우면 없음): " TOKEN; echo
  echo "DOOR_TOKEN=$TOKEN" > "$DIR/door.env"
  chmod 600 "$DIR/door.env"
fi

echo
echo "접속 방식을 고르세요:"
echo "  1) http://<tailscale IP>:$PORT        (간단, 기본)"
echo "  2) https://<기기이름>.<tailnet>.ts.net  (tailscale serve, HTTPS + 접속자 계정 로그)"
read -rp "선택 [1]: " MODE
if [ "$MODE" = "2" ]; then
  HOST=127.0.0.1
else
  HOST=tailscale
fi

echo "== 4/4 자동 실행 서비스 등록 =="
sudo tee /etc/systemd/system/door.service >/dev/null <<EOF
[Unit]
Description=Remote door lock web server
After=network-online.target tailscaled.service
Wants=network-online.target tailscaled.service

[Service]
User=$USER_NAME
WorkingDirectory=$DIR
EnvironmentFile=$DIR/door.env
ExecStartPre=/bin/sh -c 'for i in \$(seq 30); do tailscale ip -4 >/dev/null 2>&1 && exit 0; sleep 1; done; exit 0'
ExecStart=$DIR/venv/bin/python app.py --host $HOST --http-port $PORT
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable --now door.service
sudo systemctl restart door.service

if [ "$MODE" = "2" ]; then
  sudo tailscale serve --bg "$PORT"
  echo
  tailscale serve status
fi

echo
echo "완료! PC(같은 Tailscale 계정)에서 접속:"
if [ "$MODE" = "2" ]; then
  echo "  위 serve status 에 나온 https://...ts.net 주소"
else
  echo "  http://$TS_IP:$PORT"
  echo "  http://$(hostname):$PORT   (MagicDNS 켜져 있으면)"
fi
echo "상태 확인: systemctl status door   /  로그: journalctl -u door -f"
echo "※ dialout 그룹이 방금 추가됐다면 'sudo reboot' 한 번 해주세요."
