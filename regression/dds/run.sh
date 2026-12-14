#!/bin/sh
# The DDS cases on macOS and Linux: compressed (BC1/BC3) and partial-chain DDS
# cubemaps and textures, each captured over the gate demo and compared with
# the uncompressed or full-chain file it stands for (README.md, "DDS").
#
#   run.sh export     render q3dm7's cubemaps and exportCubemaps them (RGBA8,
#                     one level) into $Work/src
#   run.sh make       the variants (make_dds.py): $Work/pk3/cube/*.pk3 from
#                     the export, $Work/pk3/tex/*.pk3 from the demo pak's
#                     textures (Pillow)
#   run.sh capture    one gate capture per case, the case's pk3 beside the
#                     demo pak (a data dir of their own under $Work/data)
#   run.sh compare    the pairs, hash for hash where they must be identical,
#                     --perceptual where they must only be close
#   run.sh all        the four in order
#
# The pk3s are made from id's demo data: never committed. To run the cases on
# another box, copy $Work/pk3 there and start at `capture` (or do by hand
# what cap() does, with gate.ps1 on Windows).
#
# Environment: QEACP_BUILD, QEACP_DEMO_DATA, QEACP_CAPTURES as gate.sh;
# QEACP_DDS_WORK (default ~/Data/QuakeEACP-dds); DDS_PREFIX, the capture
# labels' prefix (default dds; e.g. dds-vk, dds-mtl).

set -eu

DdsDir=$(cd "$(dirname "$0")" && pwd -P)
RegressionDir=$(dirname "$DdsDir")
RepoDir=$(dirname "$RegressionDir")
Build=${QEACP_BUILD:-$RepoDir/build/Release}
DataDir=${QEACP_DEMO_DATA:-$HOME/Data/q3demo}
Work=${QEACP_DDS_WORK:-$HOME/Data/QuakeEACP-dds}
Prefix=${DDS_PREFIX:-dds}
Gate=$RegressionDir/gate.sh
export QEACP_DATA_SETUP=0

die() { echo "run.sh: $*" >&2; exit 2; }

resolve_exe() {
	if [ -x "$Build/ioquake3-eacp.app/Contents/MacOS/ioquake3-eacp" ]; then
		Exe=$Build/ioquake3-eacp.app/Contents/MacOS/ioquake3-eacp
	else
		Exe=$Build/ioquake3-eacp
	fi
	[ -x "$Exe" ] || die "no $Exe - set QEACP_BUILD"
}

# q3dm7's cubes as rendered at load (r_cubeMapping 1, r_cubemapSize 128),
# written by exportCubemaps into a home of our own
do_export() {
	resolve_exe
	h=$Work/export-home
	rm -rf "$h"
	mkdir -p "$h/demoq3/vm"
	cp "$Build"/baseq3/vm/*.qvm "$h/demoq3/vm/"
	for g in baseq3 demoq3; do mkdir -p "$h/$g"; printf 2222222222222222 > "$h/$g/q3key"; done
	printf '%s\n' 'set r_mode -1' 'set r_customwidth 640' 'set r_customheight 480' 'set r_fullscreen 0' \
		'set s_initsound 0' 'set in_mouse 0' 'set com_introplayed 1' 'set sv_pure 0' 'set bot_enable 0' \
		'set cl_renderer opengl2' 'set r_cubeMapping 1' > "$h/demoq3/autoexec.cfg"
	printf '%s\n' 'devmap q3dm7' 'wait 200' 'exportCubemaps' 'wait 10' 'quit' > "$h/demoq3/export.cfg"
	to=
	command -v timeout >/dev/null 2>&1 && to="timeout -s KILL ${GATE_TIMEOUT:-300}"
	(
		cd "$(dirname "$Exe")"
		# shellcheck disable=SC2086
		exec $to "$Exe" +set fs_basepath "$DataDir" +set fs_homepath "$h" +set com_basegame demoq3 \
			+set fs_game "" +set fs_steampath "" +set fs_gogpath "" +set fs_microsoftstorepath "" \
			+set com_hunkmegs 256 +exec export.cfg
	) > "$Work/export.log" 2>&1 || true
	n=$(ls "$h"/demoq3/cubemaps/q3dm7/*.dds 2>/dev/null | wc -l | tr -d ' ')
	[ "$n" -gt 0 ] || die "exportCubemaps wrote nothing, see $Work/export.log"
	rm -rf "$Work/src"
	mkdir -p "$Work/src"
	cp -R "$h/demoq3/cubemaps" "$Work/src/"
	rm -rf "$h"
	echo "exported $n cubes into $Work/src/cubemaps/q3dm7"
}

do_make() {
	python3 -I "$DdsDir/make_dds.py" selftest
	python3 -I "$DdsDir/make_dds.py" cubes "$Work/src" "$Work/pk3/cube"
	python3 "$DdsDir/make_dds.py" textures "$DataDir/demoq3/pak0.pk3" "$Work/pk3/tex"
}

# cap NAME SET VARIANT [gate.sh options]: capture NAME with SET's VARIANT.pk3
# (none: no pk3) beside the demo pak
cap() {
	name=$1; set=$2; variant=$3; shift 3
	d=$Work/data/$set-$variant
	rm -rf "$d"
	mkdir -p "$d/demoq3"
	ln -s "$DataDir/demoq3/pak0.pk3" "$d/demoq3/pak0.pk3"
	if [ "$variant" != none ]; then
		[ -f "$Work/pk3/$set/$variant.pk3" ] || die "no $Work/pk3/$set/$variant.pk3 - run make first"
		cp "$Work/pk3/$set/$variant.pk3" "$d/demoq3/zz-dds-$variant.pk3"
	fi
	QEACP_DEMO_DATA=$d "$Gate" capture "$Prefix-$name" --set r_gateCaptureEvery 10 \
		--set nextdemo "gfxmeminfo; quit" "$@"
}

CUBE='--set r_cubeMapping 1'
TEX='--set r_ext_compressed_textures 1'
NOBLOCKS='--set r_eacpBlockCompression 0'

# shellcheck disable=SC2086
do_capture() {
	cap def cube none
	# cubemaps: rendered at load, then each DDS variant
	cap cube-rt cube none $CUBE
	for v in l0 rgba-full rgba-p3 rgba-trunc bc1-full bc1dec-full bc3-full bc3dec-full bc3-p3 bc3dec-p3 \
		bc1-l0 bc1dec-l0; do
		cap "cube-$v" cube "$v" $CUBE
	done
	cap cube-bc1-full-dec cube bc1-full $CUBE $NOBLOCKS
	cap cube-bc3-full-dec cube bc3-full $CUBE $NOBLOCKS
	# textures (r_ext_compressed_textures 1: a DDS before the TGA/JPG)
	cap tex-none tex none $TEX
	for v in rgba-full rgba-p3 rgba-trunc bc1-full bc1dec-full bc3-full bc3dec-full bc3-p3 bc3dec-p3 \
		bc1-l0 bc1dec-l0; do
		cap "tex-$v" tex "$v" $TEX
	done
	cap tex-bc1-full-dec tex bc1-full $TEX $NOBLOCKS
	cap tex-bc3-full-dec tex bc3-full $TEX $NOBLOCKS
}

Failed=0

# same A B: every frame's hash must match
same() {
	if "$Gate" compare "$Prefix-$1" "$Prefix-$2" > "$Work/compare-$1-$2.txt" 2>&1; then
		echo "same   $1 = $2: identical"
	else
		echo "same   $1 = $2: DIFFERENT ($(grep -c . "$Work/compare-$1-$2.txt") lines in $Work/compare-$1-$2.txt)"
		Failed=1
	fi
}

# close A B: the perceptual summary (no hash expectation)
close() {
	"$Gate" compare "$Prefix-$1" "$Prefix-$2" --perceptual > "$Work/compare-$1-$2.txt" 2>&1 || true
	echo "close  $1 ~ $2: $(grep -E '^(identical|moved|perceptual|  worst)' "$Work/compare-$1-$2.txt" | tr '\n' ' ')"
}

do_compare() {
	# the exported cubes are the rendered ones; a short RGBA8 chain is
	# completed from level 0 (glGenerateMipmap), as the one-level file is
	same cube-rt cube-l0
	same cube-l0 cube-rgba-p3
	same cube-rgba-p3 cube-rgba-trunc
	close cube-l0 cube-rgba-full
	# decoded blocks are the decoded file's; kept blocks the GPU's decode
	same cube-bc1-full-dec cube-bc1dec-full
	same cube-bc3-full-dec cube-bc3dec-full
	same cube-bc3-p3 cube-bc3dec-p3
	same cube-bc1-l0 cube-bc1dec-l0
	close cube-bc1-full cube-bc1-full-dec
	close cube-bc3-full cube-bc3-full-dec
	close cube-rgba-full cube-bc1-full
	close cube-rgba-full cube-bc3-full
	close cube-rt cube-bc1-l0
	# textures
	same tex-bc1-full-dec tex-bc1dec-full
	same tex-bc3-full-dec tex-bc3dec-full
	same tex-bc3-p3 tex-bc3dec-p3
	same tex-rgba-p3 tex-rgba-trunc
	# a one-level RGBA8 image is picmipped by halving it, a compressed one
	# keeps its only level: not the same picture
	close tex-bc1-l0 tex-bc1dec-l0
	close tex-bc1-full tex-bc1-full-dec
	close tex-bc3-full tex-bc3-full-dec
	close tex-rgba-full tex-bc3-full
	close tex-rgba-full tex-rgba-p3
	close tex-none tex-rgba-full
	[ "$Failed" -eq 0 ] || die "a pair that must be identical is not"
}

mkdir -p "$Work"
case ${1:-} in
	export) do_export ;;
	make) do_make ;;
	capture) do_capture ;;
	compare) do_compare ;;
	all) do_export; do_make; do_capture; do_compare ;;
	*) sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
