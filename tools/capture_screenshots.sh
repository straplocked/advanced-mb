#!/usr/bin/env bash
# Captures the documentation screenshots and GIFs in docs/images/overnight-*.
#
# Runs the real editor + processor (tests/DocShotHost.cpp, target
# AdvancedMBDocShotHost) on a private Xvfb display, feeds it a synthetic
# drum loop over pink noise, drives the mouse with xdotool and grabs the
# screen with ImageMagick `import` (stills) and ffmpeg x11grab (GIFs).
#
# Usage: tools/capture_screenshots.sh [build-dir] [out-dir]
# Needs: a build with -DADVANCED_MB_BUILD_TESTS=ON (then
#        `cmake --build <build-dir> --target AdvancedMBDocShotHost`),
#        Xvfb, xdotool, ImageMagick and ffmpeg.
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build}"
out="${2:-docs/images}"
host="$build/tests/AdvancedMBDocShotHost"
[ -x "$host" ] || { echo "missing $host (build target AdvancedMBDocShotHost)"; exit 1; }
mkdir -p "$out"
work="$(mktemp -d)"
W=1100 H=660

disp=:$((90 + RANDOM % 100))
Xvfb "$disp" -screen 0 ${W}x${H}x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$!
export DISPLAY=$disp

export DOC_SHOT_APPLY="$work/apply.scene" DOC_SHOT_QUIT="$work/quit" DOC_SHOT_SECONDS=300
host_pid=
cleanup() { touch "$work/quit"; sleep 0.5; kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"; }
trap cleanup EXIT
sleep 1

park() { xdotool mousemove $((W - 1)) 30; }   # keep hover previews out of the shots
apply() { cat > "$work/apply.tmp"; mv "$work/apply.tmp" "$DOC_SHOT_APPLY"; sleep 0.6; }
shot() { sleep "${2:-1.5}"; import -window root "$out/$1.png"; echo "  $out/$1.png"; }
# record <name> <seconds> : start a screen grab in the background; finish with endrec
record() {
    rec_name=$1
    ffmpeg -loglevel error -y -f x11grab -framerate 10 -video_size ${W}x${H} -t "$2" -i "$disp" \
        -c:v libx264rgb -crf 0 -preset ultrafast "$work/$1.mkv" &
    rec_pid=$!
    sleep 0.3
}
endrec() {
    wait $rec_pid
    ffmpeg -loglevel error -y -i "$work/$rec_name.mkv" \
        -vf "fps=10,scale=760:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96:stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle" \
        "$out/$rec_name.gif"
    echo "  $out/$rec_name.gif ($(du -h "$out/$rec_name.gif" | cut -f1))"
}
# drag x0 y0 x1 y1 steps : smooth press-move-release
drag() {
    xdotool mousemove "$1" "$2"; sleep 0.3; xdotool mousedown 1
    for i in $(seq 1 "$5"); do
        xdotool mousemove $(( $1 + ($3 - $1) * i / $5 )) $(( $2 + ($4 - $2) * i / $5 )); sleep 0.04
    done
    sleep 0.2; xdotool mouseup 1
}

# Analyzer on (Pre+Post); bands are added with the mouse below
echo "analyzer_mode=3" > "$work/base.scene"
park
"$host" "$work/base.scene" >"$work/host.log" 2>&1 &
host_pid=$!
sleep 5

echo "capturing:"
# Click empty space to add a band; drag a dashed band edge to move a crossover
record overnight-mb-add-band 8
sleep 0.4
for x in 120 360 880; do xdotool mousemove $x 450 click 1; sleep 0.6; done
xdotool mousemove 821 476 click 1; park; sleep 0.4   # close the band panel (X)
drag 463 420 600 420 30          # band 2's upper edge up to ~1.5 kHz
sleep 0.3
drag 600 420 500 420 25          # and back down to ~600 Hz
sleep 0.3
xdotool mousemove 650 450 click 1; sleep 0.6   # fourth band in the gap
xdotool mousemove 821 476 click 1; park
endrec

# Compress the four bands (expand the top one) so gain reduction shows
apply <<'S'
band0_threshold=-34
band0_ratio=4
band0_range=-9
band1_threshold=-32
band1_ratio=3
band1_range=-6
band2_threshold=-30
band2_ratio=2.5
band2_range=-5
band3_threshold=-38
band3_ratio=3
band3_range=-8
S
park
shot overnight-mb-bands 3

xdotool mousemove 120 334 click 1; park       # select band 1 (control dot): threshold / range panel
shot overnight-mb-band-range 2
echo "done"
