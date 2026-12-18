#!/usr/bin/env bash
# 1 号（第 4 次作业）：启动性能基准（NAVIT-20261218-1-startup-user-01）。
#
# 同一台统一 Ubuntu 24.04 虚拟机、同一 X 显示（Wayland 会话的 Xwayland，QT_QPA_PLATFORM=xcb），
# 用 window_ready（tools/bench/window_ready.c）从 fork 计到“本进程顶层窗口 IsViewable”，
# 再等 SETTLE_MS 读 VmRSS/VmHWM。热缓存：每个场景先预热 WARMUP 次，再顺序运行 RUNS 次。
# 另用 p1-navigation --startup-report（Wayland，进程内打点）记录窗口首帧、恢复地图首帧/完整的分段耗时。
#
# 环境变量：
#   P1_BIN        新版 p1-navigation（默认 build/p1-navigation）
#   BASELINE_BIN  修改前 p1-navigation（可选；fa29d9c 构建）
#   NAVIT_BIN     Navit 0.5.7（默认 /home/abt/navit/bin/navit；地图与上次位置来自 ~/.navit）
#   DATASET       恢复用的 P1 导入缓存（标准 OSM SQLite；与 Navit hubei.bin 同源 hubei-261109.osm.pbf）
#   CENTER        恢复中心 "lon,lat"（默认武汉 114.305,30.593）
#   OUT           输出目录（默认 docs/benchmarks/navit/NAVIT-20261218-1-startup-user-01/raw）
#   RUNS/WARMUP/SETTLE_MS
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
P1_BIN=${P1_BIN:-$ROOT/build/p1-navigation}
NAVIT_BIN=${NAVIT_BIN:-/home/abt/navit/bin/navit}
BASELINE_BIN=${BASELINE_BIN:-}
DATASET=${DATASET:-}
CENTER=${CENTER:-114.305000,30.593000}
OUT=${OUT:-$ROOT/docs/benchmarks/navit/NAVIT-20261218-1-startup-user-01/raw}
RUNS=${RUNS:-20}
WARMUP=${WARMUP:-3}
SETTLE_MS=${SETTLE_MS:-3000}
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$OUT"

gcc -O2 -Wall -Wextra -o "$WORK/window_ready" "$ROOT/tools/bench/window_ready.c" -lX11
CLI=$(dirname "$P1_BIN")/src/pal/linux/storage/p1-storage-cli
# 基准专用的用户数据目录（不读写真实用户偏好）：fresh = 空库；restore = 记住上次地图与中心。
mkdir -p "$WORK/fresh" "$WORK/restore"
if [[ -n "$DATASET" ]]; then
    "$CLI" --data-dir "$WORK/restore" prefs set app startup.lastDataset "$DATASET" >/dev/null
    "$CLI" --data-dir "$WORK/restore" prefs set app startup.lastCenter "$CENTER" >/dev/null
fi

external() {  # name storage-dir program args...
    local name=$1 storage=$2; shift 2
    : >"$OUT/$name.jsonl"
    for ((i = 0; i < WARMUP + RUNS; ++i)); do
        local line
        line=$(P1_STORAGE_DATA_DIR=$storage QT_QPA_PLATFORM=xcb "$WORK/window_ready" "$SETTLE_MS" 30000 -- "$@" 2>/dev/null | tail -1) || true
        ((i >= WARMUP)) && echo "$line" >>"$OUT/$name.jsonl"
    done
    echo "$name done"
}
internal() {  # name storage-dir args...
    local name=$1 storage=$2; shift 2
    : >"$OUT/$name.jsonl"
    for ((i = 0; i < WARMUP + RUNS; ++i)); do
        local line
        line=$(P1_STORAGE_DATA_DIR=$storage timeout 70 "$P1_BIN" --startup-report "$@" 2>/dev/null | tail -1) || true
        ((i >= WARMUP)) && echo "$line" >>"$OUT/$name.jsonl"
    done
    echo "$name done"
}

{
    echo "date: $(date -Is)"
    echo "kernel: $(uname -r)"; grep -m1 "model name" /proc/cpuinfo; echo "nproc: $(nproc)"; free -m | sed -n 2p
    echo "os: $(. /etc/os-release; echo "$PRETTY_NAME")"
    echo "session: ${XDG_SESSION_TYPE:-?} DISPLAY=${DISPLAY:-} WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-}"
    xrandr 2>/dev/null | grep '\*' | head -1 || true
    echo "p1: $P1_BIN sha256=$(sha256sum "$P1_BIN" | cut -d' ' -f1)"
    [[ -n "$BASELINE_BIN" ]] && echo "baseline: $BASELINE_BIN sha256=$(sha256sum "$BASELINE_BIN" | cut -d' ' -f1)"
    echo "navit: $NAVIT_BIN sha256=$(sha256sum "$NAVIT_BIN" | cut -d' ' -f1) version=$("$NAVIT_BIN" -v 2>&1 | grep -m1 -i navit || true)"
    [[ -n "$DATASET" ]] && echo "dataset: $DATASET bytes=$(stat -c %s "$DATASET")"
    echo "runs=$RUNS warmup=$WARMUP settle_ms=$SETTLE_MS"
} >"$OUT/environment.txt"

external navit-window "$WORK/fresh" "$NAVIT_BIN"
[[ -n "$BASELINE_BIN" ]] && external p1-baseline-window "$WORK/fresh" "$BASELINE_BIN"
external p1-window-norestore "$WORK/fresh" "$P1_BIN" --no-restore
[[ -n "$DATASET" ]] && external p1-window-restore "$WORK/restore" "$P1_BIN"
internal p1-internal-norestore "$WORK/fresh" --no-restore
[[ -n "$DATASET" ]] && internal p1-internal-restore "$WORK/restore"

python3 -I - "$OUT" <<'EOF'
import json, math, pathlib, statistics, sys
out = pathlib.Path(sys.argv[1])
def stats(values):
    v = sorted(x for x in values if x is not None and x >= 0)
    if not v: return "n=0"
    p95 = v[max(0, math.ceil(0.95 * len(v)) - 1)]
    return f"n={len(v)} median={statistics.median(v):.1f} p95={p95:.1f} min={v[0]:.1f} max={v[-1]:.1f}"
lines = []
for f in sorted(out.glob("*.jsonl")):
    rows = [json.loads(l) for l in f.read_text().splitlines() if l.strip().startswith("{")]
    lines.append(f"## {f.stem} (samples {len(rows)})")
    keys = ["windowMs", "rssKiB", "peakRssKiB"] if "window" in f.stem else \
           ["firstFrameMs", "windowConstructedMs", "qtReadyMs", "restoredMapFrameMs", "restoredMapCompleteMs", "peakRssKiB"]
    for k in keys:
        lines.append(f"  {k}: {stats([r.get(k) for r in rows])}")
    failures = [r for r in rows if r.get("windowMs", 0) < 0 or r.get("endedBy") in ("timeout", "restoreFailed")]
    lines.append(f"  failures: {len(failures)}")
(out / "summary.txt").write_text("\n".join(lines) + "\n")
print("\n".join(lines))
EOF
