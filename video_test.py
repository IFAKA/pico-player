#!/usr/bin/env python3
"""Videos and pins of `play` on the Mac:  python3 video_test.py [-DOS=PATH_TO_PICOOS]     needs cc and ffmpeg"""
import re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "build" / "video"
OS = next((a[5:] for a in sys.argv[1:] if a.startswith("-DOS=")), str(HERE.parent / "os"))

def sh(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, timeout=120)
    assert not r.returncode, "%s %s\n%s" % (" ".join(map(str, cmd)), r.returncode, r.stderr.decode()[-2000:])
    return r

OUT.mkdir(parents=True, exist_ok=True)
sh("cc", "-O1", "-g", "-w", "-fsanitize=address,undefined", "-DARMV8", "-DDISABLE_MULTI", "-DPICO_BUILD", "-DHOSTLOG", "-I", OS + "/src",
   "-I", HERE, "-I", HERE / "dec", "-o", OUT / "play_test", HERE / "play_test.c", HERE / "play.c",
   HERE / "ithread_stub.c", *sorted((HERE / "dec").glob("*.c")), OS + "/src/roots.c", "-lm", "-lpthread")
sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=256x144:rate=30:duration=20", "-c:v", "libx264",
   "-profile:v", "main", "-level", "1.2", "-pix_fmt", "yuv420p", "-b:v", "80k", "-x264-params", "ref=1:bframes=2:b-pyramid=0:weightp=0", "-g", "60", "-movflags",
   "+empty_moov+default_base_moof+global_sidx+frag_keyframe", OUT / "one.mp4")
sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=120x90:duration=1", "-frames:v", 1, "-pix_fmt", "yuvj420p", OUT / "cover.jpg")

sh("sh", "-c", "magick -size 236x354 plasma:fractal ppm:- | cjpeg -progressive -quality 80 > '%s'" % (OUT / "pin.jpg"))

def app(keys, words="cats", video=OUT / "one.mp4", picture=OUT / "cover.jpg"):
    r = sh(OUT / "play_test", video, picture, OUT, words, keys)
    return r.stderr.decode()

def frames(log):
    return [int(n) for n in re.findall(r"^frames (\d+)", log, re.M)]

def test_search_grid_and_quit():
    log = app("3000:shot 100:q")
    assert "POST /youtubei/v1/search" in log and log.count("GET /vi/") == 3 and "end 0" in log and frames(log) == [0], log

def test_a_video_plays_to_its_end_and_the_grid_is_back():
    log = app("2000:enter 8000:shot 30000:shot 100:q")
    assert "mac snd;https://www.youtube.com/watch?v=AAAAAAAAAAA" in log and 500 < frames(log)[-1] <= 600, log
    assert "mac stop" in log and log.count("/search") == 1 and "end 0" in log, log

def test_pause_holds_the_picture():
    log = app("2000:enter 4000:sp 1000:count 5000:count 100:sp 4000:count 100:q")
    a, b, c = frames(log)[:3]
    assert a == b and c > b + 60 and "mac p" in log, (a, b, c)

def test_seek_asks_from_a_later_byte_and_plays_on():
    log = app("2000:enter 3000:l 1000:count 3000:count 100:q")
    assert any(int(n) > 0 for n in re.findall(r"from byte (\d+)", log)), log
    a, b = frames(log)[:2]
    assert b > a + 40, (a, b)

def test_back_to_the_list_and_another_video():
    log = app("2000:enter 3000:b 1000:l 100:enter 3000:count 100:q")
    assert "watch?v=BBBBBBBBBBB" in log and log.count("/search") == 1 and frames(log)[-1] > 60, log

def test_next_video():
    log = app("2000:enter 3000:n 3000:q")
    assert "watch?v=BBBBBBBBBBB" in log, log

def test_a_link():
    log = app("4000:count 100:q", "https://www.youtube.com/watch?v=DDDDDDDDDDD")
    assert "/search" not in log and frames(log)[0] > 60 and "end 0" in log, log

def test_search_box():
    log = app("500:a 100:b 100:enter 2000:q", "")
    assert "/search" in log and "end 0" in log, log

def test_the_youtube_clip():
    clip = HERE.parent.parent.parent / "yt144.mp4"
    if not clip.exists():
        return
    head = OUT / "clip.mp4"
    head.write_bytes(clip.read_bytes()[:200000])
    log = app("2000:enter 6000:shot 100:q", video=head)
    assert frames(log)[-1] > 60, log

def test_music_with_no_headphones_plays_with_its_sound_on_the_computer():
    log = app("none 2000:enter 4000:count 100:q", "\x02band")
    assert "Host: music" not in log and "connect music.youtube.com" in log and "mac snd;https://music.youtube.com/watch?v=AAAAAAAAAAA" in log and frames(log)[0] > 60, log

def test_a_pin_of_more_than_64_kb_is_shown_at_full_size():
    big = OUT / "big.jpg"
    sh("sh", "-c", "magick -seed 1 -size 736x1104 plasma:fractal ppm:- | cjpeg -progressive -quality 82 > '%s'" % big)
    assert 64 * 1024 < big.stat().st_size < 136 * 1024, big.stat().st_size
    log = app("2000:enter 6000:shot 100:q", "\x03cats", picture=big)
    assert "GET /736x/" in log and "GET /474x/" not in log and "end 0" in log, log

def test_pins_grid_one_picture_and_back():
    log = app("2000:shot 100:enter 2000:shot 100:f 1000:l 1000:shot 100:b 1000:n 1000:q", "\x03cats", picture=OUT / "pin.jpg")
    assert "GET /resource/" in log and log.count("GET /236x/") >= 7 and "GET /736x/" in log and "end 0" in log, log

failed = 0
for name, f in list(globals().items()):
    if name.startswith("test_"):
        try:
            f(); print("ok  ", name)
        except Exception as e:
            failed += 1; print("FAIL", name, str(e)[-1200:])
sys.exit(1 if failed else 0)
