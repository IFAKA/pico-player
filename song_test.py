#!/usr/bin/env python3
"""Song mode on the Mac:  python3 song_test.py [-DOS=PATH_TO_PICOOS]     needs cc and ffmpeg"""
import array, os, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "build" / "song"
OS = next((a[5:] for a in sys.argv[1:] if a.startswith("-DOS=")), str(HERE.parent / "os"))

def sh(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, timeout=30)
    assert not r.returncode, "%s\n%s" % (" ".join(map(str, cmd)), r.stderr.decode()[-2000:])
    return r

def song(name, seconds, hz):
    path = OUT / name  # as YouTube sends it: an index, then pieces
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=%d:sample_rate=44100:duration=%d" % (hz, seconds),
       "-ac", "2", "-c:a", "aac", "-b:a", "128k", "-frag_duration", "1000000",
       "-movflags", "+empty_moov+default_base_moof+global_sidx", path)
    return path

def play(scenario, *files):
    r = sh(OUT / "song_test", scenario, *files)
    return array.array("h", r.stdout), r.stderr.decode()

def states(log):
    return [int(s) for s in re.findall(r"state (\d+)", log)]

PAUSED, GONE, BUFFERING, ENDED, BROKEN = 1, 3, 5, 6, 7

OUT.mkdir(parents=True, exist_ok=True)
for exe, src in (("song_test", "song_test.c"), ("aacdec", "aac_tool.c")):
    sh("cc", "-O2", "-Wall", "-Werror", "-Wno-unused-function", "-I", OS + "/src", "-o", OUT / exe, HERE / src)
one, two = song("one.m4a", 8, 440), song("two.m4a", 3, 1000)
ref = array.array("h", sh(OUT / "aacdec", one).stdout)
ref2 = array.array("h", sh(OUT / "aacdec", two).stdout)

def test_whole_song_is_the_decoder_output():
    pcm, log = play("plain", one)
    assert pcm == ref and states(log)[-1] == ENDED, log

def test_next_song_without_a_restart():
    pcm, _ = play("plain", one, two)
    assert pcm == ref + ref2

def test_network_stall_is_silence_then_on():
    pcm, log = play("stall", one)
    assert pcm == ref and BUFFERING in states(log), log

def test_pause_keeps_everything():
    pcm, log = play("pause", one)
    assert pcm == ref and PAUSED in states(log), log

def test_headphones_gone_and_back():
    pcm, log = play("gone", one)
    assert pcm == ref and GONE in states(log), log

def test_seek_lands_within_one_piece():
    pcm, log = play("seek", one)
    ms, at = map(int, re.search(r"jumped to (\d+) ms, sound from here: (\d+)", log).groups())
    assert 4000 <= ms <= 5000, ms
    after = pcm[2 * at:]
    first = round(ms * 44.1 / 1024) * 1024
    # the first frame after a jump is built without the one before it: compare from the third
    assert after[4096:] == ref[2 * first + 4096:], "%d samples, from %d" % (len(after) // 2, first)

def test_not_a_song_ends_with_a_message():
    bad = OUT / "bad.m4a"
    data = bytearray(one.read_bytes())
    at = data.index(b"mdat")
    data[at + 4:] = bytes((i * 89 + 7) & 255 for i in range(len(data) - at - 4))
    bad.write_bytes(data)
    _, log = play("plain", bad)
    assert states(log)[-1] == BROKEN, log

def test_cut_file_ends():
    cut = OUT / "cut.m4a"
    cut.write_bytes(one.read_bytes()[:40])
    _, log = play("plain", cut)
    assert states(log)[-1] == BROKEN, log

failed = 0
for name, f in list(globals().items()):
    if name.startswith("test_"):
        try:
            f(); print("ok  ", name)
        except Exception as e:
            failed += 1; print("FAIL", name, str(e)[:400])
sys.exit(1 if failed else 0)
