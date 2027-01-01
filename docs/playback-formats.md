# Stage 3G — local media formats

[MediaPlayer](mediaplayer.md) and other [playback clients](playback.md)
use the same installed library. Codec support adds no service, host
encoder, second decoder library or per-player copy. FFmpeg 9.1 remains
pinned. The build enables local file input only. The owner accepted
the [one-time increase in image size](budgets.md) for both profiles.
AV1 is deferred.

## 3G.1 — audio

The decoder accepts mono or stereo AAC, MP3, MP2, FLAC, Vorbis, Opus
and uncompressed WAV (unsigned 8-bit, signed little-endian 16, 24 or
32-bit, and 32-bit little-endian float). FFmpeg expands 24-bit samples
into 32-bit words. Inspect PlaybackFrame::GetFormat() and Stride() before
reading. Packed data uses plane zero. Planar data has a plane per channel.

At the sink rate, interleaved stereo S16 goes straight to the [audio
output](playback-audio.md). Local gain, if needed, uses a bounded scratch
buffer so clients retain immutable source samples. Other formats use
libswresample. Mono duplicates at unity gain. The format, channel count
and rate must stay constant. The supported input range is 8–192 kHz.

MP3, Opus and Vorbis seek up to 150 ms early. Decoder delay and padding
come from FFmpeg. The reader trims overlapping samples in the actual
plane layout. The mixer uses its usual output clock and starts on demand.

## 3G.2 — video and containers

Alongside H.264, the library decodes MPEG-1, MPEG-2, MPEG-4 Part 2,
VP8, VP9 and HEVC in software. The demuxers cover MOV/MP4, Matroska
including WebM, AVI, MPEG program and transport streams, WAV, FLAC,
MPEG audio and Ogg. MPEG video probing also disambiguates program
streams. Some files with these extensions use unsupported codecs.

Headers with complete stream configuration keep the fast open path.
For MPEG program and transport streams the reader seeks up to two
seconds early, waits for a video keyframe and discards preroll. A PES
boundary may split MPEG audio. Only at seek startup, before a successful
feed, allow up to eight invalid MP2/MP3 packets to resynchronize. FFmpeg
can log a missing header at that boundary. Other errors still propagate.

## 3G.3 — presentation and CPU paths

VideoPicture uses signed byte strides and defaults to 8 bits per sample.
For planar 10-bit little-endian 4:2:0 SDR, each sample occupies the low
ten bits of a word. The [converter](video-presentation.md) scales and
rounds into reusable rows. It avoids a second full-frame surface. The
native-size path uses SSE2 when available, with a scalar tail. Existing
8-bit MMX, SSE2 and scalar paths remain. Output is RGB32 or RGB565.
Only BT.601 and BT.709 matrices and the existing unspecified-matrix
fallback are supported. PQ and HLG transfer tags are rejected.

The [i386 changes](../tools/ffmpeg-codecs-pic.patch) retain runtime
dispatch for MPEG audio transforms, Vorbis, FLAC, 8-bit VP9 motion
compensation, HEVC residual addition (8 and 10 bits) and 8-bit HEVC
band filtering. Parts of MPEG, VP8, VP9 and HEVC with absolute table
addresses use portable implementations in the shared build. The manual
fixed-address reference retains upstream assembly for comparison.
Both links reject text relocations. The installed library is checked
for retained functions, instruction guards and executable permissions.

## 3G.4 — desktop and manual verification

The registrar and MediaPlayer agree on the following file associations.

| Family | Extensions |
| --- | --- |
| MPEG audio, FLAC and WAV | mp3, mp2, flac, wav |
| Ogg and Matroska audio | ogg, oga, opus, mka |
| Movie and MPEG-4 audio | mov, mp4, m4v, m4a |
| Matroska, WebM and AVI | mkv, webm, avi |
| MPEG streams | mpg, mpeg, ts, mts, m2ts |
