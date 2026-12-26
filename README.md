# pico-player

A YouTube video, YouTube Music and Pinterest viewer that runs on a Raspberry Pi Pico 2 W (stock 150 MHz) with a 320x240 screen.
The Pico searches, finds the video address, streams 144p H.264 over HTTPS, decodes it and draws it.
Test videos on the board ran at about 24 and 30 pictures per second.

One program, `play`, that runs inside [picoos](https://github.com/IFAKA/picoos): nothing restarts, so Wi-Fi, keyboard
and headphones stay connected. No video is saved to flash.

**Songs play on Bluetooth headphones:** with headphones paired in picoos (`bt sound`), `music` fetches the song's
sound alone and decodes it on the Pico, with the song's picture, title and time on screen; `-`/`=` set the volume.
If they are off, it says so: switch them on and press space. No list while a song plays; `b` goes to it.

**A video's sound plays on the headphones too:** picture and sound are two files, fetched in turns over one connection;
the sound is the clock, and a picture is left out when the sound would run short. `-`/`=` set the volume. The sound
fetched is YouTube's small HE-AAC file, of which the 22.05 kHz core is decoded and doubled (nothing above 11 kHz; the 128 kbit/s one where there is none). If the
headphones are off or go away, the picture plays on and says so.

**With no headphones paired the sound is played by the computer:** the Mac on the USB cable plays it and can send your
keys (`kbd.py` in picoos).

Hobby project, not connected to or approved by YouTube or Google. Playing videos this way may break YouTube's
Terms of Service; use it at your own risk.

## Use

`play WORDS` (or `yt WORDS`) plays videos, `play LINK` one video, `music WORDS` songs (shown as their cover), `pins WORDS` shows
Pinterest pictures: a grid, then one picture: hjkl pan, f/d zoom in/out, 0 reset, a/; previous/next.
Keys: space pause, arrows or `hjkl` jump (left/right 10 s, down/up 60 s), `n` next, `b` list, `/` new search, `q` quit.
A search shows a 3x3 grid of pictures: 1-9 play, arrows or `hjkl` and Enter choose, `n`/`p` page. The chosen picture grows to full size while the video loads.
On the headphones only: in the music grid `s a r t` songs, albums, artists, playlists; `o`/`i` the song's album or artist; `e`/`w` add it to the queue
or play it next; while a song plays, `p` previous, `r` repeat, `s` shuffle, `a`/`i` its album or artist. After an album or playlist, its radio plays on.

## Hardware

- Raspberry Pi Pico 2 W
- ILI9341 320x240 SPI screen: SCK GP18, MOSI GP19, CS GP17, DC GP20, RST GP21, backlight GP22, power and ground
- 2.4 GHz Wi-Fi (set up in picoos: `wifi NAME`)

## Code

picoos keeps the program at flash 0x10310000 (`src/layout.h` there) and runs it through `core.h`.

| Path | What |
|---|---|
| `play.c` | the app: screen, keys, network, search box and grid, the memory of all three |
| `turns.h`, `film.h` | a video's sound on the headphones: the two files over one connection, and the sound's decoding |
| `video.h` | a video: fetch, H.264 on core 1, screen, timing, seek |
| `music.h` | songs on the headphones: queue, radio, album, artist, repeat, shuffle |
| `pins.h`, `pjpeg.h` | Pinterest viewer; progressive JPEG reader (`pjpeg_test.c` runs it on the Mac) |
| `yt*.h`, `demux.h` | YouTube JSON requests, MP4 reader |
| `aac.h` | own AAC-LC decoder for songs; `python3 aac_test.py` compares it with ffmpeg on the Mac |
| `song.h` | a song from the network to picoos's `sound.h`; `python3 song_test.py -DOS=<picoos>` runs it on the Mac with a pretend speaker |
| `play_test.c` | a pretend picoos on the Mac: `python3 video_test.py -DOS=<picoos>` and `music_test.py` run all of `play.c` |
| `box.h` | the words of the search box, with picoos's keys and letters (Alt+n writes ñ); tests in `box_test.c` |
| `aac_tool.c` | Mac tool: `cc -O2 aac_tool.c -o d && ./d in.m4a > out.s16` (raw 16-bit sound through the Pico code) |
| `dec/` | [libavc](https://github.com/ittiam-systems/libavc), Android's H.264 decoder, made smaller ([changes](dec/CHANGES.md)); Apache-2.0 |

## Build

`make pico` in picoos builds it (from `../player`, or `YT=<folder>`), and `picoos install` loads it.

## License

MIT ([LICENSE](LICENSE)). `dec/` is libavc, Apache-2.0 ([license](dec/LICENSE), [notice](dec/NOTICE)).

## Support

If this project helps you, you can support it on Ko-fi: https://ko-fi.com/zfaka
