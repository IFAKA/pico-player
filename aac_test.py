#!/usr/bin/env python3
"""aac.h against ffmpeg's decoder, on the Mac:  python3 aac_test.py [NAME...]
Needs cc, ffmpeg and afconvert. Clips are made in build/aac. Without PNS the difference must be under -80 dB of full
scale; with PNS (random noise) the energy of each frequency band must agree. `fuzz` alone takes a count:  aac_test.py fuzz=100000"""
import array, cmath, math, random, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "build" / "aac"
RATES = {48000: 3, 44100: 4, 32000: 5, 24000: 6, 22050: 7}
NSWB = {3: (49, 14), 4: (49, 14), 5: (51, 14), 6: (47, 15), 7: (47, 15)}  # bands: long window, short window
HITS = {}

def sh(*cmd, data=None):
    r = subprocess.run([str(c) for c in cmd], input=data, capture_output=True)
    if r.returncode:
        raise SystemExit("FAILED: %s\n%s" % (" ".join(map(str, cmd)), r.stderr.decode(errors="replace")[-3000:]))
    return r

def build(name, *flags):
    exe = OUT / name
    sh("cc", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wdouble-promotion", *flags, "-o", exe,
       HERE / ("aac_fuzz.c" if name == "fuzz" else "aac_tool.c"))
    return exe

def ours(path):
    r = sh(OUT / "aacdec", path)
    text = r.stderr.decode()
    for name, n in re.findall(r"(\w+)=(\d+)", text):
        HITS[name] = HITS.get(name, 0) + int(n)
    frames, bad = map(int, re.search(r"frames (\d+) bad (\d+)", text).groups())
    assert frames and not bad, "%s: %d of %d frames refused" % (path.name, bad, frames)
    return array.array("h", r.stdout)

def theirs(path):
    return array.array("h", sh("ffmpeg", "-v", "error", "-i", path, "-f", "s16le", "-").stdout)

def difference(path):
    """dB of full scale between our samples and ffmpeg's"""
    a, b = ours(path), theirs(path)
    assert len(a) == len(b), "%s: %d samples, ffmpeg %d" % (path.name, len(a), len(b))
    assert max(map(abs, b)) > 100 or "silence" in path.name, path.name + ": the clip is silent"
    e = sum((x - y) * (x - y) for x, y in zip(a, b)) / len(a)
    return 10 * math.log10(e / 32768 ** 2 + 1e-20)

def exact(path, worst):
    d = difference(path)
    assert d < -80, "%s: %.1f dB" % (path.name, d)
    return max(d, worst)

# ---- streams made here, so that every table entry and tool is met: judged by ffmpeg like the others ----
def tables():
    text = (HERE / "aac.h").read_text()
    def numbers(name):
        body = re.search(name + r"\[[^=]*=\{(.*?)\};", text, re.S).group(1)
        return [int(x) for x in re.findall(r"\d+", re.sub(r"/\*.*?\*/", "", body, flags=re.S))]
    counts, start, sym, sym11 = numbers("hcount"), numbers("hstart"), numbers("hsym"), numbers("hsym11")
    books = []
    for b in range(12):
        code, index, book = 0, 0 if b == 11 else start[b], {}
        for length in range(1, 20):
            for _ in range(counts[b * 19 + length - 1]):
                book[sym11[index] if b == 11 else sym[index]] = format(code, "0%db" % length)
                code, index = code + 1, index + 1
            code <<= 1
        books.append(book)
    return books

class Bits:
    def __init__(self): self.s = []
    def put(self, value, n):
        assert 0 <= value < 1 << n, (value, n)
        if n: self.s.append(format(value, "0%db" % n))
    def raw(self, text): self.s.append(text)
    def bytes(self):
        t = "".join(self.s)
        t += "0" * (-len(t) % 8)
        return int(t, 2).to_bytes(len(t) // 8, "big")

def adts(payload, rate, channels):
    h = Bits()
    for v, n in ((0xFFF, 12), (1, 4), (1, 2), (RATES[rate], 4), (0, 1), (channels, 3), (0, 4), (len(payload) + 7, 13), (0x7FF, 11), (0, 2)):
        h.put(v, n)
    assert len(payload) + 7 < 8192
    return h.bytes() + payload

LINES = {}  # (rate index, short) -> band starts, read from aac.h
def band_tables():
    text = (HERE / "aac.h").read_text()
    t = {n: [int(x) for x in re.findall(r"\d+", b)] for n, b in re.findall(r"(swb_\w+)\[\d+\]=\{(.*?)\};", text, re.S)}
    for r, (lo, sh_) in {3: ("swb_48", "swb_48s"), 4: ("swb_48", "swb_48s"), 5: ("swb_32", "swb_48s"),
                         6: ("swb_24", "swb_24s"), 7: ("swb_24", "swb_24s")}.items():
        LINES[r, False], LINES[r, True] = t[lo], t[sh_]

def huff(books, b, sym):
    return books[b][sym]

def spectral(books, w, book, values):
    """one codeword with its signs and escapes; values: 4 or 2 quantized lines"""
    if book < 3: s = sum((v + 1) * m for v, m in zip(values, (27, 9, 3, 1)))
    elif book < 5: s = sum(abs(v) * m for v, m in zip(values, (27, 9, 3, 1)))
    elif book < 7: s = (values[0] + 4) * 9 + values[1] + 4
    else: s = min(abs(values[0]), 16 if book == 11 else 99) * {7: 8, 8: 8, 9: 13, 10: 13, 11: 17}[book] + min(abs(values[1]), 16 if book == 11 else 99)
    w.raw(huff(books, book, s))
    if book in (3, 4) or book >= 7:
        for v in values:
            if v: w.put(v < 0, 1)
    if book == 11:
        for v in values:
            if abs(v) >= 16:
                n = abs(v).bit_length() - 1
                w.raw("1" * (n - 4) + "0")
                w.put(abs(v) - (1 << n), n)

class Channel:
    """what one individual_channel_stream says; bands[g][k] = (book, scale factor / position / noise level)"""
    def __init__(self, seq=0, shape=0, glen=(1,), bands=(()), gain=120):
        self.seq, self.shape, self.glen, self.bands, self.gain = seq, shape, list(glen), bands, gain
        self.values, self.pulse, self.tns = {}, None, None

    def info(self, w):
        w.put(0, 1); w.put(self.seq, 2); w.put(self.shape, 1)
        n = len(self.bands[0])
        if self.seq == 2:
            w.put(n, 4)
            for g in self.glen:
                w.raw("1" * (g - 1) + "0")
            w.s[-1] = w.s[-1][:-1]  # seven bits: no break after the last window
        else:
            w.put(n, 6); w.put(0, 1)

    def body(self, books, w, rate, common):
        short = self.seq == 2
        w.put(self.gain, 8)
        if not common: self.info(w)
        bits = 3 if short else 5
        esc = (1 << bits) - 1
        for bands in self.bands:  # sections
            k = 0
            while k < len(bands):
                n = 1
                while k + n < len(bands) and bands[k + n][0] == bands[k][0]: n += 1
                w.put(bands[k][0], 4)
                left = n
                while left >= esc:
                    w.put(esc, bits); left -= esc
                w.put(left, bits)
                k += n
        sf, pos, noise, first = self.gain, 0, self.gain - 90, True
        for bands in self.bands:
            for book, v in bands:
                if not book: continue
                if book == 13 and first:
                    w.put(v - noise + 256, 9); noise, first = v, False
                elif book == 13: w.raw(huff(books, 0, v - noise + 60)); noise = v
                elif book >= 14: w.raw(huff(books, 0, v - pos + 60)); pos = v
                else: w.raw(huff(books, 0, v - sf + 60)); sf = v
        w.put(self.pulse is not None, 1)
        if self.pulse:
            start, list_ = self.pulse
            w.put(len(list_) - 1, 2); w.put(start, 6)
            for off, amp in list_:
                w.put(off, 5); w.put(amp, 4)
        w.put(self.tns is not None, 1)
        if self.tns:  # one list per window: (coef_res, [(length, order, down, compress, coefs)])
            for res, filters in self.tns:
                w.put(len(filters), 1 if short else 2)
                if not filters: continue
                w.put(res, 1)
                for length, order, down, compress, coefs in filters:
                    w.put(length, 4 if short else 6); w.put(order, 3 if short else 5)
                    if not order: continue
                    w.put(down, 1); w.put(compress, 1)
                    for c in coefs: w.put(c, 3 + res - compress)
        w.put(0, 1)
        swb = LINES[RATES[rate], short]
        win = 0
        for g, bands in enumerate(self.bands):
            for k, (book, _) in enumerate(bands):
                if not 0 < book < 12: continue
                for i in range(win, win + self.glen[g]):
                    dim = 4 if book < 5 else 2
                    for j in range(swb[k], swb[k + 1], dim):
                        spectral(books, w, book, self.values[i, k][j - swb[k]:j - swb[k] + dim])
            win += self.glen[g]

LAV = {1: 1, 2: 1, 3: 2, 4: 2, 5: 4, 6: 4, 7: 7, 8: 7, 9: 12, 10: 12, 11: 15}

def fill(rnd, ch, rate, big=0.0, limit=None):
    """random lines for every coded band"""
    swb = LINES[RATES[rate], ch.seq == 2]
    win = 0
    for g, bands in enumerate(ch.bands):
        for k, (book, _) in enumerate(bands):
            if not 0 < book < 12: continue
            for i in range(win, win + ch.glen[g]):
                top = limit or LAV[book]
                lo = -top if book not in (3, 4) else -top
                v = [rnd.randint(lo, top) if rnd.random() < 0.6 else 0 for _ in range(swb[k + 1] - swb[k])]
                if book == 11 and big:
                    v = [rnd.choice((-1, 1)) * rnd.randint(16, int(16 * 2 ** rnd.uniform(0, 9)) - 1 or 16) if rnd.random() < big else x for x in v]
                ch.values[i, k] = v
        win += ch.glen[g]

def element(books, rate, chans, common=False, mask=0, used=()):
    w = Bits()
    if len(chans) == 1:
        w.put(0, 3); w.put(0, 4)
        chans[0].body(books, w, rate, False)
    else:
        w.put(1, 3); w.put(0, 4); w.put(common, 1)
        if common:
            chans[0].info(w); w.put(mask, 2)
            if mask == 1:
                for u in used: w.put(u, 1)
        for c in chans: c.body(books, w, rate, common)
    w.put(7, 3)
    return adts(w.bytes(), rate, len(chans))

def write(name, frames):
    p = OUT / (name + ".aac")
    p.write_bytes(b"".join(frames))
    return p

def test_books():
    """every entry of every code book, every scale factor step, every escape length"""
    books, rnd, frames = tables(), random.Random(1), []
    for book in range(1, 12):
        syms = sorted(books[book])
        dim = 4 if book < 5 else 2
        words = []
        for s in syms:
            if book < 3: v = [s // 27 - 1, s // 9 % 3 - 1, s // 3 % 3 - 1, s % 3 - 1]
            elif book < 5: v = [s // 27, s // 9 % 3, s // 3 % 3, s % 3]
            elif book < 7: v = [s // 9 - 4, s % 9 - 4]
            else:
                m = {7: 8, 8: 8, 9: 13, 10: 13, 11: 17}[book]
                v = [s // m, s % m]
            if book in (3, 4) or book >= 7: v = [x * rnd.choice((-1, 1)) for x in v]
            words.append(v)
        if book == 11:
            words += [[s * ((1 << n) + rnd.randrange(1 << n)), -s * ((1 << (n + 1)) - 1)] for n in range(4, 13) for s in (1, -1)]
        room = LINES[4, False][40]
        for at in range(0, len(words), room // dim):
            lines = sum(words[at:at + room // dim], [])
            lines += [0] * (room - len(lines))
            c = Channel(bands=[[(book, 112 if book == 11 else 152)] * 40], gain=112 if book == 11 else 152)
            for k in range(40):
                c.values[0, k] = lines[LINES[4, False][k]:LINES[4, False][k + 1]]
            frames.append(element(books, 44100, [c]))
    for d in range(121):  # each step: from a factor that keeps the result inside 80..200
        first = 170 if d < 60 else 110
        c = Channel(bands=[[(1, first), (1, first + d - 60)]], gain=first)
        c.values = {(0, 0): [1 if d < 60 else 0, 0, 0, 0], (0, 1): [1 if d >= 40 and d < 80 else 0, 0, 0, 0]}
        frames.append(element(books, 44100, [c]))
    return exact(write("made_books", frames), -999)

def random_channel(rnd, rate, seq, shape, books_allowed=range(12), gain=None, glen=None):
    short = seq == 2
    if short and glen is None:
        glen, left = [], 8
        while left:
            glen.append(rnd.randint(1, left)); left -= glen[-1]
    nswb = NSWB[RATES[rate]][short]
    gain = gain or rnd.randint(136, 148)
    sfb = rnd.choice((nswb, nswb, rnd.randint(1, nswb)))
    groups = glen or [1]
    bands = []
    for _ in groups:
        row, k = [], 0
        while k < sfb:
            b = rnd.choice(list(books_allowed))
            for _ in range(min(rnd.randint(1, 40), sfb - k)):
                row.append((b, gain + rnd.randint(-8, 8) if 0 < b < 12 else 0)); k += 1
        bands.append(row)
    c = Channel(seq, shape, groups, bands, gain)
    fill(rnd, c, rate, limit=None)
    return c

def test_windows():
    """the four window sequences with both shapes, any grouping, the band tables of every rate"""
    books, worst = tables(), -999
    for rate in RATES:
        rnd, frames, seq = random.Random(rate), [], 0
        for _ in range(60):
            seq = rnd.choice((0, 1)) if seq in (0, 3) else rnd.choice((2, 3))
            frames.append(element(books, rate, [random_channel(rnd, rate, seq, rnd.randint(0, 1))]))
        worst = exact(write("made_windows_%d" % rate, frames), worst)
    return worst

def test_pulse():
    books, rnd, frames = tables(), random.Random(3), []
    for _ in range(40):
        c = random_channel(rnd, 44100, 0, 0, books_allowed=(1, 5, 9, 11), gain=140)
        start = rnd.randrange(30)
        c.bands = [(c.bands[0] * 49)[:49]]  # pulses above the last coded band mean nothing
        c.gain = c.bands[0][0][1]
        fill(rnd, c, 44100)
        c.pulse = (start, [(rnd.randrange(32), rnd.randrange(16)) for _ in range(rnd.randint(1, 4))])
        frames.append(element(books, 44100, [c]))
    return exact(write("made_pulse", frames), -999)

def test_tns():
    """every filter shape: both resolutions, compressed or not, both directions, long and short windows"""
    books, worst = tables(), -999
    for rate in (48000, 32000, 22050):
        rnd, frames, seq = random.Random(rate + 4), [], 0
        for _ in range(80):
            seq = rnd.choice((0, 1)) if seq in (0, 3) else rnd.choice((2, 3))
            c = random_channel(rnd, rate, seq, rnd.randint(0, 1), books_allowed=(1, 2, 5), gain=136)
            short = seq == 2
            c.tns = []
            for _ in range(8 if short else 1):
                res, filters = rnd.randint(0, 1), []
                for _ in range(rnd.randint(0, 1 if short else 3)):
                    order, compress = rnd.randint(0, 7 if short else 12), rnd.randint(0, 1)
                    bits = 3 + res - compress
                    # a long filter with large coefficients rings far past full scale, where only rounding is compared
                    some = range(1 << bits) if order <= 2 else (0, 1, (1 << bits) - 1)
                    filters.append((rnd.randrange(16 if short else 40), order, rnd.randint(0, 1), compress,
                                    [rnd.choice(some) for _ in range(order)]))
                c.tns.append((res, filters))
            frames.append(element(books, rate, [c]))
        worst = exact(write("made_tns_%d" % rate, frames), worst)
    return worst

def test_stereo():
    """mid/side and both intensity directions, with every mask kind; also two separate windows in one pair"""
    books, rnd, frames, seq = tables(), random.Random(5), [], 0
    for _ in range(120):
        seq = rnd.choice((0, 1)) if seq in (0, 3) else rnd.choice((2, 3))
        shape = rnd.randint(0, 1)
        l = random_channel(rnd, 44100, seq, shape, gain=140)
        if rnd.random() < 0.2:
            frames.append(element(books, 44100, [l, random_channel(rnd, 44100, seq, shape)], common=False))
            continue
        sfb, mask = len(l.bands[0]), rnd.randint(0, 2)
        r = Channel(seq, shape, l.glen, [], 140)
        r.bands = [[(b, 140 + rnd.randint(-8, 8) if 0 < b < 12 else rnd.randint(-10, 10) if b else 0)
                    for b in (rnd.choice((0, 1, 5, 11, 14, 15)) for _ in range(sfb))] for _ in l.glen]
        fill(rnd, r, 44100)
        frames.append(element(books, 44100, [l, r], True, mask, [rnd.randint(0, 1) for _ in range(sfb * len(l.glen))]))
    return exact(write("made_stereo", frames), -999)

def fft(x):
    if len(x) == 1:
        return x
    a, b = fft(x[0::2]), fft(x[1::2])
    t = [cmath.exp(-2j * math.pi * k / len(x)) * b[k] for k in range(len(b))]
    return [a[k] + t[k] for k in range(len(a))] + [a[k] - t[k] for k in range(len(a))]

EDGES = (0, 4, 8, 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512)
def band_energies(samples):
    e = [1e-9] * (len(EDGES) - 1)
    for at in range(0, len(samples) - 1023, 1024):
        s = fft([samples[at + n] * (0.5 - 0.5 * math.cos(2 * math.pi * n / 1024)) for n in range(1024)])
        for i in range(len(e)):
            e[i] += sum(abs(s[k]) ** 2 for k in range(EDGES[i], EDGES[i + 1]))
    return e

def same_energy(path, tolerance):
    a, b = ours(path), theirs(path)
    assert len(a) == len(b), path.name
    head = path.read_bytes()[:4]
    channels, worst = (head[2] & 1) << 2 | head[3] >> 6, 0
    for ch in range(channels):
        for x, y in zip(band_energies(a[ch::channels]), band_energies(b[ch::channels])):
            if y > 1e4:
                worst = max(worst, abs(10 * math.log10(x / y)))
    assert worst < tolerance, "%s: a band is off by %.2f dB" % (path.name, worst)
    return worst

def test_pns():
    """noise bands: the same energy as ffmpeg's in every band; a pair with M/S set gets the same noise in both"""
    books, worst = tables(), 0
    for name, seqs in (("long", (0,)), ("short", (1, 2, 3, 0))):
        rnd, frames = random.Random(6), []
        for i in range(100):
            seq = seqs[i % len(seqs)]
            l = random_channel(rnd, 44100, seq, 0, books_allowed=(13,), gain=120, glen=[3, 5] if seq == 2 else None)
            l.bands = [[(13, 60)] * NSWB[4][seq == 2] for _ in l.glen]
            r = Channel(seq, 0, l.glen, l.bands, 120)
            frames.append(element(books, 44100, [l, r], True, 2 * (i & 1)))
        path = write("made_pns_" + name, frames)
        worst = max(worst, same_energy(path, 1.0))
        if name == "long":  # frames 1, 3, ... have the mask set: left and right are one noise there
            a = ours(path)
            pair = a[2 * 1024 * 1:2 * 1024 * 2]
            assert pair[::2] != array.array("h", [0]) * 1024, "noise is silent"
    frames, rnd = [], random.Random(7)
    for i in range(3):
        l = Channel(bands=[[(13, 60)] * 49], gain=120)
        frames.append(element(books, 44100, [l, l], True, 2))
    a = ours(write("made_pns_pair", frames))
    assert a[::2] == a[1::2] and any(a), "M/S on noise bands must give both channels the same noise"
    return worst

# ---- streams from the two encoders ----
SOURCES = {
    "sweep": "aevalsrc='0.6*sin(2*PI*(50*t+1500*t*t))':s=%d",
    "noise": "anoisesrc=sample_rate=%d:amplitude=0.4:seed=1",
    "clicks": "aevalsrc='0.9*lt(mod(t,0.21),0.002)*sin(2*PI*3000*t)+0.01*sin(2*PI*200*t)':s=%d",
    "silence": "aevalsrc=0:s=%d",
    "speech": "aevalsrc='(0.3*sin(2*PI*140*t)+0.2*sin(2*PI*700*t)+0.1*sin(2*PI*2300*t))*gt(sin(2*PI*3*t),0)+0.05*random(0)*lt(mod(t,0.37),0.05)':s=%d",
    "panned": "aevalsrc='0.5*sin(2*PI*330*t)*lt(mod(t,0.8),0.4)|0.5*sin(2*PI*5000*t)*gte(mod(t,0.8),0.4)+0.2*random(0)*lt(mod(t,0.3),0.01)':s=%d",
    "wide": "aevalsrc='0.3*sin(2*PI*440*t)+0.1*random(0)|0.3*sin(2*PI*440*t)+0.1*random(1)':s=%d",
}

def clip(source, rate, seconds=1.0):
    wav = OUT / ("%s_%d.wav" % (source, rate))
    sh("ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", SOURCES[source] % rate, "-t", seconds, wav)
    return wav

def encode(name, wav, *flags):
    p = OUT / (name + ".aac")
    sh("ffmpeg", "-v", "error", "-y", "-i", wav, "-c:a", "aac", *flags, "-f", "adts", p)
    return p

def test_ffmpeg():
    worst = -999
    for source in SOURCES:
        wav = clip(source, 44100)
        for i, flags in enumerate((("-b:a", "64k", "-aac_coder", "twoloop"), ("-b:a", "128k", "-aac_coder", "fast"),
                                   ("-b:a", "192k", "-aac_ms", "1", "-aac_is", "1", "-aac_tns", "1"))):
            worst = exact(encode("ff_%s_%d" % (source, i), wav, "-aac_pns", "0", *flags), worst)
    for rate in (48000, 32000, 24000, 22050):
        worst = exact(encode("ff_rate_%d" % rate, clip("speech", rate), "-aac_pns", "0", "-b:a", "96k"), worst)
    return worst

def test_apple():
    worst = -999
    for source in ("sweep", "noise", "clicks", "speech", "panned", "wide"):
        wav = clip(source, 44100)
        for channels in (1, 2):
            p = OUT / ("apple_%s_%d.aac" % (source, channels))
            sh("afconvert", "-f", "adts", "-d", "aac", "-c", channels, "-b", 96000 * channels, wav, p)
            worst = exact(p, worst)
    return worst

def test_encoder_pns():
    worst = 0
    for source in ("noise", "wide"):
        p = encode("ff_pns_" + source, clip(source, 44100, 2), "-b:a", "64k", "-aac_pns", "1", "-aac_is", "1", "-aac_ms", "1")
        worst = max(worst, same_energy(p, 1.5))
    return worst

def test_m4a():
    """the three ways a fragmented file is laid out give the samples of the plain stream"""
    src = OUT / "song.m4a"
    sh("ffmpeg", "-v", "error", "-y", "-i", clip("panned", 44100, 4), "-c:a", "aac", "-b:a", "128k", "-aac_pns", "0", src)
    plain = OUT / "song.aac"
    sh("ffmpeg", "-v", "error", "-y", "-i", src, "-c", "copy", plain)
    want = ours(plain)
    for i, flags in enumerate((("frag_keyframe+empty_moov+default_base_moof+global_sidx", 2000000), ("dash", 1000000), ("empty_moov+delay_moov", 500000))):
        p = OUT / ("frag%d.m4a" % i)
        sh("ffmpeg", "-v", "error", "-y", "-i", src, "-c", "copy", "-movflags", flags[0], "-frag_duration", flags[1], "-f", "mp4", p)
        assert ours(p) == want, p.name
    return len(want)

def test_fuzz(count=3000):
    """broken frames, configs and files under the sanitizers"""
    seeds = sorted(OUT.glob("*.aac"))
    assert seeds and (OUT / "frag0.m4a").exists()
    exe = build("fuzz", "-fsanitize=address,undefined,float-cast-overflow", "-fno-sanitize-recover=all", "-g")
    r = sh(exe, count, OUT / "frag0.m4a", *seeds[::max(1, len(seeds) // 24)])
    return r.stdout.decode().strip()

NEEDED = ["book%d" % i for i in (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 14, 15)] + \
    "seq0 seq1 seq2 seq3 sine kbd pulse tns ms grouped escape pnspair".split()

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    band_tables()
    build("aacdec", "-DAAC_COUNT")
    want = sys.argv[1:]
    for name, f in list(globals().items()):
        if not name.startswith("test_") or (want and not any(w.split("=")[0] == name[5:] for w in want)):
            continue
        n = [int(w.split("=")[1]) for w in want if w.startswith(name[5:] + "=")]
        result = f(*n)
        print("ok %-12s %s" % (name[5:], "%.2f" % result if isinstance(result, float) else result), flush=True)
    if not want:
        missed = [n for n in NEEDED if not HITS.get(n)]
        assert not missed, "never met: %s" % missed
        print("ok every code book, window and tool was met:", " ".join("%s=%d" % (n, HITS[n]) for n in NEEDED))

if __name__ == "__main__":
    main()
