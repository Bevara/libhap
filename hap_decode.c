/*
 *  Hap frame to RGB24.
 *
 *  A Hap frame is a GPU texture - DXT1, DXT5, scaled YCoCg in DXT5, or RGTC1 -
 *  usually compressed a second time with Snappy, possibly in several chunks.
 *  The Vidvox Hap library (hap.c, BSD-2) undoes the framing and the Snappy
 *  stage and hands back the texture; bcdec (public domain / MIT) expands its
 *  4x4 blocks; this file turns those into RGB24, which is what the rest of
 *  the player's video path accepts (an RGBA pid has no adaptation path to
 *  writegen in this build).
 *
 *    Hap1  Hap           DXT1                    RGB as is
 *    Hap5  Hap Alpha     DXT5                    RGB, alpha dropped
 *    HapY  Hap Q         scaled YCoCg DXT5       YCoCg to RGB, below
 *    HapM  Hap Q Alpha   scaled YCoCg DXT5       the colour texture only;
 *                        + RGTC1 alpha           the alpha one is not read
 *    HapA  Hap Alpha-only RGTC1                  the one channel, as grey
 *
 *  Scaled YCoCg is decoded the way the specification says: the Hap draft
 *  refers to "Real-Time YCoCg-DXT Compression" (van Waveren and Castano,
 *  2007), whose fragment shader is
 *
 *      CoCgSY += (-128/255, -128/255, 0, 0);
 *      scale = CoCgSY.z * (255 / 8) + 1;
 *      Co = CoCgSY.x / scale;  Cg = CoCgSY.y / scale;  Y = CoCgSY.w;
 *      rgb = (Y + Co - Cg, Y + Cg, Y - Co - Cg);
 *
 *  computed in floating point on the GPU, where the 5-bit blue endpoint v
 *  becomes v / 31 - so scale is v * 255 / 248 + 1 - and the result is
 *  rounded to the nearest 8-bit value. That is what is done here. ffmpeg's
 *  hap decoder approximates it in integers ((b >> 3) + 1, then truncating
 *  divisions), so the two differ by a few units on some pixels; the
 *  difference is measured by check_hap_samples.py, not hidden.
 *
 *  Hap R (BC7) and Hap HDR (BC6H) are refused: bcdec reads both, but nothing
 *  available here writes them or decodes them a second time, and an
 *  unchecked decoder is not shipped.
 */

#include <stdlib.h>
#include <string.h>

#include "hap.h"

#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

#include "hap_decode.h"

struct HapRgbDecoder
{
	unsigned int width, height;
	unsigned int bw, bh;     /* size in 4x4 blocks */
	unsigned char *texture;  /* largest texture: 16 bytes per block */
	unsigned long texture_size;
	unsigned int last_format;
};

/* The Hap library hands out one call per chunk so that a host can spread the
   chunks over threads. Side modules have none - pthread_create starts
   nothing in them: run them
   here, one after the other. */
static void hap_rgb_sequential(HapDecodeWorkFunction function, void *p, unsigned int count, void *info)
{
	unsigned int i;
	(void)info;
	for (i = 0; i < count; i++)
		function(p, i);
}

HapRgbDecoder *hap_rgb_open(unsigned int width, unsigned int height)
{
	HapRgbDecoder *dec;
	if (!width || !height)
		return NULL;
	dec = (HapRgbDecoder *)calloc(1, sizeof(HapRgbDecoder));
	if (!dec)
		return NULL;
	dec->width = width;
	dec->height = height;
	dec->bw = (width + 3) / 4;
	dec->bh = (height + 3) / 4;
	dec->texture_size = (unsigned long)dec->bw * dec->bh * 16;
	dec->texture = (unsigned char *)malloc(dec->texture_size);
	if (!dec->texture)
	{
		free(dec);
		return NULL;
	}
	return dec;
}

void hap_rgb_close(HapRgbDecoder *dec)
{
	if (!dec)
		return;
	free(dec->texture);
	free(dec);
}

unsigned int hap_rgb_last_format(const HapRgbDecoder *dec)
{
	return dec ? dec->last_format : 0;
}

static unsigned char clamp_round(float v)
{
	/* floorf, not lrintf: it is a single wasm instruction and needs no libm */
	int i = (int)__builtin_floorf(v + 0.5f);
	if (i < 0)
		return 0;
	if (i > 255)
		return 255;
	return (unsigned char)i;
}

/* one 4x4 block of RGBA (from DXT1/DXT5) into the picture, cropped */
static void put_rgba_block(HapRgbDecoder *dec, const unsigned char *block, unsigned int bx, unsigned int by,
                           unsigned char *rgb, int ycocg)
{
	unsigned int x, y;
	for (y = 0; y < 4; y++)
	{
		unsigned int py = by * 4 + y;
		const unsigned char *src = block + y * 16;
		unsigned char *dst;
		if (py >= dec->height)
			break;
		dst = rgb + ((size_t)py * dec->width + bx * 4) * 3;
		for (x = 0; x < 4; x++, src += 4)
		{
			if (bx * 4 + x >= dec->width)
				break;
			if (ycocg)
			{
				/* R = Co, G = Cg, B = scale, A = Y */
				float scale = (float)(src[2] >> 3) * (255.0f / 248.0f) + 1.0f;
				float co = ((float)src[0] - 128.0f) / scale;
				float cg = ((float)src[1] - 128.0f) / scale;
				float lum = (float)src[3];
				*dst++ = clamp_round(lum + co - cg);
				*dst++ = clamp_round(lum + cg);
				*dst++ = clamp_round(lum - co - cg);
			}
			else
			{
				*dst++ = src[0];
				*dst++ = src[1];
				*dst++ = src[2];
			}
		}
	}
}

/* one 4x4 block of a single channel (RGTC1) into the picture, as grey */
static void put_grey_block(HapRgbDecoder *dec, const unsigned char *block, unsigned int bx, unsigned int by,
                           unsigned char *rgb)
{
	unsigned int x, y;
	for (y = 0; y < 4; y++)
	{
		unsigned int py = by * 4 + y;
		const unsigned char *src = block + y * 4;
		unsigned char *dst;
		if (py >= dec->height)
			break;
		dst = rgb + ((size_t)py * dec->width + bx * 4) * 3;
		for (x = 0; x < 4; x++, src++)
		{
			if (bx * 4 + x >= dec->width)
				break;
			*dst++ = *src;
			*dst++ = *src;
			*dst++ = *src;
		}
	}
}

int hap_rgb_decode(HapRgbDecoder *dec, const unsigned char *frame, size_t size, unsigned char *rgb)
{
	unsigned int count = 0, index = 0, format = 0, i;
	unsigned long used = 0, block_size, needed;
	unsigned int bx, by;
	const unsigned char *src;

	if (!dec || !frame || !size || !rgb)
		return HAP_RGB_BAD_FRAME;
	if (HapGetFrameTextureCount(frame, size, &count) != HapResult_No_Error || !count)
		return HAP_RGB_BAD_FRAME;

	/* Hap Q Alpha carries two textures; the picture is in the YCoCg one */
	for (i = 0; i < count; i++)
	{
		unsigned int f = 0;
		if (HapGetFrameTextureFormat(frame, size, i, &f) != HapResult_No_Error)
			return HAP_RGB_BAD_FRAME;
		if (count == 1 || f != HapTextureFormat_A_RGTC1)
		{
			index = i;
			break;
		}
	}

	if (HapDecode(frame, size, index, hap_rgb_sequential, NULL, dec->texture, dec->texture_size,
	              &used, &format) != HapResult_No_Error)
		return HAP_RGB_BAD_FRAME;
	dec->last_format = format;

	switch (format)
	{
	case HapTextureFormat_RGB_DXT1:
	case HapTextureFormat_A_RGTC1:
		block_size = 8;
		break;
	case HapTextureFormat_RGBA_DXT5:
	case HapTextureFormat_YCoCg_DXT5:
		block_size = 16;
		break;
	default:
		return HAP_RGB_UNSUPPORTED;
	}
	needed = (unsigned long)dec->bw * dec->bh * block_size;
	if (used < needed)
		return HAP_RGB_TOO_SMALL;

	src = dec->texture;
	for (by = 0; by < dec->bh; by++)
	{
		for (bx = 0; bx < dec->bw; bx++, src += block_size)
		{
			unsigned char block[4 * 4 * 4];
			switch (format)
			{
			case HapTextureFormat_RGB_DXT1:
				bcdec_bc1(src, block, 4 * 4);
				put_rgba_block(dec, block, bx, by, rgb, 0);
				break;
			case HapTextureFormat_RGBA_DXT5:
				bcdec_bc3(src, block, 4 * 4);
				put_rgba_block(dec, block, bx, by, rgb, 0);
				break;
			case HapTextureFormat_YCoCg_DXT5:
				bcdec_bc3(src, block, 4 * 4);
				put_rgba_block(dec, block, bx, by, rgb, 1);
				break;
			default:
				bcdec_bc4(src, block, 4);
				put_grey_block(dec, block, bx, by, rgb);
				break;
			}
		}
	}
	return HAP_RGB_OK;
}
