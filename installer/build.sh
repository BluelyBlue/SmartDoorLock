#!/usr/bin/env bash
# door_setup.sh 만들기: 설치 스크립트 본문 + 프로젝트 파일(압축·base64)을 한 파일로 합침
# 코드를 고친 뒤 프로젝트 폴더에서 실행:  bash installer/build.sh
set -euo pipefail
cd "$(dirname "$0")/.."

OUT="door_setup.sh"
{
  cat installer/door_setup.head.sh
  tar czf - --exclude=__pycache__ --exclude=logs --exclude=venv --exclude=door.env \
      raspberrypi arduino | base64 -w 100
} > "$OUT"
chmod +x "$OUT"
echo "만들었습니다: $OUT ($(wc -c < "$OUT") bytes)"
