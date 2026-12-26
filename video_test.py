#!/usr/bin/env python3
"""Videos and pins of `play` on the Mac:  python3 video_test.py [-DOS=PATH_TO_PICOOS]     needs cc and ffmpeg"""
import array, os, re, subprocess, sys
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
    if video == OUT / "one.mp4": keys = keys if keys.startswith("none ") else "none " + keys  # no headphones: sound on the computer
    r = sh(OUT / "play_test", video, picture, OUT, words, keys)
    return r.stderr.decode()

def frames(log):
    return [int(n) for n in re.findall(r"^frames (\d+)", log, re.M)]

sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=20", "-ac", 2, "-c:a", "aac",
   "-b:a", "128k", "-frag_duration", "10000000", "-movflags", "+empty_moov+default_base_moof+global_sidx", "-f", "mp4", str(OUT / "one.mp4") + ".m4a")

sh("cc", "-O2", "-w", "-o", OUT / "aacdec", HERE / "aac_tool.c", "-lm")
REF = array.array("h", sh(OUT / "aacdec", str(OUT / "one.mp4") + ".m4a").stdout)

def heard(keys, words="cats"):
    r = sh(OUT / "play_test", OUT / "one.mp4", OUT / "cover.jpg", OUT, words, keys)
    pcm = array.array("h", r.stdout)
    return r.stderr.decode(), len(pcm) // 2, pcm

def test_a_video_is_heard_on_the_headphones_to_its_end():
    log, samples, pcm = heard("2000:enter 8000:shot 30000:count 100:q")
    assert 19 * 44100 < samples <= 21 * 44100 and max(pcm) > 2000, (samples, log)
    assert pcm == REF[:len(pcm)], "not the decoder's own output: %d" % next(i for i, (a, b) in enumerate(zip(pcm, REF)) if a != b)
    assert "mac snd" not in log and 500 < frames(log)[0] <= 600 and "end 0" in log, log

def test_aac_goes_to_the_headphones_as_it_is():
    """`bt aac on`: every frame of the file, in order, none decoded (the ring stands where the decoder's numbers do)"""
    got = OUT / "raw.bin"
    os.environ["AAC_RAW"] = str(got)
    try:
        log, samples, pcm = heard("2000:enter 8000:shot 30000:count 100:q")
    finally:
        del os.environ["AAC_RAW"]
    data, file, at, n = got.read_bytes(), Path(str(OUT / "one.mp4") + ".m4a").read_bytes(), 0, 0
    i = 0
    while i < len(data):
        size = data[i] << 8 | data[i + 1]
        at = file.index(data[i + 2:i + 2 + size], at) + size
        i, n = i + 2 + size, n + 1
    assert 19 * 44100 < n * 1024 <= 21 * 44100 and samples == n * 1024 and "no sound" not in log and "end 0" in log, (n, samples, log[-1500:])

def test_video_sound_pause_jump_and_volume():
    log, samples, pcm = heard("2000:enter 3000:sp 1000:count 3000:count 100:sp 2000:= 2000:l 3000:count 100:q")
    a, b, c = frames(log)[:3]
    assert a == b and c > b + 60 and "volume 30" in log and "from byte" in log and "mac snd" not in log, (a, b, c, log)
    assert samples > 8 * 44100 and max(pcm) > 2000, samples

def test_he_aac_sound_is_doubled_to_the_headphones():
    """itag 139: HE-AAC, whose 22.05 kHz core alone is decoded and doubled. afconvert is macOS's encoder"""
    wav, raw, he = OUT / "tone.wav", OUT / "he.m4a", Path(str(OUT / "one.mp4") + ".he.m4a")
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=20", "-ac", 2, wav)
    sh("afconvert", "-f", "m4af", "-d", "aach", "-b", 48000, wav, raw)
    sh("ffmpeg", "-y", "-v", "error", "-i", raw, "-c", "copy", "-frag_duration", "10000000", "-movflags",
       "+empty_moov+default_base_moof+global_sidx", "-f", "mp4", he)
    try:
        log, samples, pcm = heard("2000:enter 8000:shot 30000:count 100:q")
        assert "no sound" not in log and "mac snd" not in log and 19 * 44100 < samples <= 21 * 44100 and max(pcm) > 2000, (samples, log[-1500:])
        left = pcm[2 * 44100:2 * 44100 * 11:2]
        rises = sum(a < 0 <= b for a, b in zip(left, left[1:]))
        step = max(abs(a - b) for a, b in zip(left, left[1:]))
        assert 4350 < rises < 4450 and step < 600, ("10 s of 440 Hz", rises, step)
        log, samples, pcm = heard("2000:enter 3000:l 3000:count 100:q")
        assert "from byte" in log and samples > 3 * 44100 and "no sound" not in log, (samples, log[-1500:])
    finally:
        he.unlink()

def test_sound_and_picture_keep_up_over_a_slow_network():
    """200 ms round trip, a 250 kbit/s picture and HE-AAC sound (NET_RTT: play_test.c): the stats line says what waited"""
    fast, wav, raw = OUT / "fast.mp4", OUT / "tone.wav", OUT / "he.m4a"
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=256x144:rate=30:duration=20", "-c:v", "libx264",
       "-profile:v", "main", "-level", "1.2", "-pix_fmt", "yuv420p", "-b:v", "250k", "-minrate", "250k", "-maxrate", "250k", "-bufsize", "125k",
       "-x264-params", "ref=1:bframes=2:b-pyramid=0:weightp=0:nal-hrd=cbr", "-g", "60", "-movflags", "+empty_moov+default_base_moof+global_sidx+frag_keyframe", fast)
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=20", "-ac", 2, wav)
    sh("afconvert", "-f", "m4af", "-d", "aach", "-b", 48000, wav, raw)
    sh("ffmpeg", "-y", "-v", "error", "-i", raw, "-c", "copy", "-frag_duration", "10000000", "-movflags",
       "+empty_moov+default_base_moof+global_sidx", "-f", "mp4", str(fast) + ".he.m4a")
    Path(str(fast) + ".m4a").write_bytes(Path(str(OUT / "one.mp4") + ".m4a").read_bytes())
    r = subprocess.run([OUT / "play_test", fast, OUT / "cover.jpg", OUT, "cats", "2000:enter 34000:count 100:q"],
                       capture_output=True, timeout=200, env=dict(os.environ, NET_RTT="200", NET_KBS="100"))
    log, samples = r.stderr.decode(), len(r.stdout) // 4
    stats = [dict(zip(("ms", "nopic", "video", "asks"), map(int, m))) for m in re.findall(r"stats: ms (\d+) dry \d+ nopic (\d+) video (\d+) sound \d+ asks (\d+)", log)]
    ended = re.search(r"end 0 at (\d+)", log)
    print("\n".join(re.findall(r"^stats:.*", log, re.M)))
    assert not r.returncode and ended and samples > 19 * 44100 and len(stats) >= 3, (samples, log[-1500:])
    assert not sum(s["nopic"] for s in stats[1:-1]), ("the picture ran out", stats)
    assert min(s["video"] * 1000 / s["ms"] for s in stats[1:-1]) > 24000, ("bytes a second of picture", stats)

def test_a_still_stretch_does_not_stop_the_sound_on_a_slow_network():
    """12 s of almost no bytes, then a busy picture: the sound behind a piece of picture that cannot go on (turns_unstick)"""
    clip = OUT / "stillbusy.mp4"
    sh("ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "color=c=blue:size=256x144:rate=30:duration=12", "-f", "lavfi", "-i",
       "testsrc2=size=256x144:rate=30:duration=8", "-filter_complex", "[1:v]noise=alls=12:allf=t[n];[0:v][n]concat=n=2:v=1[v]", "-map", "[v]",
       "-c:v", "libx264", "-profile:v", "main", "-level", "1.2", "-pix_fmt", "yuv420p", "-b:v", "120k", "-maxrate", "300k", "-bufsize", "150k",
       "-x264-params", "ref=1:bframes=2:b-pyramid=0:weightp=0", "-g", "60", "-movflags", "+empty_moov+default_base_moof+global_sidx+frag_keyframe", clip)
    Path(str(clip) + ".m4a").write_bytes(Path(str(OUT / "one.mp4") + ".m4a").read_bytes())
    r = subprocess.run([OUT / "play_test", clip, OUT / "cover.jpg", OUT, "cats", "2000:enter 34000:count 100:q"],
                       capture_output=True, timeout=200, env=dict(os.environ, NET_RTT="200", NET_KBS="100"))
    log, samples = r.stderr.decode(), len(r.stdout) // 4
    assert not r.returncode and "no sound" not in log and samples > 19 * 44100, (samples, log[-1500:])

def test_headphones_that_go_away_leave_the_picture_playing():
    log, samples, _ = heard("2000:enter 4000:gone 4000:count 30000:count 100:q")
    a, b = frames(log)[:2]
    assert 44100 < samples < 8 * 44100 and "mac snd" in log and b >= a > 150 and b > 500, (samples, a, b, log[-1500:])

def test_a_sound_file_that_is_none_leaves_the_picture_playing():
    bad = OUT / "nosound.mp4"
    bad.write_bytes((OUT / "one.mp4").read_bytes())
    Path(str(bad) + ".m4a").write_bytes(b"\0\0\0\4junk" * 100)
    r = sh(OUT / "play_test", bad, OUT / "cover.jpg", OUT, "cats", "2000:enter 30000:count 100:q")
    log = r.stderr.decode()
    assert "mac snd" in log and frames(log)[0] > 500 and not r.stdout, log[-1500:]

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
