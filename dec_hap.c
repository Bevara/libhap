/*
 *			GPAC - Multimedia Framework C SDK
 *
 *  This file is part of GPAC / Hap decoder filter, based on the Vidvox Hap
 *  library (https://github.com/Vidvox/hap, BSD-2-Clause), Snappy
 *  (https://github.com/google/snappy, BSD-3-Clause) and bcdec
 *  (https://github.com/iOrange/bcdec, public domain / MIT).
 *
 *  Hap is Vidvox's family of intra video codecs for live playback: each frame
 *  is a GPU texture (DXT1, DXT5, scaled YCoCg in DXT5, RGTC1), usually
 *  compressed again with Snappy. It lives in QuickTime files, which the
 *  repository already reads, so this filter is a link in a chain rather than
 *  a whole-file decoder: `isobmff` parses the .mov and, for a sample entry it
 *  does not know, emits a pid whose codec id is the sample entry's 4CC along
 *  with the picture size. Those 4CCs - Hap1, Hap5, HapY, HapM, HapA - are
 *  what this filter declares as input, and the size is known at
 *  configure_pid, so the output geometry is announced there: GPAC resolves
 *  the graph at that point, before any data flows.
 *
 *  The output is RGB24 (an RGBA pid has no adaptation path to writegen in
 *  this build): alpha is dropped, Hap
 *  Alpha-only comes out as grey. The decoding itself is in hap_decode.c,
 *  which knows nothing of GPAC.
 */

#include <gpac/filters.h>
#include <gpac/constants.h>
#include <string.h>

#include "hap_decode.h"

typedef struct
{
	GF_FilterPid *ipid, *opid;
	HapRgbDecoder *dec;
	u32 width, height;
} GF_HapDecCtx;

static GF_Err hapdec_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	const GF_PropertyValue *p;
	GF_HapDecCtx *ctx = (GF_HapDecCtx *)gf_filter_get_udta(filter);

	if (is_remove)
	{
		if (ctx->opid)
		{
			gf_filter_pid_remove(ctx->opid);
			ctx->opid = NULL;
		}
		ctx->ipid = NULL;
		hap_rgb_close(ctx->dec);
		ctx->dec = NULL;
		return GF_OK;
	}
	if (!gf_filter_pid_check_caps(pid))
		return GF_NOT_SUPPORTED;

	ctx->ipid = pid;

	p = gf_filter_pid_get_property(pid, GF_PROP_PID_WIDTH);
	ctx->width = p ? p->value.uint : 0;
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_HEIGHT);
	ctx->height = p ? p->value.uint : 0;
	if (!ctx->width || !ctx->height)
	{
		GF_LOG(GF_LOG_ERROR, GF_LOG_CODEC, ("[HapDec] The pid carries no picture size\n"));
		return GF_NOT_SUPPORTED;
	}

	hap_rgb_close(ctx->dec);
	ctx->dec = hap_rgb_open(ctx->width, ctx->height);
	if (!ctx->dec)
		return GF_OUT_OF_MEM;

	if (!ctx->opid)
		ctx->opid = gf_filter_pid_new(filter);

	gf_filter_pid_copy_properties(ctx->opid, pid);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_VISUAL));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_RAW));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_PIXFMT, &PROP_UINT(GF_PIXEL_RGB));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_WIDTH, &PROP_UINT(ctx->width));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_HEIGHT, &PROP_UINT(ctx->height));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STRIDE, &PROP_UINT(ctx->width * 3));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_DECODER_CONFIG, NULL);

	return GF_OK;
}

static GF_Err hapdec_process(GF_Filter *filter)
{
	GF_FilterPacket *pck, *dst_pck;
	const u8 *data;
	u8 *output;
	u32 size;
	int res;
	GF_HapDecCtx *ctx = (GF_HapDecCtx *)gf_filter_get_udta(filter);

	if (!ctx->dec)
		return GF_OK;

	pck = gf_filter_pid_get_packet(ctx->ipid);
	if (!pck)
	{
		if (gf_filter_pid_is_eos(ctx->ipid))
		{
			gf_filter_pid_set_eos(ctx->opid);
			return GF_EOS;
		}
		return GF_OK;
	}
	data = gf_filter_pck_get_data(pck, &size);
	if (!data || !size)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_OK;
	}

	dst_pck = gf_filter_pck_new_alloc(ctx->opid, ctx->width * ctx->height * 3, &output);
	if (!dst_pck)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_OUT_OF_MEM;
	}

	res = hap_rgb_decode(ctx->dec, data, size, output);
	if (res != HAP_RGB_OK)
	{
		gf_filter_pck_discard(dst_pck);
		gf_filter_pid_drop_packet(ctx->ipid);
		GF_LOG(GF_LOG_ERROR, GF_LOG_CODEC, ("[HapDec] Failed to decode a frame (%s)\n",
		                                    res == HAP_RGB_UNSUPPORTED ? "Hap R / Hap HDR texture, not supported" : "invalid frame"));
		return (res == HAP_RGB_UNSUPPORTED) ? GF_NOT_SUPPORTED : GF_NON_COMPLIANT_BITSTREAM;
	}

	/* source first: this carries the timing isobmff put on the packet */
	gf_filter_pck_merge_properties(pck, dst_pck);
	gf_filter_pck_set_sap(dst_pck, GF_FILTER_SAP_1); /* Hap is intra only */
	gf_filter_pck_send(dst_pck);

	gf_filter_pid_drop_packet(ctx->ipid);
	return GF_OK;
}

static void hapdec_finalize(GF_Filter *filter)
{
	GF_HapDecCtx *ctx = (GF_HapDecCtx *)gf_filter_get_udta(filter);
	hap_rgb_close(ctx->dec);
	ctx->dec = NULL;
}

static const GF_FilterCapability HapDecCaps[] =
	{
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('H', 'a', 'p', '1')),
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('H', 'a', 'p', '5')),
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('H', 'a', 'p', 'Y')),
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('H', 'a', 'p', 'M')),
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('H', 'a', 'p', 'A')),
		CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
		CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_RAW),
};

GF_FilterRegister HapDecoderRegister = {
	.name = "hapdec",
	GF_FS_SET_DESCRIPTION("Hap decoder")
		GF_FS_SET_HELP("This filter decodes Vidvox Hap video (Hap, Hap Alpha, Hap Q, Hap Q Alpha, Hap Alpha-only) to RGB. It is a chain link: isobmff parses the QuickTime file and emits a pid whose codec id is the Hap 4CC, which this filter consumes. Alpha is dropped.")
			.private_size = sizeof(GF_HapDecCtx),
	SETCAPS(HapDecCaps),
	.configure_pid = hapdec_configure_pid,
	.process = hapdec_process,
	.finalize = hapdec_finalize,
};

const GF_FilterRegister *EMSCRIPTEN_KEEPALIVE hapdec_register(GF_FilterSession *session)
{
	return &HapDecoderRegister;
}

#include "filter_register.h"
__attribute__((constructor))
void register_hapdec(void) {
    gf_filter_auto_register("hapdec", hapdec_register);
}
