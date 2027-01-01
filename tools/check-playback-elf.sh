#!/bin/sh
# Inspect the actual linked library, before stripping the private symbols.
set -eu
prefix=$1
so=$2
dynamic=$("${prefix}readelf" -d "$so")
segments=$("${prefix}readelf" -lW "$so")
if echo "$dynamic" | grep -q TEXTREL || echo "$segments" | grep -q 'LOAD .*RWE'; then
    echo "Unexpected playback text relocations or writable code" >&2
    exit 1
fi
echo "$segments" | grep -q 'GNU_STACK .* RW '
symbols=$("${prefix}nm" --defined-only "$so")
for fn in h264_idct_add8_422_8_mmx h264_loop_filter_strength_mmxext \
          put_h264_qpel8or16_v_lowpass_sse2 pred8x8l_dc_8_sse2 \
          deblock_v_luma_8_sse2 h264_idct8_add_8_sse2 sbr_sum_square_sse \
          dct32_float_sse2 four_imdct36_float_sse vorbis_inverse_coupling_sse \
          flac_decorrelate_ls_16_sse2 vp9_put_8tap_1d_h_8_8_sse2 \
          simple_idct_put_sse2 put_pixels16_xy2_sse2 put_vp8_epel8_h4_sse2 \
          vp8_v_loop_filter_simple_sse2 vp9_idct_idct_8x8_add_sse2 vp9_loop_filter_h_16_16_sse2 \
          hevc_add_residual_16_8_sse2 hevc_add_residual_16_10_sse2; do
    echo "$symbols" | grep -q " t ff_$fn$" || { echo "Missing $fn" >&2; exit 1; }
done
if echo "$symbols" | grep -E ' t ff_.*_(sse3|ssse3|sse4|avx|fma3|10_(sse2|mmx))' |\
    grep -Ev ' t ff_hevc_add_residual_(4|8|16|32)_10_sse2$'; then
    echo "Unexpected playback assembly outside the i386 profile" >&2
    exit 1
fi
