# pico-yt

One player for picoos, all on the Pico: `yt WORDS` (videos) and `music WORDS` (YouTube Music songs, shown as their cover).
The Pico searches, streams, decodes and draws; the computer only plays the sound. Grew out of pico-yt and replaces pico-ytmusic.
Keys: space pause, arrows jump, `n` next, `b` list, `/` new search, `q` quit. Controls are drawn over the picture.

A YouTube player for the Raspberry Pi Pico 2 W and an ILI9341 320x240 screen. The Pico does everything itself over Wi-Fi:
it searches, finds the video address, streams 144p H.264 over HTTPS and decodes it. Nothing is saved to flash.
Sound is played by the Mac that holds the USB cable (see `kbd.py` in picoos).

This is the player program. It is started by [picoos](https://github.com/IFAKA/picoos), which restarts the board into it
for each search or video. The two share the flash layout in `store.h` (the same numbers as `src/layout.h` in picoos).

| Path | What |
|---|---|
| `play.c` | decoder loop, screen, keys, timing |
| `stream.c` | Wi-Fi, TLS, YouTube search and address lookup, ring buffer, reconnects |
| `yt*.h`, `demux.h` | YouTube JSON requests, MP4 reader |
| `dec/` | [libavc](https://github.com/ittiam-systems/libavc), Android's H.264 decoder, made smaller ([changes](dec/CHANGES.md)); Apache-2.0 |

## Build

```
PICO_SDK_PATH=~/pico-sdk PICO_MBEDTLS_PATH=<mbedtls 3.6> cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release
cmake --build build        # build/ytplay.elf
```

picoos loads it with `picotool load build/ytplay.elf` (`picoos install` finds it in `../player`, or set `YT_ELF`).
The player lives at flash 0x10310000, after picoos and its files.

## Support

If this project helps you, you can support it on Ko-fi: https://ko-fi.com/zfaka
