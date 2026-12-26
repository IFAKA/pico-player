#!/usr/bin/env python3
"""Song mode on the Mac:  python3 song_test.py [-DOS=PATH_TO_PICOOS]     needs cc and ffmpeg"""
import array, os, random, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "build" / "song"
OS = next((a[5:] for a in sys.argv[1:] if a.startswith("-DOS=")), str(HERE.parent / "os"))

def sh(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, timeout=30)
    assert not r.returncode, "%s\n%s" % (" ".join(map(str, cmd)), r.stderr.decode()[-2000:])
    return r

def song(name, seconds, hz, channels=2, rate=44100):
    path = OUT / name  # as YouTube sends it: an index, then pieces
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=%d:sample_rate=%d:duration=%d" % (hz, rate, seconds),
       "-ac", channels, "-c:a", "aac", "-b:a", "128k", "-frag_duration", "1000000",
       "-movflags", "+empty_moov+default_base_moof+global_sidx", path)
    return path

def play(scenario, *files):
    r = sh(OUT / "song_test", scenario, *files)
    return array.array("h", r.stdout), r.stderr.decode()

def states(log):
    return [int(s) for s in re.findall(r"state (\d+)", log)]

def position(log):
    return int(re.search(r"position (\d+) ms", log)[1])

PAUSED, GONE, BUFFERING, ENDED, BROKEN = 1, 3, 5, 6, 7

OUT.mkdir(parents=True, exist_ok=True)
for exe, src in (("song_test", "song_test.c"), ("aacdec", "aac_tool.c")):
    sh("cc", "-O2", "-Wall", "-Werror", "-Wno-unused-function", "-I", OS + "/src", "-o", OUT / exe, HERE / src)
one, two = song("one.m4a", 8, 440), song("two.m4a", 3, 1000)
mono = song("mono.m4a", 2, 440, 1)
ref = array.array("h", sh(OUT / "aacdec", one).stdout)
ref2 = array.array("h", sh(OUT / "aacdec", two).stdout)

def test_whole_song_is_the_decoder_output():
    pcm, log = play("plain", one)
    assert pcm == ref and states(log)[-1] == ENDED, log

def test_next_song_without_a_restart():
    pcm, _ = play("plain", one, two)
    assert pcm == ref + ref2

def test_starts_with_a_reserve():
    _, log = play("plain", one)
    assert int(re.search(r"waited at the start: (\d+)", log)[1]) > 4096 * 6 // 10, log

def test_network_stall_is_silence_then_on():
    pcm, log = play("stall", one)
    assert pcm == ref and BUFFERING in states(log), log

def test_pause_keeps_everything():
    pcm, log = play("pause", one)
    assert pcm == ref and PAUSED in states(log), log

def test_headphones_gone_and_back():
    pcm, log = play("gone", one)
    assert pcm == ref and GONE in states(log), log

def test_mono_song_is_on_both_sides():
    pcm, _ = play("plain", mono)
    left = array.array("h", sh(OUT / "aacdec", mono).stdout)
    assert pcm[0::2] == pcm[1::2] == left, (len(pcm), len(left))

def test_position_follows_the_sound():
    _, log = play("plain", two)
    assert abs(position(log) - len(ref2) / 2 / 44.1) < 2, log

def test_position_after_a_seek():
    pcm, log = play("seek", one)
    ms, at = map(int, re.search(r"jumped to (\d+) ms, sound from here: (\d+)", log).groups())
    assert abs(position(log) - ms - (len(pcm) / 2 - at) / 44.1) < 2, log

def test_first_frame_after_a_seek_is_heard():
    pcm, log = play("seek", one)  # core 1 had begun a record when the jump came: it must not go into the next one
    at = int(re.search(r"sound from here: (\d+)", log)[1])
    assert any(pcm[2 * at:2 * at + 2048]), log

def test_song_ends_at_once_after_a_seek():
    pcm, log = play("seek", one)
    end = int(re.search(r"end state %d .* at (\d+)" % ENDED, log)[1])
    assert end - len(pcm) / 2 / 44.1 < 200, log

def test_damaged_frames_are_silence_not_the_end():
    pcm, log = play("damage", one)
    hurt = [i // 2048 for i in range(0, len(pcm), 2048) if pcm[i:i + 2048] != ref[i:i + 2048]]
    assert states(log)[-1] == ENDED and len(pcm) == len(ref), log
    silent = [n for n in hurt if not any(pcm[n * 2048:n * 2048 + 2048])]
    assert len(silent) == 60 and len(hurt) <= 62, (len(silent), len(hurt))

def test_another_rate_ends_with_a_message():
    pcm, log = play("plain", song("rate.m4a", 1, 440, rate=48000))  # the headphones get 44.1 kHz: it would play too slowly
    assert states(log)[-1] == BROKEN and not any(pcm), log

def test_record_too_long_ends_with_a_message():
    _, log = play("long", one)
    assert states(log)[-1] == BROKEN, log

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

noise = OUT / "picture.bin"
noise.write_bytes(bytes(random.Random(1).randbytes(110000)))
sh("cc", "-g", "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-fsanitize=address,undefined", "-I", OS + "/src", "-o", OUT / "film_test", HERE / "film_test.c")

def film(scenario, sound=one, *seek):
    r = subprocess.run([str(c) for c in (OUT / "film_test", scenario, noise, sound, *seek)], capture_output=True, timeout=30)
    assert r.returncode in (0, 1) and b"Sanitizer" not in r.stderr and b"runtime error" not in r.stderr, r.stderr.decode()[-1500:]
    return array.array("h", r.stdout), r.stderr.decode(), r.returncode

def test_film_sound_is_the_decoder_output():
    pcm, log, bad = film("plain")
    assert not bad and pcm == ref and "holds 0 dry 0" in log, log

def test_film_connection_cut_loses_nothing():
    pcm, log, bad = film("cut")
    assert not bad and pcm == ref, log

def test_film_two_cores_make_the_sound():
    pcm, log, bad = film("two")
    assert not bad and pcm == ref and int(re.search(r"helped (\d+)", log)[1]) > 20, log
    sh("cc", "-g", "-O1", "-w", "-fsanitize=thread", "-I", OS + "/src", "-o", OUT / "film_race", HERE / "film_test.c")
    r = subprocess.run([str(c) for c in (OUT / "film_race", "two", noise, one)], capture_output=True, timeout=30)
    assert not r.returncode and b"data race" not in r.stderr, r.stderr.decode()[:1500]

def test_screen_pixels_are_the_formula():
    sh("cc", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", "-o", OUT / "paint_test", HERE / "paint_test.c")
    sh(OUT / "paint_test")

def test_film_refused_sound_leaves_the_picture():
    pcm, log, bad = film("refuse")
    assert not bad and "sound off" in log and not pcm, log

def test_film_seek_is_right_to_the_frame():
    for ms in 0, 1000, 3333, 7000:
        for scenario in "plain", "cut":
            pcm, log, bad = film(scenario, one, ms)
            first = int(re.search(r"first (\d+) at", log)[1])
            pcm = pcm[2 * int(re.search(r"jump after (\d+)", log)[1]):]
            assert not bad and 0 <= ms * 44.1 - first < 1024, (ms, first, log)
            assert pcm[2048:] == ref[2 * (first + 1024):], (ms, scenario)  # the first frame is built without the one before it

def test_film_mono():
    pcm, log, bad = film("plain", mono)
    assert not bad and pcm[0::2] == pcm[1::2] == array.array("h", sh(OUT / "aacdec", mono).stdout), log

def test_film_broken_files_do_no_harm():
    data, rnd = one.read_bytes(), random.Random(2)
    def try_one(k):
        b = bytearray(data[:60000])
        for _ in range(rnd.choice((1, 3, 30))):
            b[rnd.randrange(rnd.choice((900, 3000, len(b))))] = rnd.randrange(256)
        path = OUT / ("bent%d.m4a" % k); path.write_bytes(b)
        film("cut", path, 3000); path.unlink()
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(try_one, range(120)))

failed = 0
for name, f in list(globals().items()):
    if name.startswith("test_"):
        try:
            f(); print("ok  ", name)
        except Exception as e:
            failed += 1; print("FAIL", name, str(e)[:400])
sys.exit(1 if failed else 0)
