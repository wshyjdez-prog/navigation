#!/usr/bin/env bash
set -euo pipefail

# Collect Linux-native review screenshots; optionally record a short desktop
# demo. This script never edits sources or benchmark results.
build_dir="${1:-build}"
out_dir="${P1_LINUX_CAPTURE_DIR:-docs/verification/assignment4-member5}"
video_seconds="${P1_VIDEO_SECONDS:-0}"
video_size="${P1_VIDEO_SIZE:-1920x1080}"

mkdir -p "${out_dir}/app" "${out_dir}/business"

# Offscreen QPA allows screenshot capture on CI/SSH while the desktop session
# remains the preferred source for real Wayland/X11 evidence.
if [[ -z "${DISPLAY:-}" && -z "${WAYLAND_DISPLAY:-}" ]]; then
  export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
fi

echo "[1/4] Render application pages"
"${build_dir}/p1-navigation" --capture-dir "${out_dir}/app"

echo "[2/4] Render map, route and navigation views"
P1_BUSINESS_CAPTURE_DIR="${out_dir}/business" \
  ctest --test-dir "${build_dir}" -R '^business-workflow$' --output-on-failure

benchmark="${build_dir}/src/pal/linux/renderer/p1-renderer-benchmark"
if [[ -x "${benchmark}" ]]; then
  echo "[3/4] Measure renderer modes in separate processes"
  QT_QPA_PLATFORM=offscreen "${benchmark}" cached-base \
    > "${out_dir}/renderer-cached-base.json"
  QT_QPA_PLATFORM=offscreen "${benchmark}" immediate \
    > "${out_dir}/renderer-immediate.json"
else
  echo "[3/4] 未找到 benchmark；使用 -DP1_BUILD_RENDERER_BENCHMARK=ON 重新配置后可采集。"
fi

if [[ "${video_seconds}" == "0" ]]; then
  echo "截图完成。设置 P1_VIDEO_SECONDS=180 可同时录制演示视频。"
  exit 0
fi

if [[ -z "${DISPLAY:-}" || ! -x "$(command -v ffmpeg || true)" ]]; then
  echo "当前会话没有 DISPLAY/ffmpeg，跳过视频；Wayland 可使用桌面录屏工具。" >&2
  exit 0
fi

echo "[4/4] Record ${video_seconds}s from DISPLAY=${DISPLAY}"
"${build_dir}/p1-navigation" &
app_pid=$!
trap 'kill "${app_pid}" 2>/dev/null || true' EXIT
sleep 2
ffmpeg -hide_banner -loglevel warning -y \
  -f x11grab -framerate 30 -video_size "${video_size}" \
  -i "${DISPLAY}+0,0" -t "${video_seconds}" \
  -c:v libx264 -preset veryfast -crf 23 -pix_fmt yuv420p \
  "${out_dir}/navigation-demo.mp4"
kill "${app_pid}" 2>/dev/null || true
trap - EXIT
echo "视频已保存：${out_dir}/navigation-demo.mp4"
