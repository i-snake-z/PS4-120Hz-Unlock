/*
 * avs.h - the HDMI output-mode descriptor and the calls that carry it.
 *
 * Shared by the plugin (which asks for 120 Hz) and the launcher (which only
 * reads state). Everything here was established on the console - FW 11.00 with
 * GoldHEN - the hard way; docs/solution.md has the evidence.
 *
 * The descriptor is 32 bytes and describes one HDMI output mode:
 *
 *   size=0x20, encoding=1 (RGB 4:4:4), range, colorimetry, depth=24 (bits),
 *   refresh_rate at +0x08 as an ordinal (1..11 = 60 Hz family, 12 = 100 Hz,
 *   13 = 119.88 Hz), resolution at +0x10 (11 = 1920x1080),
 *   reserved[8] - the getter fills it with 0xff and the setter accepts that,
 *   with reserved[0] = 0.
 *
 * The plugin imports neither libSceAvSetting nor libSceVideoOut: both are opened
 * at run time with sceKernelDlsym (see plugin/main.c), because a prx with
 * extra link-time imports makes the loader pull those modules into a game that
 * never asked for them.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
	uint32_t size;
	uint8_t  encoding;      /* 1 = RGB 4:4:4                                  */
	uint8_t  range;         /* 1 = limited                                    */
	uint8_t  colorimetry;   /* 1 = BT.709                                     */
	uint8_t  depth;         /* 24 = 24-bit RGB                                */
	uint64_t refresh_rate;  /* ordinal, see AVS_HZ_*_CODE                     */
	uint64_t resolution;    /* 11 = 1920x1080                                 */
	uint8_t  reserved[8];
} AvsMode;

_Static_assert(sizeof(AvsMode) == 32, "AvsMode must be 32 bytes");
_Static_assert(offsetof(AvsMode, refresh_rate) == 8, "AvsMode.refresh_rate offset");
_Static_assert(offsetof(AvsMode, resolution) == 16, "AvsMode.resolution offset");

/* sceVideoOutGetResolutionStatus reply (40 bytes). Only refreshRate is used. */
typedef struct {
	uint32_t width, height, paneWidth, paneHeight;
	uint64_t refreshRate;
	float    screenSize;
	uint16_t flags, reserved0;
	uint32_t reserved1[3];
} AvsResStatus;

/* The AV device the change call is made against, and the flag that turns the
 * TV's own mode list off (see avs_ask). */
#define AVS_DEVICE        0x7000u
#define AVS_FLAG_CONFIRM  0x8000ull
#define AVS_NOT_OFFERED   0x809a0005u

#define AVS_HZ_100_CODE   12u
#define AVS_HZ_120_CODE   13u
#define AVS_HZ_60_CODE    3u
#define AVS_RES_1080P     11u

/* depth is what the console reports while it outputs HDR: 24 = 8 bpc SDR,
 * 36 = 12 bpc "deep colour" (measured on CUSA03041 at 1080p60: depth=36).
 * Keeping it at 1080p120 is not enough on its own - see AVS_COLOR_* below. */
#define AVS_DEPTH_SDR     24u
#define AVS_DEPTH_HDR     36u

/*
 * The colour space byte is where a title's own mode says HDR: CUSA03041 asks
 * for HDR with colorimetry = 12 (BT.2020 + PQ) in sceVideoOutConfigureOutputMode_
 * and passes 0xff ("any") when it does not ask for it (both measured on the
 * console, the mode struct on the title's stack at 0x7eeb1fd80).
 *
 * It is also the byte sceAvSettingChangeOutputMode3 takes: asking for 12 lands
 * on the display at 1080p120 (with depth 36, 1.0.7), and the getter then reads
 * colorimetry = 13 back where an SDR mode reads 2 - the readback is how HDR is
 * confirmed, not just the request.
 */
#define AVS_COLOR_ANY     0xffu
#define AVS_COLOR_BT2020PQ 12u

/* Call shapes. NULL-able arguments are passed NULL, exactly as the accepted
 * call does: ChangeOutputMode3(device, NULL, NULL, &mode, NULL, NULL, flags).   */
typedef int32_t (*avs_change3_fn)(uint64_t device, const void *p1, const uint32_t *p2,
                                  const AvsMode *mode, const uint32_t *p4, const void *p5,
                                  uint64_t flags);
typedef int32_t (*avs_get_cur_fn)(uint64_t device, AvsMode *mode);
typedef int32_t (*avs_init_fn)(void);
typedef int32_t (*avs_get_edid_fn)(uint8_t *edid /* 0x210 bytes */);

/* 120 / 100 / 60 for a refresh ordinal, -1 for anything unknown. An error is
 * never reported as 60: "I do not know" and "it is 60 Hz" are different facts. */
static inline int avs_hz_from_code(uint64_t code)
{
	if (code == AVS_HZ_120_CODE) return 120;
	if (code == AVS_HZ_100_CODE) return 100;
	if (code >= 1u && code <= 11u) return 60;
	return -1;
}

static inline int avs_mode_valid(const AvsMode *m)
{
	return m != NULL && m->size == (uint32_t)sizeof(AvsMode) &&
	       m->resolution != 0u && m->resolution != ~0ull;
}

/*
 * The 120 Hz request. 1920x1080 is the only resolution the 120 Hz mode exists
 * at, so that is what is asked for whatever the console is on now: a PS4 Pro
 * whose shell runs at 2160p60 would otherwise be asked for 2160p120 - a mode
 * the console does not have, answered with 0x809a0005 - and 120 Hz would never
 * happen on a 4K TV.
 *
 * Encoding, range, colorimetry and depth are the ones the source descriptor
 * carries. Depth is the HDR bit of that descriptor (see AVS_DEPTH_*): keeping
 * it is what lets an HDR mode - the console's own, or one a title asks for -
 * be asked for at 120 Hz too. Whether the console and the display take
 * 1080p120 at that depth is the call's own answer, and the caller falls back
 * to 24 bits when it is refused (ask_120 in plugin/main.c).
 *
 * The way back is avs_mode_build_60 below: the descriptor that was on screen
 * before the switch (2160p included) is what gets restored.
 */
static inline void avs_mode_build_120(AvsMode *out, const AvsMode *cur)
{
	int     have  = avs_mode_valid(cur);
	uint8_t depth = (have && cur->depth != 0u && cur->depth != 0xffu) ? cur->depth
	                                                                   : AVS_DEPTH_SDR;

	memset(out, 0xff, sizeof(*out));
	out->size       = (uint32_t)sizeof(*out);
	out->encoding   = have ? cur->encoding : 1u;
	out->range      = have ? cur->range : 1u;
	out->colorimetry = have ? cur->colorimetry : 1u;
	out->depth      = depth;
	out->resolution = (uint64_t)AVS_RES_1080P;
	out->refresh_rate = AVS_HZ_120_CODE;
	out->reserved[0] = 0u;
}

/*
 * The way back: the pre-switch mode when there is one, else what the console
 * reports now, else plain 1080p RGB - and in every case refresh ordinal 3.
 */
static inline void avs_mode_build_60(AvsMode *out, const AvsMode *saved, const AvsMode *cur)
{
	memset(out, 0xff, sizeof(*out));
	if (avs_mode_valid(saved)) {
		*out = *saved;
	} else if (avs_mode_valid(cur)) {
		*out = *cur;
	} else {
		out->encoding = 1u;
		out->range = 1u;
		out->colorimetry = 1u;
		out->depth = 24u;
		out->resolution = (uint64_t)AVS_RES_1080P;
	}
	out->size = (uint32_t)sizeof(*out);
	out->refresh_rate = AVS_HZ_60_CODE;
	if (out->resolution == 0u || out->resolution == ~0ull)
		out->resolution = (uint64_t)AVS_RES_1080P;
	out->reserved[0] = 0u;
}

/* Identity of the display: FNV-1a over the raw EDID block, 0 = unknown. Only
 * ever compared with itself - a mode saved for one monitor must not be restored
 * onto another one. */
static inline uint32_t avs_edid_crc(const uint8_t *edid, size_t len)
{
	uint32_t h = 2166136261u;
	size_t   i;

	for (i = 0; i < len; i++) {
		h ^= (uint32_t)edid[i];
		h *= 16777619u;
	}
	return h ? h : 1u;
}
