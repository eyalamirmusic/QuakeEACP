#!/bin/sh
#
# Fetch the Quake III Arena demo data (demoq3/pak0.pk3) for the regression
# gate. The POSIX twin of fetch_demo_data.ps1 (its direct-pak path was run on
# Linux and macOS, its installer fallback has not been tried); see that script
# and README.md for the sources and the licence:
# id Software's Q3A demo EULA, personal and non-commercial use only, never
# committed, never redistributed.
#
#   ./regression/fetch_demo_data.sh [DATA_DIR]      (default $QEACP_DEMO_DATA or ~/Data/q3demo)
#   FORCE_FALLBACK=1 ./regression/fetch_demo_data.sh

set -eu

dir=${1:-${QEACP_DEMO_DATA:-$HOME/Data/q3demo}}

pak_size=46853694
pak_sha=e77abad2466f45a0a7ea018445528f9b95a0fe7789fa1abc1a7718bbf0754b08
pak_url='https://archive.org/download/Q3A-Demo/Quake%203%20Arena%20Demo.zip/Quake%203%20Arena%20Demo%2Fdemoq3%2Fpak0.pk3'

inst_size=49289300
inst_sha=64dee3f69b6e792d1da4fe0ac98fedc7eb1e37ea1027fb609a9fadd06150a4ec
inst_header=5468
inst_urls='https://archive.org/download/ftp.idsoftware.com/ftp.idsoftware.com.tar/ftp.idsoftware.com%2Fidstuff%2Fquake3%2Flinux%2Flinuxq3ademo-1.11-6.x86.gz.sh
https://ftp.gwdg.de/pub/misc/ftp.idsoftware.com/idstuff/quake3/linux/linuxq3ademo-1.11-6.x86.gz.sh
https://web.archive.org/web/20151206215210id_/ftp://ftp.idsoftware.com/idstuff/quake3/linux/linuxq3ademo-1.11-6.x86.gz.sh'

sha256() {
	if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
	else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

verify() {	# verify <file> <size> <sha256>
	[ -f "$1" ] || return 1
	size=$(wc -c < "$1" | tr -d ' ')
	[ "$size" = "$2" ] || { echo "$1 is $size bytes, expected $2" >&2; return 1; }
	sum=$(sha256 "$1")
	[ "$sum" = "$3" ] || { echo "$1 has SHA-256 $sum, expected $3" >&2; return 1; }
}

fetch() {	# fetch <url> <out>
	echo "  downloading $1"
	curl --fail --location --silent --show-error --retry 2 --connect-timeout 30 -o "$2" "$1"
}

pak=$dir/demoq3/pak0.pk3
work=$dir/.fetch

if [ -z "${FORCE:-}" ] && verify "$pak" $pak_size $pak_sha 2>/dev/null; then
	echo "verified $pak is already there"
	exit 0
fi

mkdir -p "$dir/demoq3" "$work"
trap 'rm -rf "$work"' EXIT

got=
if [ -z "${FORCE_FALLBACK:-}" ]; then
	echo 'trying the direct pak download'
	if fetch "$pak_url" "$work/pak0.pk3" && verify "$work/pak0.pk3" $pak_size $pak_sha; then
		mv "$work/pak0.pk3" "$pak"
		got=1
	fi
fi

if [ -z "$got" ]; then
	echo "falling back to id's Linux demo installer"
	inst=$work/linuxq3ademo-1.11-6.x86.gz.sh
	ok=
	for url in $inst_urls; do
		if fetch "$url" "$inst" && verify "$inst" $inst_size $inst_sha; then ok=1; break; fi
	done
	[ -n "$ok" ] || { echo 'could not download a verified demo installer from any mirror' >&2; exit 1; }
	# skip the makeself shell header; what follows is a gzip tarball
	tail -c +$((inst_header + 1)) "$inst" > "$work/payload.tar.gz"
	mkdir -p "$work/extract"
	( cd "$work/extract" && tar xzf ../payload.tar.gz demoq3/pak0.pk3 Help/Q3A_EULA.txt )
	verify "$work/extract/demoq3/pak0.pk3" $pak_size $pak_sha || { echo 'the pak inside the installer does not verify, refusing it' >&2; exit 1; }
	mv "$work/extract/demoq3/pak0.pk3" "$pak"
	cp "$work/extract/Help/Q3A_EULA.txt" "$dir/demoq3/Q3A_EULA.txt"
fi

verify "$pak" $pak_size $pak_sha
echo "demo data ready: $pak"
echo 'Licence: id Software Q3A demo EULA - personal, non-commercial use; never redistribute.'
