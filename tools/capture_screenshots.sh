#!/usr/bin/env bash
# Captures the documentation screenshots and GIFs in docs/images.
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

# The graph is 1034 px wide from x = 0, for 20 Hz to 20 kHz on a log scale
cat > "$work/base.scene" <<'S'
analyzer_mode=3
S
park
"$host" "$work/base.scene" >"$work/host.log" 2>&1 &
host_pid=$!
sleep 4

# layout: three bands, two of them sharing an edge
layout() { cat <<'S'
band0_lo_freq=20
band0_hi_freq=150
band0_used=1
band0_threshold=-34
band0_ratio=4
band0_range=-9
band1_lo_freq=150
band1_hi_freq=900
band1_used=1
band1_threshold=-32
band1_ratio=3
band1_range=-6
band1_output_gain=0
band2_lo_freq=3000
band2_hi_freq=9000
band2_used=1
band2_threshold=-40
band2_ratio=3
band2_range=-8
band2_output_gain=0
S
}

echo "capturing:"
# Click empty places for bands, then drag an edge
record overnight-mb-add-band 7
sleep 0.4
for x in 120 420 880; do xdotool mousemove $x 250; sleep 0.4; xdotool click 1; sleep 0.6; done
xdotool key Escape; sleep 0.4
drag 527 180 600 180 20
drag 600 180 560 180 12
endrec

layout | apply
park
shot overnight-mb-bands 2
xdotool mousemove 60 300 click 1; park       # select band 1
shot overnight-mb-band-range 1.5
xdotool key Escape; sleep 0.4

# Hover the shared edge, put a band there, undo, take the two bands apart
record mb-split 6
xdotool mousemove 301 200; sleep 0.6; xdotool mousemove 283 86; sleep 0.7; xdotool click 1; sleep 1.3
xdotool key ctrl+z; sleep 0.8
xdotool mousemove 301 200; sleep 0.4; xdotool mousemove 301 86; sleep 0.5; xdotool click 1; sleep 0.6; park
endrec
xdotool key ctrl+z; sleep 0.4

# Select two bands with a drag, then move both
record mb-select 7
sleep 0.3
drag 640 420 1000 200 15                     # band 3
xdotool keydown ctrl; xdotool mousemove 380 170; sleep 0.2; xdotool click 1; xdotool keyup ctrl; sleep 0.7
drag 832 334 832 280 15
sleep 0.4
drag 832 280 870 280 15
sleep 0.5
endrec
park
shot mb-several-bands 0.5
xdotool key Escape; sleep 0.4

# Mid/side balance, only one of the two, free trigger range, slopes
layout | apply
apply <<'S'
band2_ms_balance=6
band2_stereo_link=100
band2_ms_focus=60
band2_sc_mode=1
band2_sc_freq_lo=4500
band2_sc_freq_hi=12000
band2_lo_slope=1
band2_hi_slope=5
band2_adaptive=1
S
xdotool mousemove 780 250 click 1; sleep 0.3
xdotool mousemove 914 180
shot mb-band-panel 1

# On a display and with a setting of its own
layout > "$work/three.scene"
libs/pfs-core/tools/capture_text_size.sh "$host" "$work/three.scene" "$out/text-size.png" $W $H 1000 18

echo "done"
