#!/usr/bin/env python3
"""Songs of `play` on the Mac:  python3 music_test.py [-DOS=PATH_TO_PICOOS]     needs cc and ffmpeg"""
import array, os, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "build" / "music"
OS = next((a[5:] for a in sys.argv[1:] if a.startswith("-DOS=")), str(HERE.parent / "os"))

def sh(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, timeout=60)
    assert not r.returncode, "%s %s\n%s" % (" ".join(map(str, cmd)), r.returncode, r.stderr.decode()[-2000:])
    return r

OUT.mkdir(parents=True, exist_ok=True)
sh("cc", "-O1", "-g", "-w", "-fsanitize=address,undefined", "-DARMV8", "-DDISABLE_MULTI", "-DPICO_BUILD", "-DHOSTLOG", "-I", OS + "/src",
   "-I", HERE, "-I", HERE / "dec", "-o", OUT / "play_test", HERE / "play_test.c", HERE / "play.c",
   HERE / "ithread_stub.c", *sorted((HERE / "dec").glob("*.c")), OS + "/src/roots.c", "-lm", "-lpthread")
sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=8", "-ac", 2,
   "-c:a", "aac", "-b:a", "128k", "-frag_duration", "1000000", "-movflags",
   "+empty_moov+default_base_moof+global_sidx", OUT / "one.m4a")
sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=120x90:duration=1", "-frames:v", 1, "-pix_fmt", "yuvj420p", OUT / "cover.jpg")

def app(keys, words="\x02band"):
    r = sh(OUT / "play_test", OUT / "one.m4a", OUT / "cover.jpg", OUT, words, keys)
    return array.array("h", r.stdout), r.stderr.decode()

def seconds(pcm):
    return len(pcm) / 2 / 44100

def test_search_grid_and_quit():
    pcm, log = app("3000:shot 100:q")
    assert "POST /youtubei/v1/search" in log and log.count("GET /vi/") == 3 and "end 0" in log and not pcm, log

def test_a_song_is_heard_and_the_next_one_follows():
    pcm, log = app("2000:enter 5000:shot 7000:shot 2000:q")
    assert seconds(pcm) > 12 and "/vi/BBBBBBBBBBB" in log and "end 0" in log, (seconds(pcm), log)

def test_pause_stops_the_sound():
    pcm, log = app("2000:enter 3000:sp 20000:shot 100:q")
    assert 1.5 < seconds(pcm) < 4, (seconds(pcm), log)

def test_seek_asks_from_a_later_byte():
    _, log = app("2000:enter 2000:l 3000:q")
    assert any(int(n) > 0 for n in re.findall(r"from byte (\d+)", log)), log

def test_next_and_previous():
    _, log = app("2000:enter 2000:n 2000:n 2000:p 2000:q")
    assert re.findall(r"GET /vi/(\w)", log)[3:] == list("ABCB"), log

def test_b_goes_back_to_the_list_with_no_new_search():
    pcm, log = app("2000:enter 2000:b 1000:shot 30000:q")
    assert log.count("/search") == 2 - 1 and seconds(pcm) < 3, (seconds(pcm), log)  # song_version searches only in albums

def test_queue_plays_first():
    _, log = app("2000:l 100:l 100:e 100:h 100:h 100:enter 10000:shot 100:q")
    assert re.findall(r"GET /vi/(\w)", log)[3:5] == ["A", "C"], log

def test_volume_is_kept():
    _, log = app("2000:enter 1000:= 100:= 1000:q")
    assert "saved /.music 4" in log, log

def test_headphones_gone_and_back():
    pcm, log = app("2000:enter 2000:gone 2000:shot 100:sp 100:back 4000:q")
    assert seconds(pcm) > 4, (seconds(pcm), log)

def test_search_box():
    _, log = app("500:shot 100:a 100:b 100:enter 2000:q", "")
    assert "/search" in log and "end 0" in log, log

failed = 0
for name, f in list(globals().items()):
    if name.startswith("test_"):
        try:
            f(); print("ok  ", name)
        except Exception as e:
            failed += 1; print("FAIL", name, str(e)[-900:])
sys.exit(1 if failed else 0)
