#!/usr/bin/env python3
"""Read Skyrim.esm + the English string tables and write tools/vanilla_marriage.json: the vanilla
marriage dialogue (text included), the wedding scene and the packages that Slop Multiple Marriages
copies into its own quests.

Usage: python extract_vanilla.py Skyrim.esm strings_dir
  strings_dir holds skyrim_english.strings / .dlstrings / .ilstrings (from Skyrim - Interface.bsa)
"""
import json
import os
import struct
import sys
import zlib

QUESTS = {0x00074793: "RM", 0x0007404E: "WED", 0x00021382: "FIN"}

# vanilla topic -> (key, mod quest, rule)
TOPICS = [
    (0x00026AF5, "RM_Hello", "COURT", "keep_rm_hello"),
    (0x00074DDB, "RM_CourtIntro", "COURT", None),
    (0x00074DDA, "RM_CourtYes", "COURT", None),
    (0x00074E25, "RM_CourtNo", "COURT", None),
    (0x00026AE7, "RM_TempleArrange", "COURT", None),
    (0x00075C9B, "WED_Line0", "WED", None),
    (0x0007478A, "WED_Line1", "WED", None),
    (0x00074789, "WED_Line2", "WED", None),
    (0x00074788, "WED_Line3", "WED", None),
    (0x00074787, "WED_Line4", "WED", None),
    (0x00074786, "WED_Line5", "WED", None),
    (0x00074785, "WED_LoverLine", "WED", None),
    (0x00075C9E, "WED_Vows", "WED", None),
    (0x00075C9D, "WED_VowsYes", "WED", None),
    (0x00075C9C, "WED_VowsNo", "WED", None),
    (0x00075CA1, "WED_Blocking", "WED", "keep_wed_blocking"),
    (0x0002137B, "FIN_Hello", "SPOUSE", None),
    (0x000C57DE, "FIN_Goodbye", "SPOUSE", None),
    (0x0002E118, "FIN_PostWedding", "SPOUSE", None),
    (0x000C57E5, "FIN_WedSolitude", "SPOUSE", None),
    (0x000C57E3, "FIN_WedWindhelm", "SPOUSE", None),
    (0x000C57E2, "FIN_WedMarkarth", "SPOUSE", None),
    (0x000C57E1, "FIN_WedRiften", "SPOUSE", None),
    (0x000C57E0, "FIN_WedWhiterun", "SPOUSE", None),
    (0x000C57DF, "FIN_WedSpouseHouse", "SPOUSE", None),
    (0x000C57EE, "FIN_HouseChoice", "SPOUSE", None),
    (0x000C57ED, "FIN_MoveSolitude", "SPOUSE", None),
    (0x000C57EB, "FIN_MoveWindhelm", "SPOUSE", None),
    (0x000C57EA, "FIN_MoveMarkarth", "SPOUSE", None),
    (0x000C57E9, "FIN_MoveRiften", "SPOUSE", None),
    (0x000C57E8, "FIN_MoveWhiterun", "SPOUSE", None),
    (0x000C57E7, "FIN_MoveSpouseHouse", "SPOUSE", None),
    (0x000C6446, "FIN_Cooking", "SPOUSE", None),
    (0x000D0651, "FIN_Store", "SPOUSE", None),
]
SCENE = 0x00074791
PACKAGES = {
    "PriestTravel": 0x00047A17, "LoverTravel": 0x00047A18, "PlayerTravel": 0x000FF7F0,
    "ForceGreet": 0x00047A1B, "GuestSitA": 0x000C5807, "GuestSitB": 0x000C5808, "Sandbox": 0x000BFB6B,
}


def load_strings(path, prefixed):
    d = open(path, "rb").read()
    n = struct.unpack_from("<I", d, 0)[0]
    base = 8 + n * 8
    out = {}
    for i in range(n):
        sid, off = struct.unpack_from("<II", d, 8 + i * 8)
        p = base + off
        if prefixed:
            ln = struct.unpack_from("<I", d, p)[0]
            s = d[p + 4:p + 4 + ln]
        else:
            s = d[p:d.index(b"\0", p)]
        out[sid] = s.rstrip(b"\0").decode("cp1252", "replace")
    return out


def load_esm(path):
    data = open(path, "rb").read()
    index, parent = {}, {}

    def walk(start, end, dial):
        i = start
        while i < end:
            if data[i:i + 4] == b"GRUP":
                size, label, gtype = struct.unpack_from("<I4si", data, i + 4)
                walk(i + 24, i + size, struct.unpack("<I", label)[0] if gtype == 7 else dial)
                i += size
            else:
                size, fid = struct.unpack_from("<I", data, i + 4)[0], struct.unpack_from("<I", data, i + 12)[0]
                index[fid] = i
                if data[i:i + 4] == b"INFO":
                    parent.setdefault(dial, []).append(fid)
                i += 24 + size

    walk(24 + struct.unpack_from("<I", data, 4)[0], len(data), None)
    return data, index, parent


def subrecords(buf):
    i, out, big = 0, [], None
    while i + 6 <= len(buf):
        t = buf[i:i + 4].decode("latin1")
        size = struct.unpack_from("<H", buf, i + 4)[0]
        i += 6
        if t == "XXXX":
            big = struct.unpack_from("<I", buf, i)[0]
            i += size
            continue
        if big is not None:
            size, big = big, None
        out.append((t, buf[i:i + size]))
        i += size
    return out


def ctda(raw):
    op, comp, func, p1, p2, runon, ref, p3 = struct.unpack("<B3xfH2xIIIIi", raw.ljust(32, b"\0"))
    return dict(raw=raw.hex(), op=op, comp=comp, func=func, p1=p1, p2=p2, runOn=runon, ref=ref)


def keep_rm_hello(conds):
    funcs = [(c["func"], c["p1"]) for c in conds]
    return (182, 0x000C891B) in funcs or any(c["func"] == 566 and c["p1"] == 0 for c in conds)


def keep_wed_blocking(conds):
    fiance = any(c["func"] == 566 and c["p1"] == 0 for c in conds) and any(c["func"] == 58 for c in conds)
    guests = any(c["func"] == 566 and c["p1"] == 2 for c in conds) and any(c["func"] == 59 and c["p2"] == 0x96 and c["comp"] == 0.0 for c in conds)
    return fiance or guests


def main():
    esm = sys.argv[1] if len(sys.argv) > 1 else "Skyrim.esm"
    sdir = sys.argv[2] if len(sys.argv) > 2 else "."
    S = load_strings(os.path.join(sdir, "skyrim_english.strings"), False)
    IL = load_strings(os.path.join(sdir, "skyrim_english.ilstrings"), True)
    text = lambda sid: IL.get(sid) or S.get(sid) or ""
    data, index, parent = load_esm(esm)

    def body(fid):
        off = index[fid]
        size, flags = struct.unpack_from("<II", data, off + 4)
        b = data[off + 24: off + 24 + size]
        return subrecords(zlib.decompress(b[4:]) if flags & 0x00040000 else b)

    def responses(fid):
        out, cur = [], None
        for st, sb in body(fid):
            if st == "TRDT":
                cur = dict(trdt=sb.hex(), text="", nam2="", nam3="")
                out.append(cur)
            elif st == "NAM1" and cur is not None:
                cur["text"] = text(struct.unpack("<I", sb)[0]) if len(sb) == 4 else sb.rstrip(b"\0").decode("cp1252")
            elif st == "NAM2" and cur is not None:
                cur["nam2"] = sb.rstrip(b"\0").decode("cp1252", "replace")
            elif st == "NAM3" and cur is not None:
                cur["nam3"] = sb.rstrip(b"\0").decode("cp1252", "replace")
        return out

    out = dict(source="Skyrim.esm", topics=[], branches={}, scene=None, packages={})
    for fid, key, mq, rule in TOPICS:
        t = dict(vanilla=fid, key=key, modQuest=mq, quest=None, branch=None, data=None, pnam=None, subtype=None, full="", infos=[])
        for st, sb in body(fid):
            if st == "QNAM": t["quest"] = QUESTS[struct.unpack("<I", sb)[0]]
            elif st == "BNAM": t["branch"] = struct.unpack("<I", sb)[0]
            elif st == "DATA": t["data"] = sb.hex()
            elif st == "PNAM": t["pnam"] = sb.hex()
            elif st == "SNAM": t["subtype"] = sb.decode("latin1")
            elif st == "FULL": t["full"] = text(struct.unpack("<I", sb)[0])
        for ifid in parent.get(fid, []):
            inf = dict(vanilla=ifid, enam="00000000", cnam="00", voice=ifid, choices=[], conds=[], prompt="", responses=[])
            shared = None
            for st, sb in body(ifid):
                if st == "ENAM": inf["enam"] = sb.hex()
                elif st == "CNAM": inf["cnam"] = sb.hex()
                elif st == "DNAM": shared = struct.unpack("<I", sb)[0]
                elif st == "TCLT": inf["choices"].append(struct.unpack("<I", sb)[0])
                elif st == "CTDA": inf["conds"].append(ctda(sb))
                elif st == "RNAM" and len(sb) == 4: inf["prompt"] = text(struct.unpack("<I", sb)[0])
            if rule and not globals()[rule](inf["conds"]):
                continue
            src = shared or ifid
            inf["voice"] = src
            inf["responses"] = responses(src)
            t["infos"].append(inf)
        if t["branch"] is not None and t["branch"] not in out["branches"]:
            b = dict(vanilla=t["branch"], dnam=0, tnam=0, start=None)
            for st, sb in body(t["branch"]):
                if st == "DNAM": b["dnam"] = struct.unpack("<I", sb)[0]
                elif st == "TNAM": b["tnam"] = struct.unpack("<I", sb)[0]
                elif st == "SNAM": b["start"] = struct.unpack("<I", sb)[0]
            out["branches"][t["branch"]] = b
        out["topics"].append(t)
    out["branches"] = list(out["branches"].values())
    out["scene"] = [[st, sb.hex()] for st, sb in body(SCENE) if st not in ("EDID", "VMAD")]
    for name, fid in PACKAGES.items():
        out["packages"][name] = [[st, sb.hex()] for st, sb in body(fid) if st not in ("EDID", "VMAD")]
    out["remarry_response"] = responses(0x00041F7D)       # Maramal: "Blessings of Mara upon you!"
    out["mgef_template"] = [[st, sb.hex()] for st, sb in body(0x000FEAD1)]   # VoiceCallDragonEffectEmpty (script, self)
    out["spel_template"] = [[st, sb.hex()] for st, sb in body(0x000C4DE1)]   # a lesser power
    dst = os.path.join(os.path.dirname(os.path.abspath(__file__)), "vanilla_marriage.json")
    with open(dst, "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    n_resp = sum(len(i["responses"]) for t in out["topics"] for i in t["infos"])
    print(f"wrote {dst}: {len(out['topics'])} topics, {sum(len(t['infos']) for t in out['topics'])} infos, {n_resp} responses")


if __name__ == "__main__":
    main()
