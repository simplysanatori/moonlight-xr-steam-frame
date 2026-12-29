#!/bin/sh
# Moonlight XR Native (lane hdr10): the 10-bit clips for mlxr-clip10-test and the Frame's test kit: smooth
# gradients (where 10-bit matters) and colour, 640x360, 1 s at 30 fps, one IDR, no B-frames. The seed is fixed: the
# filter's own is random, and on some of its pictures swscale's chroma, the SDR reference, is over 3/255 off by itself.
#   gen_clips10.sh <outdir>      exits 77 when the host's FFmpeg has no 10-bit HEVC encoder (libx265)
# GPLv3.
set -e
out=$1
[ -n "$out" ] || { echo "usage: $0 outdir" >&2; exit 2; }
mkdir -p "$out"
cd "$out"
FF="env -u LD_LIBRARY_PATH nice -n 10 ffmpeg -hide_banner -loglevel error -y"
ffmpeg -hide_banner -h encoder=libx265 2>/dev/null | grep -q yuv420p10le || { echo "no 10-bit libx265" >&2; exit 77; }
SRC="gradients=s=640x360:r=30:d=1:c0=0x101820:c1=0xd0a070:c2=0x2040a0:c3=0x80ff80:nb_colors=4:speed=0.02:seed=11"
X265="-c:v libx265 -preset ultrafast -pix_fmt yuv420p10le"
P="bframes=0:keyint=600:log-level=error"
[ -s sdr709_hevc.mkv ] || $FF -f lavfi -i "$SRC" $X265 -x265-params "$P:colorprim=bt709:transfer=bt709:colormatrix=bt709" \
	-color_primaries bt709 -color_trc bt709 -colorspace bt709 -color_range tv sdr709_hevc.mkv
[ -s sdr2020_hevc.mkv ] || $FF -f lavfi -i "$SRC" $X265 -x265-params "$P:colorprim=bt2020:transfer=bt2020-10:colormatrix=bt2020nc" \
	-color_primaries bt2020 -color_trc bt2020-10 -colorspace bt2020nc -color_range tv sdr2020_hevc.mkv
[ -s pq_hevc.mkv ] || $FF -f lavfi -i "$SRC" $X265 -x265-params "$P:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:hdr10=1:max-cll=1000,400:master-display=G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)L(10000000,1)" \
	-color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc -color_range tv pq_hevc.mkv
[ -s hlg_hevc.mkv ] || $FF -f lavfi -i "$SRC" $X265 -x265-params "$P:colorprim=bt2020:transfer=arib-std-b67:colormatrix=bt2020nc" \
	-color_primaries bt2020 -color_trc arib-std-b67 -colorspace bt2020nc -color_range tv hlg_hevc.mkv
if ffmpeg -hide_banner -h encoder=libsvtav1 2>/dev/null | grep -q yuv420p10le; then
	[ -s sdr709_av1.mkv ] || $FF -f lavfi -i "$SRC" -c:v libsvtav1 -preset 12 -pix_fmt yuv420p10le -g 600 \
		-color_primaries bt709 -color_trc bt709 -colorspace bt709 -color_range tv sdr709_av1.mkv 2>/dev/null
fi
exit 0
