#!/usr/bin/env python3
"""Copy the vanilla voice files used by Slop Multiple Marriages' own dialogue lines out of
Skyrim - Voices_en0.bsa and rename them to this plugin's lines.

usage: python copy_voices.py "<path>\\Skyrim - Voices_en0.bsa" voice_map.tsv <output folder>

Writes <output>\\Sound\\Voice\\SlopMultipleMarriages.esp\\<voice type>\\<Quest>_<Topic>_<INFO>_<n>.fuz
(quest EDID up to 10 characters, topic EDID up to 15, the INFO's FormID within the ESL as 00000xxx).
Stdlib only, unless the archive is compressed (then the lz4 package is used).
"""
import os
import re
import struct
import sys
import time
import wave

PLUGIN = "SlopMultipleMarriages.esp"
SAMPLES = ("00026B3E", "00075CA6", "00075CA4", "00041F7D")   # printed so the naming rule can be checked


class BSA:
    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.f.read(36)
        magic, ver, off, flags, nfold, nfile, lfold, lfile = struct.unpack("<4sIIIIIII", h[:32])
        if magic != b"BSA\0":
            raise SystemExit("not a BSA: %s" % path)
        self.ver, self.compressed, self.embed = ver, bool(flags & 0x4), bool(flags & 0x100)
        self.f.seek(off)
        counts = []
        for _ in range(nfold):
            if ver == 105:
                _h, cnt, _p, _o = struct.unpack("<QIIQ", self.f.read(24))
            else:
                _h, cnt, _o = struct.unpack("<QII", self.f.read(16))
            counts.append(cnt)
        recs = []
        for cnt in counts:
            ln = self.f.read(1)[0]
            folder = self.f.read(ln).rstrip(b"\0").decode("latin1")
            for _ in range(cnt):
                _h, size, foff = struct.unpack("<QII", self.f.read(16))
                recs.append((folder, size, foff))
        names = self.f.read(lfile).split(b"\0")
        self.entries = []
        for (folder, size, foff), fn in zip(recs, names):
            comp = self.compressed ^ bool(size & 0x40000000)
            self.entries.append((folder, fn.decode("latin1"), size & 0x3FFFFFFF, foff, comp))

    def read(self, e):
        _folder, _name, size, off, comp = e
        self.f.seek(off)
        data = self.f.read(size)
        if self.embed:
            data = data[1 + data[0]:]
        if comp:
            data = data[4:]
            if self.ver == 105:
                import lz4.frame
                data = lz4.frame.decompress(data)
            else:
                import zlib
                data = zlib.decompress(data)
        return data


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    bsa_path, map_path, out = sys.argv[1:]
    rows = []
    for line in open(map_path, encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        loc, quest, topic, van, _n = line.rstrip("\n").split("\t")
        rows.append((int(loc, 16), quest, topic, van.upper()))
    print("Reading archive index ...")
    t0 = time.time()
    bsa = BSA(bsa_path)
    print("  %d files in the archive (%.1f s)" % (len(bsa.entries), time.time() - t0))

    pat = re.compile(r"^(.*)_([0-9a-f]{8})_(\d+)\.fuz$", re.I)
    by_info = {}
    for e in bsa.entries:
        folder, name = e[0].lower(), e[1]
        if not folder.startswith("sound\\voice\\skyrim.esm\\") or not name.lower().endswith(".fuz"):
            continue
        m = pat.match(name)
        if m:
            by_info.setdefault(m.group(2).upper(), []).append((folder.rsplit("\\", 1)[1], int(m.group(3)), e))

    print("Vanilla file names for a few lines (naming check):")
    for s in SAMPLES:
        for vt, n, e in by_info.get(s, [])[:2]:
            print("  %s\\%s" % (vt, e[1]))

    jobs = []
    for loc, quest, topic, van in rows:
        for vt, n, e in by_info.get(van, []):
            name = "%s_%s_%08X_%d.fuz" % (quest[:10], topic[:15], loc, n)
            jobs.append((os.path.join(out, "Sound", "Voice", PLUGIN, vt, name), e))
    missing = [r for r in rows if r[3] not in by_info]
    total = sum(e[2] for _, e in jobs)
    print("%d voice files to write (%.1f MB) for %d lines; %d lines have no vanilla voice files"
          % (len(jobs), total / 1048576, len(rows), len(missing)))

    t0, done_bytes = time.time(), 0
    est_printed = False
    for i, (dst, e) in enumerate(jobs, 1):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(bsa.read(e))
        done_bytes += e[2]
        el = time.time() - t0
        if (not est_printed and el > 1.0) or i % 500 == 0 or i == len(jobs):
            est_printed = True
            rate = done_bytes / el if el > 0 else 0
            left = (total - done_bytes) / rate if rate else 0
            print("  %d/%d files, %.0f s elapsed, about %.0f s left" % (i, len(jobs), el, left))

    # Write a 4-second silent .wav for the Temple of Mara Messenger's forcegreet line so it stays readable
    # instead of flashing past without a voice file (MaleYoungEager matches WICourier template).
    silent_dst = os.path.join(out, "Sound", "Voice", PLUGIN, "MaleYoungEager", "SMMMsgQ_SMMMsgGreet_00000866_1.wav")
    stale_silent = os.path.join(out, "Sound", "Voice", PLUGIN, "MaleEvenToned", "SMMMsgQ_SMMMsgGreet_00000866_1.wav")
    if os.path.exists(stale_silent):
        os.remove(stale_silent)
    os.makedirs(os.path.dirname(silent_dst), exist_ok=True)
    with wave.open(silent_dst, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(22050)
        wf.writeframes(b"\x00\x00" * (22050 * 4))
    print("Wrote silent voice file: %s" % silent_dst)
    print("Done.")


if __name__ == "__main__":
    main()
