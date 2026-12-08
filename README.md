# libhap
This filter decodes Vidvox Hap video (Hap, Hap Alpha, Hap Q, Hap Q Alpha, Hap Alpha-only) found in QuickTime files, to RGB.

## What it reads

| Sample entry | Variant | Texture |
|---|---|---|
| `Hap1` | Hap | DXT1 |
| `Hap5` | Hap Alpha | DXT5 (alpha dropped) |
| `HapY` | Hap Q | scaled YCoCg DXT5 |
| `HapM` | Hap Q Alpha | scaled YCoCg DXT5 + RGTC1 (alpha dropped) |
| `HapA` | Hap Alpha-only | RGTC1, output as grey |

Uncompressed, Snappy-compressed and chunked frames are all read. Hap R (`Hap7`, BC7) and Hap HDR (`HapH`, BC6H) are not.

It is a chain link, not a whole-file decoder: `isobmff_1` reads the `.mov` and hands over the Hap frames, and the output is RGB24. To play it in a `<video>` tag, convert to YUV and re-encode:

```html
<video is="universal-video_1" src="clip.mov" using="mm_solver_1.0.8"
       with="isobmff_1;libhap_1;rgbyuv_1;isobmff_1;libx264_1" controls></video>
```

Frames are unpacked by the Vidvox Hap library and Snappy; the texture blocks are expanded by bcdec, with the rounding the formats define. Scaled YCoCg is converted as the Hap specification's reference (van Waveren and Castaño, 2007) does it.

## Requirements

[CMake](https://cmake.org/) is used as a build system. To install it, follow
[Debian build instructions](developing_in_debian.md).

[Emscripten SDK](https://emscripten.org/) is required for building
WebAssembly artifacts. To install it, follow the
[Download and Install](https://emscripten.org/docs/getting_started/downloads.html)
guide:

```bash
cd $OPT

# Get the emsdk repo.
git clone https://github.com/emscripten-core/emsdk.git

# Enter that directory.
cd emsdk

# Download and install the latest SDK tools.
./emsdk install latest

# Make the "latest" SDK "active" for the current user. (writes ~/.emscripten file)
./emsdk activate latest
```

## Building the accessor

```bash
# Setup EMSDK and other environment variables. In practice EMSDK is set to be
# $OPT/emsdk.
source $OPT/emsdk/emsdk_env.sh

# Assuming you are in the root level of the cloned repo :
emcmake cmake .
emmake make
```

Once built, you can use and distribute libhap_1.wasm with your universal tags.

## Documentation

For more details, please visit our documentation at https://bevara.com/documentation/develop/.
