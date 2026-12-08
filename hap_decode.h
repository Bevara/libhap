/*
 *  Hap frame to RGB24, without any GPAC type: hap_decode.c sees only the
 *  Vidvox Hap library and bcdec, dec_hap.c only GPAC. The split also lets
 *  this half be compiled natively and compared against another decoder
 *  before any .wasm exists (test_signals/tools/check_hap_samples.py).
 */
#ifndef HAP_DECODE_H
#define HAP_DECODE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum
{
	HAP_RGB_OK = 0,
	HAP_RGB_BAD_FRAME,       /* the Hap library refused the frame */
	HAP_RGB_UNSUPPORTED,     /* a texture format this decoder does not read (BC6H, BC7) */
	HAP_RGB_TOO_SMALL,       /* the texture is smaller than the picture size says */
	HAP_RGB_OUT_OF_MEM
};

typedef struct HapRgbDecoder HapRgbDecoder;

/* width and height are the picture size, from the container; the texture is
   that size rounded up to whole 4x4 blocks */
HapRgbDecoder *hap_rgb_open(unsigned int width, unsigned int height);

/* rgb receives width * height * 3 bytes, rows packed */
int hap_rgb_decode(HapRgbDecoder *dec, const unsigned char *frame, size_t size, unsigned char *rgb);

/* the HapTextureFormat of the texture the last frame was read from, 0 before
   the first one */
unsigned int hap_rgb_last_format(const HapRgbDecoder *dec);

void hap_rgb_close(HapRgbDecoder *dec);

#ifdef __cplusplus
}
#endif

#endif
