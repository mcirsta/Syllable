#ifndef SYLLABLE_HDA_H
#define SYLLABLE_HDA_H
#include <stdint.h>

/* /dev/audio/hda_*_pcm. Exclusive writer, signed little-endian PCM.
 * All counts are sample frames (one sample per channel).
 * POLLOUT on the writer signals refill at two or fewer outstanding
 * periods. Recheck HDA_POSITION on wake, including after a reset. */
typedef struct {
	int nChannels;
	int nSampleRate;
	int nResolution;
} HDAFormat_s;

typedef struct {
	uint64_t played;
	int64_t observed_us;  /* monotonic time of the DMA observation */
	uint32_t queued;
	uint32_t underruns;
	uint32_t running;
	uint32_t errors;
} HDAPosition_s;

/* Read-only discovery. Device handles identify one controller for this boot. */
enum { HDA_LINE = 1, HDA_SPEAKER = 2, HDA_HEADPHONE = 4 };
enum { HDA_44100 = 1 << 5, HDA_48000 = 1 << 6 };
typedef struct {
	int32_t device;
	uint32_t codec_id, codec_mask, codec, routes, rates, stream;
	char name[64];
} HDAOutputInfo_s;

enum {
	HDA_GET_CARD_INFO = 10000,
	HDA_SET_FORMAT,
	HDA_GET_BUFFER_SIZE, /* bytes */
	HDA_GET_DELAY,       /* bytes */
	HDA_CLEAR,
	HDA_GET_NODE,
	HDA_GET_OUTPUT_PATH,
	HDA_CODEC_SEND_CMD,
	HDA_CODEC_READ,
	HDA_POSITION,
	HDA_PAUSE,
	HDA_RESUME,
	HDA_DRAIN,
	HDA_SET_PERIOD, /* uint32_t stereo frames, before SET_FORMAT */
	HDA_GET_OUTPUT_INFO
};
#endif
