#!/bin/sh
# The Phase 1 regression gate on macOS and Linux: the POSIX twin of gate.ps1.
#
#   gate.sh record                                  record regression/demos/gate.dm_68 (once)
#   gate.sh capture LABEL [--profile P] [--set CVAR VALUE]... [--exe EXE]
#                                                   replay it with timedemo, hash every frame
#   gate.sh compare A B [--perceptual]              diff two captures
#   gate.sh menu LABEL [--set CVAR VALUE]... [--exe EXE]
#                                                   capture the main menu and the console
#                                                   (no demo; for --perceptual across backends)
#   gate.sh scene LABEL --scene NAME [--assets DIR] [--set CVAR VALUE]... [--exe EXE]
#                                                   run regression/scenes/NAME.cfg on a local
#                                                   server and capture what it marks
#
# Same autoexec, pinned state, profiles, demo and capture layout as gate.ps1
# (see README.md), so captures from either script compare with either script.
#
# --exe picks the executable in the build directory: ioquake3 (default, the
# SDL client) or ioquake3-eacp (renderergl2 linked in on eacp). On macOS
# NAME.app/Contents/MacOS/NAME is used when the bundle exists.
#
# Every engine run gets a fresh, throwaway fs_homepath under the captures
# root. A run refuses to start if fs_homepath would resolve into the real
# Quake 3 profile (~/.q3a, ~/Library/Application Support) or ~/Documents.
#
# --perceptual needs python3 (standard library only; run with -I).
#
# Environment overrides:
#   QEACP_BUILD       build output dir   (default <repo>/build/Release)
#   QEACP_DEMO_DATA   demo data dir      (default ~/Data/q3demo, see fetch_demo_data.sh)
#   QEACP_CAPTURES    captures root      (default ~/Data/QuakeEACP-captures)
#   GATE_TIMEOUT      seconds per engine run (default 300)
#   GATE_WRAP         command prefix for the engine (e.g. a debugger), optional

set -eu

RegressionDir=$(cd "$(dirname "$0")" && pwd -P)
RepoDir=$(dirname "$RegressionDir")
Build=${QEACP_BUILD:-$RepoDir/build/Release}
DataDir=${QEACP_DEMO_DATA:-$HOME/Data/q3demo}
CapRoot=${QEACP_CAPTURES:-$HOME/Data/QuakeEACP-captures}
Timeout=${GATE_TIMEOUT:-300}
Box=$(hostname -s 2>/dev/null || hostname)
Box=$(printf '%s' "$Box" | tr '[:upper:]' '[:lower:]')
DemoFile=$RegressionDir/demos/gate.dm_68
ExeName=ioquake3

# ioquake3-eacp's game data setup (code/eacp/GameData.h) never asks here: the
# runs set com_basegame, which already turns it off, and this makes sure.
export QEACP_DATA_SETUP=0

die() { echo "gate.sh: $*" >&2; exit 2; }

usage() {
	cat >&2 <<'EOF'
usage:
  gate.sh record
  gate.sh capture LABEL [--profile default|showcase|vanilla] [--set CVAR VALUE]... [--exe EXE]
  gate.sh compare A B [--perceptual]
  gate.sh menu LABEL [--set CVAR VALUE]... [--exe ioquake3|ioquake3-eacp]
  gate.sh scene LABEL --scene NAME [--assets DIR] [--set CVAR VALUE]... [--exe EXE]
EOF
	exit 2
}

# The state every capture runs with. Changing any of it changes every hash:
# recapture both sides of a comparison after editing this list.
pinned_state() {
	cat <<'EOF'
set com_maxfps 0
set r_swapInterval 0
set r_mode -1
set r_customwidth 640
set r_customheight 480
set r_fullscreen 0
set r_noborder 0
set s_initsound 0
set r_drawSunRays 0
set r_flares 0
set in_mouse 0
set net_enabled 0
set con_notifytime 0
set cg_lagometer 0
set cg_drawFPS 0
set r_gateCaptureEvery 30
set timedemo 1
set nextdemo quit
EOF
}

profile_state() {
	case $1 in
		default) echo 'set cl_renderer opengl2' ;;
		showcase) printf '%s\n' 'set cl_renderer opengl2' 'set r_forceSun 1' 'set r_ssao 1' \
			'set r_cubeMapping 1' 'set r_genNormalMaps 1' 'set r_parallaxMapping 1' ;;
		vanilla) echo 'set cl_renderer opengl1' ;;
		*) die "unknown profile '$1' (default, showcase, vanilla)" ;;
	esac
}

# --- helpers ----------------------------------------------------------------

sha256() {
	if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
	else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

mtime() {
	if stat -c %Y "$1" >/dev/null 2>&1; then t=$(stat -c %Y "$1"); else t=$(stat -f %m "$1"); fi
	date -u -r "$t" +%Y-%m-%dT%H:%M:%S 2>/dev/null || date -u -d "@$t" +%Y-%m-%dT%H:%M:%S
}

# the canonical absolute form of a path that may not exist yet
canon() {
	p=$1; rest=
	case $p in /*) ;; *) p=$(pwd -P)/$p ;; esac
	while [ ! -d "$p" ]; do
		rest=/$(basename "$p")$rest
		p=$(dirname "$p")
	done
	printf '%s%s\n' "$(cd "$p" && pwd -P)" "$rest"
}

assert_safe_home() {
	full=$(canon "$1")/
	for f in "$HOME/.q3a" "$HOME/Library/Application Support/Quake3" "$HOME/Library/Application Support" \
		"$HOME/Documents" "${XDG_DATA_HOME:-$HOME/.local/share}"; do
		ff=$(canon "$f")/
		case $full in "$ff"*) die "refusing to run: fs_homepath $1 is inside $f (your real profile). Set QEACP_CAPTURES elsewhere." ;; esac
	done
}

check_label() {
	case $1 in
		''|*[!A-Za-z0-9._-]*) die "label '$1' must be [A-Za-z0-9._-]" ;;
	esac
}

resolve_exe() {
	if [ -x "$Build/$ExeName.app/Contents/MacOS/$ExeName" ]; then Exe=$Build/$ExeName.app/Contents/MacOS/$ExeName
	else Exe=$Build/$ExeName; fi
}

# the build's renderer module next to the exe, if it has one (the eacp exe
# links renderergl2 in)
renderer_module() {
	dir=$(dirname "$Exe")
	for f in "$dir/$1.dylib" "$dir/$1.so" "$Build/$1.dylib" "$Build/$1.so"; do
		[ -f "$f" ] && { echo "$f"; return; }
	done
	echo ''
}

new_game_home() {
	work=$CapRoot/_work
	h=$work/$1-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')
	assert_safe_home "$h"
	mkdir -p "$h/demoq3/vm" "$h/demoq3/demos"
	# the build's QVMs, not the 1.11 ones inside the demo pak (UI version 3, unusable)
	cp "$Build"/baseq3/vm/*.qvm "$h/demoq3/vm/"
	GameHome=$h
}

remove_game_home() {
	case $(canon "$1")/ in
		"$(canon "$CapRoot/_work")"/*) rm -rf "$1" ;;
	esac
}

# keep the display awake while the engine runs
keep_awake() {
	if command -v caffeinate >/dev/null 2>&1; then
		caffeinate -dimsu -w "$1" >/dev/null 2>&1 &
	elif command -v systemd-inhibit >/dev/null 2>&1; then
		systemd-inhibit --what=idle:sleep --who=gate.sh --why='gate capture' \
			sh -c "while kill -0 $1 2>/dev/null; do sleep 1; done" >/dev/null 2>&1 &
	fi
}

# invoke_engine HOME AUTOEXEC_FILE OUTDIR [extra args...]; sets EngineExit, EngineSeconds
invoke_engine() {
	h=$1; ae=$2; out=$3; shift 3
	[ -x "$Exe" ] || die "no $Exe - set QEACP_BUILD to the build output directory or pick --exe"
	[ -f "$DataDir/demoq3/pak0.pk3" ] || die "no demo data in $DataDir - run regression/fetch_demo_data.sh first"
	# autoexec.cfg runs before the renderer starts, so r_mode and friends
	# apply to the first window
	cp "$ae" "$h/demoq3/autoexec.cfg"
	to=
	command -v timeout >/dev/null 2>&1 && to="timeout -s KILL $Timeout"
	start=$(date +%s)
	set +e
	(
		cd "$(dirname "$Exe")"
		# shellcheck disable=SC2086
		exec $to ${GATE_WRAP:-} "$Exe" \
			+set fs_basepath "$DataDir" +set fs_homepath "$h" +set com_basegame demoq3 \
			+set fs_game "" +set fs_steampath "" +set fs_gogpath "" +set fs_microsoftstorepath "" \
			+set com_hunkmegs 256 +set logfile 2 "$@"
	) > "$out/stdout.log" 2>&1 &
	pid=$!
	keep_awake "$pid"
	wait "$pid"
	EngineExit=$?
	set -e
	EngineSeconds=$(( $(date +%s) - start ))
	[ "$EngineExit" -ne 137 ] || echo "gate.sh: engine killed after ${Timeout}s (log: $h/demoq3/qconsole.log)" >&2
}

# --- subcommands ------------------------------------------------------------

do_record() {
	resolve_exe
	new_game_home record
	h=$GameHome
	cp "$RegressionDir/record.cfg" "$h/demoq3/"
	ae=$h/autoexec.in
	printf '%s\n' 'set cl_renderer opengl2' 'set r_mode -1' 'set r_customwidth 640' 'set r_customheight 480' \
		'set r_fullscreen 0' 'set s_initsound 0' 'set in_mouse 0' > "$ae"
	logDir=$CapRoot/$Box/_record
	mkdir -p "$logDir"
	# protocol 68 (Q3 1.32 / ioq3 legacy) gives a .dm_68 rather than ioq3's .dm_71
	invoke_engine "$h" "$ae" "$logDir" +set com_protocol 68 +exec record.cfg
	rec=$(ls "$h"/demoq3/demos/gate.dm_* 2>/dev/null | head -1 || true)
	[ -n "$rec" ] && [ -s "$rec" ] || die "no demo was recorded, see $logDir/stdout.log"
	[ "$(basename "$rec")" = gate.dm_68 ] || echo "warning: recorded $(basename "$rec"), not gate.dm_68" >&2
	mkdir -p "$(dirname "$DemoFile")"
	cp "$rec" "$(dirname "$DemoFile")/"
	cp "$h/demoq3/qconsole.log" "$logDir/record.log" 2>/dev/null || true
	echo "recorded $(basename "$rec") ($(wc -c < "$rec" | tr -d ' ') bytes) in ${EngineSeconds}s; log in $logDir"
}

write_meta() {
	# write_meta OUT AUTOEXEC_FILE key=value...
	m=$1/meta.txt; ae=$2; shift 2
	{
		for kv in "$@"; do echo "$kv"; done
		echo 'autoexec:'
		sed 's/^/  /' "$ae"
	} > "$m"
}

do_capture() {
	label=$1; prof=$2
	check_label "$label"
	[ -f "$DemoFile" ] || die "no $DemoFile - run 'gate.sh record' first"
	resolve_exe
	out=$CapRoot/$Box/$label
	rm -rf "$out"; mkdir -p "$out"
	new_game_home "capture-$label"
	h=$GameHome
	cp "$DemoFile" "$h/demoq3/demos/gate.dm_68"
	ae=$h/autoexec.in
	{ pinned_state; profile_state "$prof"; cat "$SetsFile"; echo "set r_gateCapture \"$out\""; } > "$ae"
	invoke_engine "$h" "$ae" "$out" +demo gate
	cp "$h/demoq3/qconsole.log" "$out/capture.log" 2>/dev/null || true
	[ -f "$out/hashes.txt" ] || die "no hashes.txt was written, see $out/capture.log and $out/stdout.log"
	frames=$(wc -l < "$out/hashes.txt" | tr -d ' ')
	td=$(grep -E '^[0-9]+ frames .* fps' "$out/capture.log" 2>/dev/null | tail -1 || true)
	if [ "$prof" = vanilla ]; then rm=renderer_opengl1; else rm=renderer_opengl2; fi
	rf=$(renderer_module "$rm")
	if [ -n "$rf" ]; then rline="renderer=$(basename "$rf") sha256=$(sha256 "$rf")"
	else rline="renderer=linked into $(basename "$Exe")"; fi
	write_meta "$out" "$ae" "label=$label" "profile=$prof" "box=$Box" "date=$(date +%Y-%m-%dT%H:%M:%S)" \
		"exe=$Exe $(mtime "$Exe") sha256=$(sha256 "$Exe")" "$rline" "demo_sha256=$(sha256 "$DemoFile")" \
		"frames=$frames" "seconds=$EngineSeconds" "exit=$EngineExit" "timedemo=$td"
	echo "captured $frames frames ($prof) in ${EngineSeconds}s, exit $EngineExit -> $out"
	[ -z "$td" ] || echo "  timedemo: $td"
}

do_menu() {
	label=$1
	check_label "$label"
	resolve_exe
	out=$CapRoot/$Box/$label
	rm -rf "$out"; mkdir -p "$out/menu" "$out/console"
	new_game_home "menu-$label"
	h=$GameHome
	# a well-formed (unchecksummed) CD key, so q3_ui opens the main menu
	# rather than its CD key screen
	for g in baseq3 demoq3; do mkdir -p "$h/$g"; printf 2222222222222222 > "$h/$g/q3key"; done
	case $(basename "$Exe") in *eacp*) maxfps=0 ;; *) maxfps=60 ;; esac
	ae=$h/autoexec.in
	{
		printf '%s\n' 'set r_mode -1' 'set r_customwidth 640' 'set r_customheight 480' 'set r_fullscreen 0' \
			'set r_noborder 0' 'set s_initsound 0' 'set in_mouse 0' 'set net_enabled 0' 'set com_introplayed 1' \
			'set cl_renderer opengl2' 'set r_gateCaptureEvery 1' 'set r_ignorehwgamma 1' \
			"set com_maxfps $maxfps" 'set r_swapInterval 0'
		cat "$SetsFile"
		printf '%s\n' 'wait 300' "set r_gateCapture \"$out/menu\"" 'set r_gateCaptureAll 1' 'wait 10' \
			'set r_gateCaptureAll 0' 'toggleconsole' 'wait 120' "set r_gateCapture \"$out/console\"" \
			'set r_gateCaptureAll 1' 'wait 10' 'set r_gateCaptureAll 0' 'set r_gateCapture ""' 'wait 2' 'quit'
	} > "$ae"
	invoke_engine "$h" "$ae" "$out"
	cp "$h/demoq3/qconsole.log" "$out/capture.log" 2>/dev/null || true
	frames=0
	for d in "$out/menu" "$out/console"; do
		[ -f "$d/hashes.txt" ] || die "no $d/hashes.txt was written, see $out/capture.log"
		frames=$(( frames + $(wc -l < "$d/hashes.txt") ))
	done
	write_meta "$out" "$ae" "label=$label" 'mode=menu' "box=$Box" "date=$(date +%Y-%m-%dT%H:%M:%S)" \
		"exe=$Exe $(mtime "$Exe") sha256=$(sha256 "$Exe")" "frames=$frames" "seconds=$EngineSeconds" "exit=$EngineExit"
	echo "captured $frames menu/console frames with $(basename "$Exe") in ${EngineSeconds}s, exit $EngineExit -> $out/menu, $out/console"
}

# A targeted scene (5c), gate.ps1's Invoke-Scene: regression/scenes/NAME.cfg
# run on a local server (devmap, so setviewpos, testgun and fixedtime work),
# its frames captured where the cfg says. @CAPTURE@ in the cfg is the capture
# directory; --assets copies a directory's files into the throwaway home's
# demoq3 (test models that are not ours to commit).
do_scene() {
	label=$1; scene=$2; assets=$3
	check_label "$label"
	sceneFile=$RegressionDir/scenes/$scene.cfg
	[ -f "$sceneFile" ] || die "no scene $sceneFile"
	resolve_exe
	out=$CapRoot/$Box/$label
	rm -rf "$out"; mkdir -p "$out"
	new_game_home "scene-$label"
	h=$GameHome
	if [ -n "$assets" ]; then
		[ -d "$assets" ] || die "no assets directory $assets"
		cp -R "$assets"/. "$h/demoq3/"
	fi
	for g in baseq3 demoq3; do mkdir -p "$h/$g"; printf 2222222222222222 > "$h/$g/q3key"; done
	case $(basename "$Exe") in *eacp*) maxfps=0 ;; *) maxfps=60 ;; esac
	# comments and blank lines dropped, @CAPTURE@ replaced (sed's | is safe:
	# labels and the captures root have no |)
	grep -v -E '^[[:space:]]*(//|$)' "$sceneFile" | tr -d '\r' | sed "s|@CAPTURE@|$out|g" > "$h/demoq3/scene.cfg"
	ae=$h/autoexec.in
	{
		printf '%s\n' 'set r_mode -1' 'set r_customwidth 640' 'set r_customheight 480' 'set r_fullscreen 0' \
			'set r_noborder 0' 'set s_initsound 0' 'set in_mouse 0' 'set com_introplayed 1' \
			'set cl_renderer opengl2' 'set sv_pure 0' 'set bot_enable 0' 'set r_gateCaptureEvery 1' \
			'set r_drawSunRays 0' 'set r_flares 0' 'set con_notifytime 0' 'set cg_drawFPS 0' \
			'set cg_lagometer 0' "set com_maxfps $maxfps" 'set r_swapInterval 0'
		cat "$SetsFile"
	} > "$ae"
	# the scene runs once the engine is up (a map started from the autoexec,
	# mid-initialisation, does not start), as record.cfg does
	invoke_engine "$h" "$ae" "$out" +exec scene.cfg
	cp "$h/demoq3/qconsole.log" "$out/capture.log" 2>/dev/null || true
	[ -f "$out/hashes.txt" ] || die "no hashes.txt was written (exit $EngineExit), see $out/capture.log"
	frames=$(wc -l < "$out/hashes.txt" | tr -d ' ')
	write_meta "$out" "$ae" "label=$label" "mode=scene $scene" "box=$Box" "date=$(date +%Y-%m-%dT%H:%M:%S)" \
		"exe=$Exe $(mtime "$Exe") sha256=$(sha256 "$Exe")" "assets=$assets" "frames=$frames" \
		"seconds=$EngineSeconds" "exit=$EngineExit"
	{ echo 'scene:'; sed 's/^/  /' "$h/demoq3/scene.cfg"; } >> "$out/meta.txt"
	echo "captured $frames frames of scene $scene with $(basename "$Exe") in ${EngineSeconds}s, exit $EngineExit -> $out"
}

resolve_capture() {
	if [ -f "$1/hashes.txt" ]; then (cd "$1" && pwd -P); return; fi
	[ -f "$CapRoot/$Box/$1/hashes.txt" ] || die "no capture '$1' (looked for $CapRoot/$Box/$1/hashes.txt)"
	echo "$CapRoot/$Box/$1"
}

do_compare() {
	da=$(resolve_capture "$1"); db=$(resolve_capture "$2")
	# hashes.txt from Windows has CRLF line ends
	na=$(tr -d '\r' < "$da/hashes.txt" | grep -c , || true)
	nb=$(tr -d '\r' < "$db/hashes.txt" | grep -c , || true)
	res=$(tr -d '\r' < "$da/hashes.txt" | awk -F, -v B="$db/hashes.txt" '
		BEGIN { while ((getline l < B) > 0) { sub(/\r$/, "", l); split(l, p, ","); if (p[2] != "") hb[p[1] + 0] = p[2] } }
		NF == 2 { f = $1 + 0; if (f in hb) { c++; if (hb[f] != $2) { m++; if (m <= 8) first = first (m > 1 ? ", " : "") f } } }
		END { printf "%d %d %s\n", c, m, first }')
	common=${res%% *}; rest=${res#* }; moved=${rest%% *}; first=${rest#* }
	same=$(( common - moved ))
	echo "$1: $na frames, $2: $nb frames"
	[ "$na" -eq "$nb" ] || echo '  frame counts differ: the replay itself is not deterministic, or the demo changed'
	awk -v s="$same" -v m="$moved" -v c="$common" 'BEGIN { printf "matching %d / differing %d of %d common frames (%.2f%% identical)\n", s, m, c, c ? 100 * s / c : 0 }'
	[ "$moved" -eq 0 ] || echo "  first differing frames: $first"

	if [ "$Perceptual" = 1 ]; then
		command -v python3 >/dev/null 2>&1 || die '--perceptual needs python3'
		python3 -I - "$da" "$db" <<'PYEOF'
import operator, os, struct, sys, zlib

def read_png(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError(path + ': not a PNG')
    pos, idat, w = 8, [], None
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, ctype, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if depth != 8 or ctype not in (2, 6) or interlace:
                raise ValueError(path + ': only 8-bit RGB/RGBA, non-interlaced')
            bpp = 3 if ctype == 2 else 4
        elif kind == b'IDAT':
            idat.append(body)
        elif kind == b'IEND':
            break
        pos += 12 + n
    raw = zlib.decompress(b''.join(idat))
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    for y in range(h):
        o = y * (stride + 1)
        ft, line = raw[o], bytearray(raw[o + 1:o + 1 + stride])
        if ft == 1:
            for i in range(bpp, stride): line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride): line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]; c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        prev = line
        if bpp == 4:
            del line[3::4]
        rows.append(bytes(line))
    return w, h, rows

def diff(ra, rb):
    total, mx, pixels = 0, 0, 0
    for a, b in zip(ra, rb):
        if a == b:
            continue
        d = list(map(abs, map(operator.sub, a, b)))
        total += sum(d)
        m = max(d)
        if m > mx: mx = m
        pixels += sum(map(any, zip(d[0::3], d[1::3], d[2::3])))
    return mx, total, pixels

da, db = sys.argv[1], sys.argv[2]
rows = []
for name in sorted(os.listdir(da)):
    if not (name.startswith('frame') and name.endswith('.png')):
        continue
    other = os.path.join(db, name)
    if not os.path.exists(other):
        continue
    wa, ha, pa = read_png(os.path.join(da, name))
    wb, hb, pb = read_png(other)
    frame = name[:-4]
    if (wa, ha) != (wb, hb):
        rows.append((frame, None, None, None))
        continue
    mx, total, pixels = diff(pa, pb)
    rows.append((frame, mx, total / (wa * ha * 3), 100.0 * pixels / (wa * ha)))

print('%-12s %5s %9s %13s' % ('Frame', 'Max', 'Mean', 'DiffPixelsPct'))
for frame, mx, mean, pct in rows:
    if mx is None:
        print('%-12s %5s' % (frame, 'size'))
    else:
        print('%-12s %5d %9.3f %13.2f' % (frame, mx, mean, pct))
num = [r for r in rows if r[1] is not None]
if num:
    n = len(num)
    worst = max(num, key=lambda r: r[2])
    print('perceptual: %d PNG pairs, worst max diff %d, average mean diff %.3f, average %.2f%% of pixels differing'
          % (n, max(r[1] for r in num), sum(r[2] for r in num) / n, sum(r[3] for r in num) / n))
    print('  worst mean %.3f (%s); max over 128: %d frames, 65-128: %d, 1-64: %d, identical: %d'
          % (worst[2], worst[0], sum(1 for r in num if r[1] > 128), sum(1 for r in num if 64 < r[1] <= 128),
             sum(1 for r in num if 0 < r[1] <= 64), sum(1 for r in num if r[1] == 0)))
PYEOF
	fi
	[ "$moved" -eq 0 ] && [ "$na" -eq "$nb" ] || exit 1
}

# --- arguments --------------------------------------------------------------

[ $# -ge 1 ] || usage
command=$1; shift
Profile=default
Perceptual=0
SetsFile=$(mktemp "${TMPDIR:-/tmp}/gate-sets.XXXXXX")
GameHome=
# the throwaway game home and the sets file go however the script ends
cleanup() {
	[ -z "$GameHome" ] || remove_game_home "$GameHome"
	rm -f "$SetsFile"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
npos=0; pos1=; pos2=
SceneName=; AssetsDir=
while [ $# -gt 0 ]; do
	case $1 in
		--profile|-profile) [ $# -ge 2 ] || usage; Profile=$2; shift 2 ;;
		--scene|-scene) [ $# -ge 2 ] || usage; SceneName=$2; shift 2 ;;
		--assets|-assets) [ $# -ge 2 ] || usage; AssetsDir=$2; shift 2 ;;
		--perceptual|-perceptual) Perceptual=1; shift ;;
		--exe|-exe) [ $# -ge 2 ] || usage; ExeName=${2%.exe}; ExeName=${ExeName%.app}; shift 2 ;;
		--set|-set) [ $# -ge 3 ] || usage; printf 'set %s "%s"\n' "$2" "$3" >> "$SetsFile"; shift 3 ;;
		-*) echo "unknown option $1" >&2; usage ;;
		*) npos=$((npos + 1)); [ $npos -eq 1 ] && pos1=$1; [ $npos -eq 2 ] && pos2=$1; shift ;;
	esac
done

case $command in
	record) [ $npos -eq 0 ] || usage; do_record ;;
	capture) [ $npos -eq 1 ] || usage; do_capture "$pos1" "$Profile" ;;
	menu) [ $npos -eq 1 ] || usage; do_menu "$pos1" ;;
	scene) [ $npos -eq 1 ] && [ -n "$SceneName" ] || usage; do_scene "$pos1" "$SceneName" "$AssetsDir" ;;
	compare) [ $npos -eq 2 ] || usage; do_compare "$pos1" "$pos2" ;;
	*) usage ;;
esac
