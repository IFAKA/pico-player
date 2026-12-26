# pico-player

A YouTube video and YouTube Music player that runs on a Raspberry Pi Pico 2 W (stock 150 MHz) with a 320x240 screen.
The Pico searches, finds the video address, streams 144p H.264 over HTTPS, decodes it and draws it.
Test videos on the board ran at about 24 and 30 pictures per second.

**Songs play on Bluetooth headphones:** with headphones paired in picoos (`bt sound`), `music` fetches the song's
sound alone and decodes it on the Pico, with the song's picture, title and time on screen; `-`/`=` set the volume.
If they are off, it says so: switch them on and press space. Tab shows no list while a song plays; `b` goes to it.
Not run on the board yet.

**A video's sound plays on them too**, from the Pico alone, held together with the picture, with the same volume keys. When there is no time for both, a
picture is left out, never sound. On the board one minute at 24 pictures per second ran with no gap at volume 0; not yet checked: the match
by ear (these headphones do not tell their delay, so 0.2 s is assumed) and 30 pictures per second.

**With no headphones paired the computer plays the sound**, of videos and songs: the Mac on the USB cable plays it and can send your keys
(`kbd.py` in [picoos](https://github.com/IFAKA/picoos)). A Bluetooth keyboard paired in picoos (`bt`) works too:
the player connects it by itself. No video is saved to flash.

Hobby project, not connected to or approved by YouTube or Google. Playing videos this way may break YouTube's
Terms of Service; use it at your own risk.

## Use

`pins WORDS` shows Pinterest pictures: a grid, then one picture: hjkl pan, f/d zoom in/out, 0 reset, a/; previous/next.

`yt WORDS` plays videos, `music WORDS` plays songs (shown as their cover). After an album or playlist, its radio plays on.
Keys: space pause, arrows or `hjkl` jump (left/right 10 s, down/up 60 s), `n` next, `b` list, `/` new search, `q` quit.
A search shows a 3x3 grid of pictures: 1-9 play, arrows or `hjkl` and Enter choose, `n`/`p` page. The chosen picture grows to full size while the video loads.
In the music grid also: `s a r t` songs, albums, artists, playlists; `o`/`i` the song's album or artist; `e`/`w` add it to the queue or play it next.

## Hardware

- Raspberry Pi Pico 2 W
- ILI9341 320x240 SPI screen: SCK GP18, MOSI GP19, CS GP17, DC GP20, RST GP21, backlight GP22, power and ground
- 2.4 GHz Wi-Fi (set up in picoos: `wifi NAME`)

## Code

This is the player program. It is started by [picoos](https://github.com/IFAKA/picoos), which restarts the board into it
for each search or video. The two share the flash layout in `store.h` (the same numbers as `src/layout.h` in picoos).

| Path | What |
|---|---|
| `play.c` | decoder loop, screen, keys, timing |
| `stream.c` | Wi-Fi, TLS, YouTube search and address lookup, ring buffer, reconnects |
| `pins.h`, `pjpeg.h` | Pinterest viewer; progressive JPEG reader (`pjpeg_test.c` runs it on the Mac) |
| `yt*.h`, `demux.h` | YouTube JSON requests, MP4 reader |
| `aac.h` | own AAC-LC decoder for songs; `python3 aac_test.py` compares it with ffmpeg on the Mac |
| `song.h` | a song from the network to picoos's `sound.h`; `python3 song_test.py -DOS=<picoos>` runs it on the Mac with a pretend speaker |
| `turns.h` | a video's picture and sound over one connection, a piece of each in turns |
| `film.h` | the sound of a video: from `turns.h` to picoos's `sound.h` (`film_test.c`, run by `song_test.py`) |
| `paint.h` | a picture's colours for the screen (`paint_test.c`, run by `song_test.py`) |
| `box.h` | the words of the search box, with picoos's keys and letters (Alt+n writes ñ); tests in `box_test.c` |
| `aac_tool.c` | Mac tool: `cc -O2 aac_tool.c -o d && ./d in.m4a > out.s16` (raw 16-bit sound through the Pico code) |
| `dec/` | [libavc](https://github.com/ittiam-systems/libavc), Android's H.264 decoder, made smaller ([changes](dec/CHANGES.md)); Apache-2.0 |

## Build

```
PICO_SDK_PATH=~/pico-sdk PICO_MBEDTLS_PATH=<mbedtls 4.1.2> cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release
cmake --build build        # build/ytplay.elf
```

picoos loads it with `picotool load build/ytplay.elf` (`picoos install` finds it in `../player`, or set `YT_ELF`).
The player lives at flash 0x10310000, after picoos and its files.

## License

MIT ([LICENSE](LICENSE)). `dec/` is libavc, Apache-2.0 ([license](dec/LICENSE), [notice](dec/NOTICE)).

## Support

If this project helps you, you can support it on Ko-fi: https://ko-fi.com/zfaka
