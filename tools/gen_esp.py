#!/usr/bin/env python3
"""Generate SlopMultipleMarriages.esp (Skyrim SE, ESL-flagged, non-localized) + .seq, src/DialogueMap.inl
for the DLL and tools/voice_map.tsv for the voice-file copier (tools/copy_voices.py). Stdlib only.

2.0: the plugin holds its own copies of the vanilla marriage dialogue (text in the plugin, voice files
copied from Skyrim - Voices_en0.bsa and renamed to this plugin's lines), its own wedding quest with
the same alias layout as RelationshipMarriageWedding, a copy of the vanilla ceremony scene and its
packages pointed at that quest's aliases, and the "Mark Wedding Venue" lesser power. The first marriage
stays vanilla; these lines only open up once the vanilla marriage is used (globals set by the DLL).
"""
import json
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(HERE, "..", "dist")
PLUGIN = "SlopMultipleMarriages.esp"
ESP_PATH = os.path.join(OUT_DIR, PLUGIN)
SEQ_PATH = os.path.join(OUT_DIR, "Seq", "SlopMultipleMarriages.seq")
MAP_PATH = os.path.join(HERE, "..", "src", "DialogueMap.inl")
VOICE_MAP = os.path.join(HERE, "voice_map.tsv")

FORM_VERSION = 44
TES4_FLAGS = 0x200          # ESL


def L(n): return 0x01000000 | n     # own record (file index 1: one master)


ID = dict(
    FACT_Spouse=L(0x800), FACT_MealReady=L(0x801), FACT_IncomeReady=L(0x802),
    GLOB_Enabled=L(0x804), QUST_Court=L(0x805),
    FACT_Fiance=L(0x806), FACT_Asked=L(0x807), FACT_Newlywed=L(0x808),
    GLOB_HasFiance=L(0x809), GLOB_Scheduled=L(0x80A),
    PACK_StayHere=L(0x80F), FACT_Guest=L(0x810), QUST_Wed=L(0x811),
    GLOB_CanRemarry=L(0x812), GLOB_Price=L(0x813), GLOB_Permission=L(0x814), FACT_VanillaSpouse=L(0x815),
    GLOB_OwnBreezehome=L(0x816), GLOB_OwnHoneyside=L(0x817), GLOB_OwnProudspire=L(0x818),
    GLOB_OwnVlindrel=L(0x819), GLOB_OwnHjerim=L(0x81A), GLOB_HasAnnulmentDebt=L(0x81B),
    GLOB_WedPhase=L(0x81C),
    SCEN_Wedding=L(0x820), PACK_PriestTravel=L(0x821), PACK_LoverTravel=L(0x822), PACK_PlayerTravel=L(0x823),
    PACK_ForceGreet=L(0x824), PACK_GuestA=L(0x825), PACK_GuestB=L(0x826),
    PACK_GuestStandA=L(0x827), PACK_GuestStandB=L(0x828), PACK_FollowerWait=L(0x829),
    PACK_PriestScene=L(0x82A), PACK_LoverScene=L(0x82B),
    MGEF_Venue=L(0x830), SPEL_Venue=L(0x831), BOOK_Annulment=L(0x832), BOOK_ThugContract=L(0x833),
    DIAL_Remarry=L(0x840), DLBR_Remarry=L(0x841), INFO_Remarry=L(0x842),     # 0x842-0x84C: one per price tier
    DIAL_Divorce=L(0x850), DLBR_Divorce=L(0x851), INFO_Divorce=L(0x852),
    DIAL_DivorceYes=L(0x853), INFO_DivorceYes=L(0x854),
    DIAL_DivorceNo=L(0x855), INFO_DivorceNo=L(0x856),
    DIAL_PayAnnulment=L(0x857), DLBR_PayAnnulment=L(0x858), INFO_PayAnnulment=L(0x859),
    NPC_Messenger=L(0x860), QUST_Messenger=L(0x861),
    PACK_MessengerFG=L(0x862), PACK_MessengerLeave=L(0x863),
    DIAL_MessengerGreet=L(0x864), DLBR_Messenger=L(0x865), INFO_MessengerGreet=L(0x866),
    DIAL_MessengerBye=L(0x867), INFO_MessengerBye=L(0x868),
    DIAL_MessengerIdle=L(0x869), INFO_MessengerIdle=L(0x86A),
)
BRANCH_BASE, TOPIC_BASE, INFO_BASE = 0x900, 0x940, 0xA00
REMARRY_TIERS = 10

# Skyrim.esm forms
MARAMAL = 0x0001335B
GOLD = 0x0000000F
FACT_EXCLUDED = 0x00047A01
FACT_PLAYER_MARRIED = 0x000C6472
FACT_ASKED = 0x000FF7F3
FACT_COURTING = 0x0007431A
FACT_JOB_MERCHANT = 0x00051596
GLOB_GOLD_EARNED = 0x000D065B
Q_RM, Q_WED, Q_FIN = 0x00074793, 0x0007404E, 0x00021382
V_SCENE = 0x00074791
MARAMAL_BLESSING = 0x00041F7D        # "Blessings of Mara upon you!" (voiced, Maramal)
WICOURIER_GREET_INFO = 0x00039F79    # "I've been looking for you. Got something I'm supposed to deliver - your hands only."
WICOURIER_BYE_INFO = 0x00039F81      # "Looks like that's it. Got to go."
WICOURIER_IDLE_INFO = 0x00039F7A     # "Nope, sorry. Nothing."
TEMPLE_CELL = 0x00016BD7
WICOURIER_NPC = 0x00039F83           # WICourier NPC_ BaseID (template for Temple of Mara Messenger)
KNOWN_REFR_IDS = {0x00039FB7}        # WICourierRef (REFR; must never be used as NPC_ TPLT)
KNOWN_NPC_TEMPLATES = {WICOURIER_NPC}
RACE_NORD = 0x00013746
CLASS_CITIZEN = 0x00013176
VOICE_MALE_YOUNG_EAGER = 0x00013AD1  # MaleYoungEager (matches WICourier template)

F_GetDistance, F_GetItemCount, F_GetQuestRunning, F_GetStage, F_GetStageDone = 1, 47, 56, 58, 59
F_GetInCell, F_GetInFaction, F_GetIsID, F_GetGlobalValue = 67, 71, 72, 74
F_GetIsAliasRef, F_GetVMQuestVariable = 566, 629
EQ, NE, GT, GE, LT, LE = range(6)
CTDA_FUNC, CTDA_P1, CTDA_P2 = 8, 12, 16      # byte offsets in a CTDA (layout <B3xfH2xIIIIi)

# Wedding quest aliases (0-15 match RelationshipMarriageWedding, so the copied scene and lines work as-is)
A_LOVER, A_OFFICIANT, A_PLAYER, A_CENTER = 0, 1, 14, 15
A_OFF_MARK, A_LOVER_MARK, A_SIDE_A, A_SIDE_B, A_PLAYER_SPOT = 16, 17, 18, 19, 20
WITNESS_A, WITNESS_B = (2, 4, 5), (6, 7, 8)
GUEST_FIRST, GUEST_COUNT = 21, 40
FOLLOWER_WAIT_FIRST, FOLLOWER_WAIT_COUNT = GUEST_FIRST + GUEST_COUNT, 16
# stages of SMM_WeddingQuest
ST_ENGAGED, ST_ARRANGED, ST_DAY, ST_VOWS, ST_MARRIED, ST_WALKOUT, ST_DONE = 0, 10, 20, 30, 100, 150, 200

HOUSE_GLOB = {"Solitude": "GLOB_OwnProudspire", "Windhelm": "GLOB_OwnHjerim", "Markarth": "GLOB_OwnVlindrel",
              "Riften": "GLOB_OwnHoneyside", "Whiterun": "GLOB_OwnBreezehome"}

QUEST_EDID = {"COURT": "SMMCourt", "WED": "SMMWed"}
QUEST_OF = {"COURT": "QUST_Court", "WED": "QUST_Wed", "SPOUSE": "QUST_Court"}
# short topic EDIDs (voice file names use the first 15 characters)
TOPIC_EDID = {
    "RM_Hello": "SMMRMHello", "RM_CourtIntro": "SMMCourtIntro", "RM_CourtYes": "SMMCourtYes", "RM_CourtNo": "SMMCourtNo",
    "RM_TempleArrange": "SMMArrange", "WED_Line0": "SMMWedLine0", "WED_Line1": "SMMWedLine1", "WED_Line2": "SMMWedLine2",
    "WED_Line3": "SMMWedLine3", "WED_Line4": "SMMWedLine4", "WED_Line5": "SMMWedLine5", "WED_LoverLine": "SMMWedLover",
    "WED_Vows": "SMMVows", "WED_VowsYes": "SMMVowsYes", "WED_VowsNo": "SMMVowsNo", "WED_Blocking": "SMMWedBlock",
    "FIN_Hello": "SMMSpHello", "FIN_Goodbye": "SMMSpBye", "FIN_PostWedding": "SMMSpPostWed",
    "FIN_WedSolitude": "SMMSpWedSol", "FIN_WedWindhelm": "SMMSpWedWin", "FIN_WedMarkarth": "SMMSpWedMar",
    "FIN_WedRiften": "SMMSpWedRif", "FIN_WedWhiterun": "SMMSpWedWhi", "FIN_WedSpouseHouse": "SMMSpWedOwn",
    "FIN_HouseChoice": "SMMSpMove", "FIN_MoveSolitude": "SMMSpMoveSol", "FIN_MoveWindhelm": "SMMSpMoveWin",
    "FIN_MoveMarkarth": "SMMSpMoveMar", "FIN_MoveRiften": "SMMSpMoveRif", "FIN_MoveWhiterun": "SMMSpMoveWhi",
    "FIN_MoveSpouseHouse": "SMMSpMoveOwn", "FIN_Cooking": "SMMSpCook", "FIN_Store": "SMMSpStore",
    "Remarry": "SMMRemarry", "FIN_Divorce": "SMMSpDivorce", "FIN_DivorceYes": "SMMSpDivYes",
    "FIN_DivorceNo": "SMMSpDivNo", "PayAnnulment": "SMMPayAnnul",
    "MessengerGreet": "SMMMsgGreet",
    "MessengerBye": "SMMMsgBye",
    "MessengerIdle": "SMMMsgIdle",
}


# ---------------------------------------------------------------- low level
def zstr(s): return s.encode("cp1252") + b"\0"
def u32(v): return struct.pack("<I", v)
def f32(v): return struct.pack("<f", v)


def sub(typ, data=b""):
    assert len(typ) == 4 and len(data) <= 0xFFFF, typ
    return typ.encode("ascii") + struct.pack("<H", len(data)) + data


class Record:
    def __init__(self, typ, formid, subs, flags=0):
        self.typ, self.formid, self.subs, self.flags = typ, formid, subs, flags
    def count(self): return 1
    def pack(self):
        data = b"".join(self.subs)
        return self.typ.encode("ascii") + struct.pack("<IIIHHHH", len(data), self.flags, self.formid, 0, 0, FORM_VERSION, 0) + data


class Group:
    def __init__(self, label, gtype, children):
        self.label, self.gtype, self.children = label, gtype, children
    def count(self): return sum(c.count() for c in self.children)
    def pack(self):
        body = b"".join(c.pack() for c in self.children)
        lab = self.label.encode("ascii") if isinstance(self.label, str) else u32(self.label)
        return b"GRUP" + struct.pack("<I", 24 + len(body)) + lab + struct.pack("<IHHHH", self.gtype, 0, 0, 0, 0) + body


def ctda(func, p1, op, value, orflag=False, run_on=0, ref=0, p2=0):
    return struct.pack("<B3xfH2xIIIIi", (op << 5) | (1 if orflag else 0), value, func, p1, p2, run_on, ref, -1)


def ctda_global(func, p1, op, glob, run_on=0):
    """Compare against a global (use-global flag): the comparison value is the global's FormID."""
    return struct.pack("<B3xIH2xIIIIi", (op << 5) | 0x04, glob, func, p1, 0, run_on, 0, -1)


def subs_of(pairs): return [(st, bytes.fromhex(h)) for st, h in pairs]
def pack_subs(pairs): return [sub(st, b) for st, b in pairs]


# ---------------------------------------------------------------- condition rewrite
def glob_c(name, op, v, orflag=False): return ctda(F_GetGlobalValue, ID[name], op, v, orflag)
def fact_c(name, v=1.0): return ctda(F_GetInFaction, ID[name], EQ, v)


def rewrite_court(t, inf, c):
    """Conditions of the courtship and spouse lines (quest SMM_CourtQuest). Returns CTDA blobs."""
    func, p1, p2 = c["func"], c["p1"], c["p2"]
    op, orflag, val = c["op"] >> 5, bool(c["op"] & 1), c["comp"]
    key = t["key"]
    if c["runOn"] == 5:                          # vanilla quest alias
        return []
    if func == F_GetQuestRunning:
        return []
    if func in (F_GetStageDone, F_GetStage):
        if p1 == Q_RM and p2 == 20: return [glob_c("GLOB_HasFiance", op, val)]
        if p1 == Q_RM and p2 == 30: return [glob_c("GLOB_Scheduled", op, val)]
        if key == "FIN_PostWedding": return ["NEWLYWED"]
        return []
    if func == F_GetInFaction:
        if p1 in (FACT_PLAYER_MARRIED, FACT_JOB_MERCHANT): return []
        if p1 == FACT_ASKED: return [ctda(F_GetInFaction, ID["FACT_Asked"], op, val, orflag)]
        if p1 == FACT_COURTING: return [ctda(F_GetInFaction, ID["FACT_Fiance"], op, val, orflag)]
    if func == F_GetGlobalValue and p1 == GLOB_GOLD_EARNED:
        return [fact_c("FACT_IncomeReady")]
    if func == F_GetIsAliasRef:
        if t["quest"] == "RM" and p1 == 0: return [fact_c("FACT_Fiance")]
        if t["quest"] == "FIN" and p1 == 0: return [fact_c("FACT_Spouse")]
        raise ValueError("unexpected alias condition in %s" % key)
    if func == F_GetVMQuestVariable:            # HousePurchase: does the player own this house
        town = key.replace("FIN_Wed", "").replace("FIN_Move", "")
        return [glob_c(HOUSE_GLOB[town], EQ, 1.0)]
    return [bytes.fromhex(c["raw"])]


def rewrite_wed(t, inf, c):
    """Conditions of the ceremony lines (quest SMM_WeddingQuest: same aliases as the vanilla quest)."""
    func, p1, p2 = c["func"], c["p1"], c["p2"]
    raw = bytes.fromhex(c["raw"])
    if func == F_GetInCell and p1 == TEMPLE_CELL:
        return []
    if inf["vanilla"] == 0x00067E83 and func == F_GetIsAliasRef:     # guests' congratulations: any guest
        return ["GUEST"]
    if func in (F_GetStage, F_GetStageDone, F_GetQuestRunning) and p1 == Q_WED:
        if t["key"] == "WED_Vows" and func == F_GetStage and (c["op"] >> 5) == EQ and c["comp"] == 30.0:
            return [glob_c("GLOB_WedPhase", EQ, 2.0)]
        if func == F_GetStageDone and p2 == 0:                       # "wedding started" = gathering/ceremony active
            return [glob_c("GLOB_WedPhase", GE, 1.0)]
        b = bytearray(raw)
        struct.pack_into("<I", b, CTDA_P1, ID["QUST_Wed"])
        return [bytes(b)]
    return [raw]


def info_conditions(t, inf):
    out = []
    rw = rewrite_wed if t["modQuest"] == "WED" else rewrite_court
    for c in inf["conds"]:
        out += rw(t, inf, c)
    marks = [x for x in out if isinstance(x, str)]
    out = [x for x in out if not isinstance(x, str)]
    if out:
        last = bytearray(out[-1])
        last[0] &= ~0x01
        out[-1] = bytes(last)
    if "NEWLYWED" in marks: out.append(fact_c("FACT_Newlywed"))
    if "GUEST" in marks: out.append(fact_c("FACT_Guest"))
    key = t["key"]
    proposal = key == "RM_CourtIntro" or (key == "RM_Hello" and any(c["func"] == 182 for c in inf["conds"]))
    if proposal:
        out += [glob_c("GLOB_Permission", EQ, 1.0), glob_c("GLOB_HasFiance", EQ, 0.0),
                fact_c("FACT_Spouse", 0.0), fact_c("FACT_VanillaSpouse", 0.0), ctda(F_GetInFaction, FACT_EXCLUDED, EQ, 0.0)]
    if key == "WED_Blocking" and inf["vanilla"] != 0x00067E83:
        out.append(glob_c("GLOB_WedPhase", GE, 1.0))
    if t["modQuest"] == "SPOUSE": out.append(fact_c("FACT_VanillaSpouse", 0.0))   # the vanilla quest talks for that one
    if key == "FIN_Cooking": out.append(fact_c("FACT_MealReady"))
    if key == "FIN_HouseChoice": out.append(fact_c("FACT_Newlywed", 0.0))
    if t["subtype"] != "SCEN": out.append(glob_c("GLOB_Enabled", EQ, 1.0))
    seen, uniq = set(), []
    for cb in out:
        if cb not in seen:
            seen.add(cb)
            uniq.append(cb)
    return uniq


def response_subs(responses):
    out = []
    for r in responses:
        out += [sub("TRDT", bytes.fromhex(r["trdt"])), sub("NAM1", zstr(r["text"])), sub("NAM2", zstr(r["nam2"])),
                sub("NAM3", zstr(r["nam3"]))]
    return out


# ---------------------------------------------------------------- dialogue
def build_dialogue(vm, voice_rows, info_map, topic_map):
    topics = vm["topics"]
    topic_ids = {t["vanilla"]: L(TOPIC_BASE + i) for i, t in enumerate(topics)}
    used = [t["branch"] for t in topics if t["branch"] is not None]
    branches = [b for b in vm["branches"] if b["vanilla"] in used]
    branch_ids = {b["vanilla"]: L(BRANCH_BASE + i) for i, b in enumerate(branches)}
    branch_quest = {t["branch"]: QUEST_OF[t["modQuest"]] for t in topics if t["branch"] is not None}
    next_info = [INFO_BASE]
    dial_items = []

    def enam_for(t_key, raw_enam_hex):
        enam = bytes.fromhex(raw_enam_hex)
        if t_key == "FIN_Hello":
            fl, rst = struct.unpack("<HH", enam)
            enam = struct.pack("<HH", fl & ~0x0004, rst)
        elif t_key == "FIN_Cooking":
            enam = b"\x00\x00\x00\x00"
        return enam

    for t in topics:
        did = topic_ids[t["vanilla"]]
        qkey = QUEST_OF[t["modQuest"]]
        infos, prev = [], 0
        fb_groups = {}
        for inf in t["infos"]:
            iid = L(next_info[0]); next_info[0] += 1
            conds = info_conditions(t, inf)
            enam = enam_for(t["key"], inf["enam"])
            subs = [sub("ENAM", enam), sub("PNAM", u32(prev)), sub("CNAM", bytes.fromhex(inf["cnam"]))]
            subs += [sub("TCLT", u32(topic_ids[ch])) for ch in inf["choices"]]
            subs += response_subs(inf["responses"])
            subs += [sub("CTDA", cb) for cb in conds]
            if inf["prompt"]:
                subs.append(sub("RNAM", zstr(inf["prompt"])))
            infos.append(Record("INFO", iid, subs))
            info_map.append((iid & 0xFFF, t["key"]))
            voice_rows.append((iid & 0xFFF, QUEST_EDID["WED" if t["modQuest"] == "WED" else "COURT"], TOPIC_EDID[t["key"]],
                               inf["voice"], len(inf["responses"])))
            prev = iid
            has_vt = any(struct.unpack_from("<H", cb, CTDA_FUNC)[0] == 426 for cb in conds)
            key_conds = tuple(cb for cb in conds if struct.unpack_from("<H", cb, CTDA_FUNC)[0] != 426)
            if key_conds not in fb_groups:
                fb_groups[key_conds] = [inf, True]
            if not has_vt:
                fb_groups[key_conds][1] = False
        for key_conds, (rep, all_have_vt) in fb_groups.items():
            if not all_have_vt:
                continue
            iid = L(next_info[0]); next_info[0] += 1
            enam = enam_for(t["key"], rep["enam"])
            subs = [sub("ENAM", enam), sub("PNAM", u32(prev)), sub("CNAM", bytes.fromhex(rep["cnam"]))]
            subs += [sub("TCLT", u32(topic_ids[ch])) for ch in rep["choices"]]
            subs += response_subs(rep["responses"])
            subs += [sub("CTDA", cb) for cb in key_conds]
            if rep["prompt"]:
                subs.append(sub("RNAM", zstr(rep["prompt"])))
            infos.append(Record("INFO", iid, subs))
            info_map.append((iid & 0xFFF, t["key"]))
            prev = iid
        subs = [sub("EDID", zstr(TOPIC_EDID[t["key"]]))]
        if t["full"]:
            subs.append(sub("FULL", zstr(t["full"])))
        subs.append(sub("PNAM", bytes.fromhex(t["pnam"])))
        if t["branch"] is not None:
            subs.append(sub("BNAM", u32(branch_ids[t["branch"]])))
        subs += [sub("QNAM", u32(ID[qkey])), sub("DATA", bytes.fromhex(t["data"])),
                 sub("SNAM", t["subtype"].encode("ascii")), sub("TIFC", u32(len(infos)))]
        dial_items.append(Record("DIAL", did, subs))
        if infos:
            dial_items.append(Group(did, 7, infos))
        topic_map.append((did & 0xFFF, t["key"]))

    # "I'd like to marry again. (N gold)" at Maramal: one INFO per price tier (the prompt is on the INFO),
    # all answered with Maramal's voiced "Blessings of Mara upon you!"
    bl = next(t for t in vm["topics"] if t["key"] == "RM_TempleArrange")
    tiers = [(1000 * (i + 1), "I'd like to marry again. (%d gold)" % (1000 * (i + 1))) for i in range(REMARRY_TIERS)]
    tiers.append((None, "I'd like to marry again. (Donation to the temple)"))
    rinfos, prev = [], 0
    for i, (price, prompt) in enumerate(tiers):
        iid = ID["INFO_Remarry"] + i
        rsubs = [sub("ENAM", u32(0)), sub("PNAM", u32(prev)), sub("CNAM", b"\x00")]
        rsubs += response_subs(vm["remarry_response"])
        rsubs += [sub("CTDA", ctda(F_GetIsID, MARAMAL, EQ, 1.0)), sub("CTDA", glob_c("GLOB_CanRemarry", EQ, 1.0))]
        rsubs.append(sub("CTDA", glob_c("GLOB_Price", EQ, float(price)) if price else
                         glob_c("GLOB_Price", GT, float(1000 * REMARRY_TIERS))))
        rsubs += [sub("CTDA", ctda_global(F_GetItemCount, GOLD, GE, ID["GLOB_Price"], run_on=1)),
                  sub("CTDA", glob_c("GLOB_Enabled", EQ, 1.0)), sub("RNAM", zstr(prompt))]
        rinfos.append(Record("INFO", iid, rsubs))
        info_map.append((iid & 0xFFF, "Remarry"))
        voice_rows.append((iid & 0xFFF, "SMMCourt", TOPIC_EDID["Remarry"], MARAMAL_BLESSING, len(vm["remarry_response"])))
        prev = iid
    dial_items.append(Record("DIAL", ID["DIAL_Remarry"], [
        sub("EDID", zstr(TOPIC_EDID["Remarry"])), sub("FULL", zstr("I'd like to marry again.")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_Remarry"])), sub("QNAM", u32(ID["QUST_Court"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(len(rinfos)))]))
    dial_items.append(Group(ID["DIAL_Remarry"], 7, rinfos))
    topic_map.append((ID["DIAL_Remarry"] & 0xFFF, "Remarry"))

    dlbr = []
    for b in branches:
        bid = branch_ids[b["vanilla"]]
        dlbr.append(Record("DLBR", bid, [
            sub("EDID", zstr("SMMBranch%03X" % (bid & 0xFFF))), sub("QNAM", u32(ID[branch_quest[b["vanilla"]]])),
            sub("TNAM", u32(b["tnam"])), sub("DNAM", u32(b["dnam"])), sub("SNAM", u32(topic_ids[b["start"]]))]))
    dlbr.append(Record("DLBR", ID["DLBR_Remarry"], [
        sub("EDID", zstr("SMMBranchRemarry")), sub("QNAM", u32(ID["QUST_Court"])), sub("TNAM", u32(0)),
        sub("DNAM", u32(1)), sub("SNAM", u32(ID["DIAL_Remarry"]))]))

    # Native spouse divorce dialogue (top-level topic + Yes/No confirmation)
    trdt_silent = bytes.fromhex("000000003200000000000000010000000000000000000000")
    def simple_info(iid, text, conds, enam=0, choices=()):
        s = [sub("ENAM", u32(enam)), sub("PNAM", u32(0)), sub("CNAM", b"\x00")]
        s += [sub("TCLT", u32(ch)) for ch in choices]
        s += [sub("TRDT", trdt_silent), sub("NAM1", zstr(text)), sub("NAM2", zstr("")), sub("NAM3", zstr(""))]
        s += [sub("CTDA", cb) for cb in conds]
        return Record("INFO", iid, s)

    div_conds = [
        ctda(F_GetInFaction, ID["FACT_Spouse"], EQ, 1.0, orflag=True),
        ctda(F_GetInFaction, ID["FACT_VanillaSpouse"], EQ, 1.0),
        glob_c("GLOB_Enabled", EQ, 1.0),
    ]
    dial_items.append(Record("DIAL", ID["DIAL_Divorce"], [
        sub("EDID", zstr(TOPIC_EDID["FIN_Divorce"])), sub("FULL", zstr("I think we should end our marriage.")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_Divorce"])), sub("QNAM", u32(ID["QUST_Court"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_Divorce"], 7, [
        simple_info(ID["INFO_Divorce"], "Are you certain you want to end our marriage?", div_conds,
                    choices=(ID["DIAL_DivorceYes"], ID["DIAL_DivorceNo"]))]))
    info_map.append((ID["INFO_Divorce"] & 0xFFF, "FIN_Divorce"))
    topic_map.append((ID["DIAL_Divorce"] & 0xFFF, "FIN_Divorce"))

    dial_items.append(Record("DIAL", ID["DIAL_DivorceYes"], [
        sub("EDID", zstr(TOPIC_EDID["FIN_DivorceYes"])), sub("FULL", zstr("Yes, it's over. I want a divorce.")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_Divorce"])), sub("QNAM", u32(ID["QUST_Court"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_DivorceYes"], 7, [
        simple_info(ID["INFO_DivorceYes"], "I see. Then we have nothing left to say to each other.",
                    [glob_c("GLOB_Enabled", EQ, 1.0)], enam=0x0001)]))
    info_map.append((ID["INFO_DivorceYes"] & 0xFFF, "FIN_DivorceYes"))
    topic_map.append((ID["DIAL_DivorceYes"] & 0xFFF, "FIN_DivorceYes"))

    dial_items.append(Record("DIAL", ID["DIAL_DivorceNo"], [
        sub("EDID", zstr(TOPIC_EDID["FIN_DivorceNo"])), sub("FULL", zstr("Never mind. Forget I said anything.")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_Divorce"])), sub("QNAM", u32(ID["QUST_Court"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_DivorceNo"], 7, [
        simple_info(ID["INFO_DivorceNo"], "Very well. Let's not speak of it again.",
                    [glob_c("GLOB_Enabled", EQ, 1.0)])]))
    info_map.append((ID["INFO_DivorceNo"] & 0xFFF, "FIN_DivorceNo"))
    topic_map.append((ID["DIAL_DivorceNo"] & 0xFFF, "FIN_DivorceNo"))

    dlbr.append(Record("DLBR", ID["DLBR_Divorce"], [
        sub("EDID", zstr("SMMBranchDivorce")), sub("QNAM", u32(ID["QUST_Court"])), sub("TNAM", u32(0)),
        sub("DNAM", u32(1)), sub("SNAM", u32(ID["DIAL_Divorce"]))]))

    # Maramal proxy annulment settlement dialogue (voiced with Maramal's blessing line)
    pay_subs = [sub("ENAM", u32(0)), sub("PNAM", u32(0)), sub("CNAM", b"\x00")]
    pay_subs += response_subs(vm["remarry_response"])
    pay_subs += [sub("CTDA", ctda(F_GetIsID, MARAMAL, EQ, 1.0)),
                 sub("CTDA", glob_c("GLOB_HasAnnulmentDebt", EQ, 1.0)),
                 sub("CTDA", glob_c("GLOB_Enabled", EQ, 1.0))]
    dial_items.append(Record("DIAL", ID["DIAL_PayAnnulment"], [
        sub("EDID", zstr(TOPIC_EDID["PayAnnulment"])), sub("FULL", zstr("I'd like to settle my marital annulment.")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_PayAnnulment"])), sub("QNAM", u32(ID["QUST_Court"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_PayAnnulment"], 7, [Record("INFO", ID["INFO_PayAnnulment"], pay_subs)]))
    info_map.append((ID["INFO_PayAnnulment"] & 0xFFF, "PayAnnulment"))
    topic_map.append((ID["DIAL_PayAnnulment"] & 0xFFF, "PayAnnulment"))
    voice_rows.append((ID["INFO_PayAnnulment"] & 0xFFF, "SMMCourt", TOPIC_EDID["PayAnnulment"], MARAMAL_BLESSING, len(vm["remarry_response"])))
    dlbr.append(Record("DLBR", ID["DLBR_PayAnnulment"], [
        sub("EDID", zstr("SMMBranchPayAnnul")), sub("QNAM", u32(ID["QUST_Court"])), sub("TNAM", u32(0)),
        sub("DNAM", u32(1)), sub("SNAM", u32(ID["DIAL_PayAnnulment"]))]))

    # Vanilla courier clone dialogue (voiced with real WICourier MaleYoungEager .fuz files)
    msg_conds = [
        ctda(F_GetIsID, ID["NPC_Messenger"], EQ, 1.0),
        ctda(F_GetStage, ID["QUST_Messenger"], EQ, 0.0),
        glob_c("GLOB_Enabled", EQ, 1.0),
    ]
    dial_items.append(Record("DIAL", ID["DIAL_MessengerGreet"], [
        sub("EDID", zstr(TOPIC_EDID["MessengerGreet"])), sub("FULL", zstr("Courier Delivery")),
        sub("PNAM", bytes.fromhex(bl["pnam"])), sub("BNAM", u32(ID["DLBR_Messenger"])), sub("QNAM", u32(ID["QUST_Messenger"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_MessengerGreet"], 7, [
        simple_info(ID["INFO_MessengerGreet"],
                    "I've been looking for you. Got something I'm supposed to deliver - your hands only.",
                    msg_conds, enam=0x0001)]))  # Goodbye (0x0001) so DialogueMenu closes right after line
    info_map.append((ID["INFO_MessengerGreet"] & 0xFFF, "MessengerGreet"))
    topic_map.append((ID["DIAL_MessengerGreet"] & 0xFFF, "MessengerGreet"))
    voice_rows.append((ID["INFO_MessengerGreet"] & 0xFFF, "SMMMsgQ", TOPIC_EDID["MessengerGreet"], WICOURIER_GREET_INFO, 1))
    dlbr.append(Record("DLBR", ID["DLBR_Messenger"], [
        sub("EDID", zstr("SMMBranchMsg")), sub("QNAM", u32(ID["QUST_Messenger"])), sub("TNAM", u32(0)),
        sub("DNAM", u32(1)), sub("SNAM", u32(ID["DIAL_MessengerGreet"]))]))

    # Courier goodbye line spoken via ObjectReference.Say() after choice is processed
    msg_post_conds = [
        ctda(F_GetIsID, ID["NPC_Messenger"], EQ, 1.0),
        ctda(F_GetStage, ID["QUST_Messenger"], GE, 10.0),
        glob_c("GLOB_Enabled", EQ, 1.0),
    ]
    dial_items.append(Record("DIAL", ID["DIAL_MessengerBye"], [
        sub("EDID", zstr(TOPIC_EDID["MessengerBye"])),
        sub("PNAM", bytes.fromhex("00004842")), sub("QNAM", u32(ID["QUST_Messenger"])),
        sub("DATA", bytes.fromhex("00000000")), sub("SNAM", b"CUST"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_MessengerBye"], 7, [
        simple_info(ID["INFO_MessengerBye"], "Looks like that's it. Got to go.", msg_post_conds, enam=0x0000)]))
    info_map.append((ID["INFO_MessengerBye"] & 0xFFF, "MessengerBye"))
    topic_map.append((ID["DIAL_MessengerBye"] & 0xFFF, "MessengerBye"))
    voice_rows.append((ID["INFO_MessengerBye"] & 0xFFF, "SMMMsgQ", TOPIC_EDID["MessengerBye"], WICOURIER_BYE_INFO, 1))

    # Courier post-delivery Hello/activate line ("Nope, sorry. Nothing.")
    dial_items.append(Record("DIAL", ID["DIAL_MessengerIdle"], [
        sub("EDID", zstr(TOPIC_EDID["MessengerIdle"])),
        sub("PNAM", bytes.fromhex("00004842")), sub("QNAM", u32(ID["QUST_Messenger"])),
        sub("DATA", bytes.fromhex("00074900")), sub("SNAM", b"HELO"), sub("TIFC", u32(1))]))
    dial_items.append(Group(ID["DIAL_MessengerIdle"], 7, [
        simple_info(ID["INFO_MessengerIdle"], "Nope, sorry. Nothing.", msg_post_conds, enam=0x0001)]))
    info_map.append((ID["INFO_MessengerIdle"] & 0xFFF, "MessengerIdle"))
    topic_map.append((ID["DIAL_MessengerIdle"] & 0xFFF, "MessengerIdle"))
    voice_rows.append((ID["INFO_MessengerIdle"] & 0xFFF, "SMMMsgQ", TOPIC_EDID["MessengerIdle"], WICOURIER_IDLE_INFO, 1))

    assert next_info[0] <= 0xF00, "too many INFOs"
    return dial_items, dlbr, topic_ids


# ---------------------------------------------------------------- packages and scene
PKDT_FLAG_PREFERRED_SPEED = 1 << 13  # RE::PACKAGE_DATA::GeneralFlag::kPreferredSpeed
PKDT_SPEED_RUN = 2                   # RE::PACKAGE_DATA::PreferredSpeed::kRun


def make_package(vm, name, edid, pldt=None, stage_conds=False, quest=True, topic=None, calm_sandbox=False,
                 keep_married_end=False, forcegreet_radius=None, lock_interrupts=False, preferred_speed=None,
                 custom_quest=None, custom_conds=None, wed_phase_min=None):
    pairs = subs_of(vm["packages"][name])
    unams = [b[0] for st, b in pairs if st == "UNAM" and len(b) == 1]
    calm_overrides = {
        0x01: b"\x00",       # Allow Eating
        0x03: b"\x00",       # Allow Sleeping
        0x04: b"\x00",       # Allow Conversation (disabled so guests/followers don't wander off to chat)
        0x05: b"\x00",       # Allow Idle Markers
        0x06: b"\x00",       # Allow Sitting (handled by SMMGuestSitA/B; fallback stands calmly)
        0x07: b"\x00",       # Allow Wandering
        0x1D: f32(0.0),      # Energy
        0x1F: b"\x00",       # Allow Special Furniture
    }
    patched_unams = set()
    fg_patched = False
    out, first_pldt_done = [], False
    data_idx = -1
    in_data = False
    for st, b in pairs:
        if st == "PKDT" and (lock_interrupts or preferred_speed is not None) and len(b) == 12:
            pk = bytearray(b)
            if preferred_speed is not None:
                flags = struct.unpack_from("<I", pk, 0)[0] | PKDT_FLAG_PREFERRED_SPEED
                struct.pack_into("<I", pk, 0, flags)
                pk[6] = preferred_speed
            if lock_interrupts:
                # Clear RandomConversations (0x0002), ObserveCombat (0x0004), AllowIdleChatter (0x0080),
                # WorldInteractions (0x0200), keeping HellosToPlayer (0x0001).
                struct.pack_into("<H", pk, 8, 0x0001)
            out.append((st, bytes(pk)))
            continue
        if st == "CTDA":
            if custom_conds is not None:
                continue
            c = bytearray(b)
            if struct.unpack_from("<I", c, CTDA_P1)[0] == Q_WED:
                struct.pack_into("<I", c, CTDA_P1, ID["QUST_Wed"])
                func = struct.unpack_from("<H", c, CTDA_FUNC)[0]
                op = c[0] >> 5
                val = struct.unpack_from("<f", c, 4)[0]
                if not keep_married_end and func == F_GetStage and op == LT and val == 100.0:
                    struct.pack_into("<f", c, 4, float(ST_DONE))
                if wed_phase_min is not None and func == F_GetStage and op == GE and val == 10.0:
                    out.append((st, glob_c("GLOB_WedPhase", GE, float(wed_phase_min))))
                    continue
            out.append((st, bytes(c)))
            continue
        if st == "QNAM":
            continue
        if st == "ANAM":
            data_idx += 1
            in_data = True
            out.append((st, b))
            continue
        if in_data and st in ("PLDT", "CNAM", "PTDA"):
            in_data = False
            if st == "PLDT" and pldt and not first_pldt_done:
                out.append((st, struct.pack("<IIi", *pldt)))
                first_pldt_done = True
                continue
            if st == "PLDT" and forcegreet_radius is not None:
                p_typ, p_ref, p_rad = struct.unpack("<IIi", b)
                if p_typ == 0 and p_ref == 0x14 and p_rad == 300:
                    out.append((st, struct.pack("<IIi", p_typ, p_ref, forcegreet_radius)))
                    fg_patched = True
                    continue
            if calm_sandbox and data_idx < len(unams) and unams[data_idx] in calm_overrides:
                u = unams[data_idx]
                patched_unams.add(u)
                out.append((st, calm_overrides[u]))
                continue
        else:
            in_data = False
        if st == "PDTO" and topic and struct.unpack_from("<I", b, 4)[0] != 0:
            out.append((st, struct.pack("<II", 0, topic)))
            continue
        out.append((st, b))
    if calm_sandbox:
        assert 0x07 in patched_unams and 0x1D in patched_unams, f"calm_sandbox failed on {edid}: {patched_unams}"
    if forcegreet_radius is not None:
        assert fg_patched, f"forcegreet_radius failed to patch PLDT on {edid}"
    if custom_conds is not None:
        ins = next(i for i, (st, _) in enumerate(out) if st == "PKCU")
        out[ins:ins] = [("CTDA", cb) for cb in custom_conds]
    if stage_conds:
        start_cond = (glob_c("GLOB_WedPhase", GE, float(wed_phase_min)) if wed_phase_min is not None
                      else ctda(F_GetStage, ID["QUST_Wed"], GE, float(ST_ARRANGED)))
        ins = next(i for i, (st, _) in enumerate(out) if st == "PKCU")
        out[ins:ins] = [("CTDA", start_cond),
                        ("CTDA", ctda(F_GetStage, ID["QUST_Wed"], LT, float(ST_DONE)))]
    if custom_quest is not None:
        ins = next(i for i, (st, _) in enumerate(out) if st == "PKCU")
        out.insert(ins, ("QNAM", u32(custom_quest)))
    elif quest:
        ins = next(i for i, (st, _) in enumerate(out) if st == "PKCU")
        out.insert(ins, ("QNAM", u32(ID["QUST_Wed"])))
    return [sub("EDID", zstr(edid))] + pack_subs(out)


ALIAS_LOC = 8      # PLDT location type: reference alias
NEAR_SELF = 12     # PLDT location type: near self


def build_packages(vm, topic_ids):
    vows = topic_ids[0x00075C9E]
    recs = [
        Record("PACK", ID["PACK_PriestTravel"], make_package(vm, "PriestTravel", "SMMOfficiantTravel", (ALIAS_LOC, A_OFF_MARK, 0), preferred_speed=PKDT_SPEED_RUN)),
        Record("PACK", ID["PACK_LoverTravel"], make_package(vm, "LoverTravel", "SMMLoverTravel", (ALIAS_LOC, A_LOVER_MARK, 0), preferred_speed=PKDT_SPEED_RUN)),
        Record("PACK", ID["PACK_PriestScene"], make_package(vm, "PriestTravel", "SMMOfficiantSceneTravel", (ALIAS_LOC, A_OFF_MARK, 0))),
        Record("PACK", ID["PACK_LoverScene"], make_package(vm, "LoverTravel", "SMMLoverSceneTravel", (ALIAS_LOC, A_LOVER_MARK, 0))),
        Record("PACK", ID["PACK_PlayerTravel"], make_package(vm, "PlayerTravel", "SMMPlayerTravel", (ALIAS_LOC, A_PLAYER_SPOT, 0))),
        Record("PACK", ID["PACK_ForceGreet"], make_package(vm, "ForceGreet", "SMMOfficiantForceGreet", None, quest=False, topic=vows, forcegreet_radius=450)),
        Record("PACK", ID["PACK_GuestA"], make_package(vm, "GuestSitA", "SMMGuestSitA", (ALIAS_LOC, A_SIDE_A, 450), lock_interrupts=True, preferred_speed=PKDT_SPEED_RUN, wed_phase_min=1)),
        Record("PACK", ID["PACK_GuestB"], make_package(vm, "GuestSitB", "SMMGuestSitB", (ALIAS_LOC, A_SIDE_B, 450), lock_interrupts=True, preferred_speed=PKDT_SPEED_RUN, wed_phase_min=1)),
        Record("PACK", ID["PACK_GuestStandA"], make_package(vm, "Sandbox", "SMMGuestStandA", (ALIAS_LOC, A_SIDE_A, 180), stage_conds=True, calm_sandbox=True, lock_interrupts=True, wed_phase_min=1)),
        Record("PACK", ID["PACK_GuestStandB"], make_package(vm, "Sandbox", "SMMGuestStandB", (ALIAS_LOC, A_SIDE_B, 180), stage_conds=True, calm_sandbox=True, lock_interrupts=True, wed_phase_min=1)),
        Record("PACK", ID["PACK_FollowerWait"], make_package(vm, "Sandbox", "SMMFollowerWait", (NEAR_SELF, 0, 120), stage_conds=True, calm_sandbox=True, lock_interrupts=True, wed_phase_min=1)),
        Record("PACK", ID["PACK_MessengerFG"], make_package(
            vm, "ForceGreet", "SMMMessengerFG", None, quest=False, topic=ID["DIAL_MessengerGreet"],
            forcegreet_radius=450, lock_interrupts=True, preferred_speed=PKDT_SPEED_RUN,
            custom_quest=ID["QUST_Messenger"], custom_conds=[ctda(F_GetStage, ID["QUST_Messenger"], EQ, 0.0)])),
        Record("PACK", ID["PACK_MessengerLeave"], make_package(
            vm, "LoverTravel", "SMMMessengerLeave", (ALIAS_LOC, 1, 0), quest=False, lock_interrupts=True,
            custom_quest=ID["QUST_Messenger"], custom_conds=[ctda(F_GetStage, ID["QUST_Messenger"], EQ, 20.0)])),
        # spouses' "stay where they are" home (unchanged from 1.x)
        Record("PACK", ID["PACK_StayHere"], [sub("EDID", zstr("SMM_SandboxHere"))] + pack_subs(subs_of(vm["packages"]["Sandbox"]))),
    ]
    return recs


def build_scene(vm, topic_ids):
    pmap = {0x00047A18: ID["PACK_LoverScene"], 0x000FF7EF: ID["PACK_PriestScene"], 0x00047A1B: ID["PACK_ForceGreet"],
            0x00047A17: ID["PACK_PriestScene"], 0x000FF7F0: ID["PACK_PlayerTravel"], Q_WED: ID["QUST_Wed"]}
    drop_actors = set(WITNESS_A) | set(WITNESS_B)
    pairs = subs_of(vm["scene"])
    out = [sub("EDID", zstr("SMMWeddingScene"))]
    i = 0
    while i < len(pairs):
        st, b = pairs[i]
        # Strip unused witness actor entries (ALID/LNAM/DNAM triples) from the scene actor list so
        # unarrived or chattering witnesses can never pause/disrupt the ceremony scene.
        if (st == "ALID" and len(b) == 4 and i + 2 < len(pairs)
                and pairs[i + 1][0] == "LNAM" and pairs[i + 2][0] == "DNAM"
                and struct.unpack("<I", b)[0] in drop_actors):
            i += 3
            continue
        if st == "FNAM" and len(out) == 1:
            b = u32(struct.unpack("<I", b)[0] & ~0x1)          # never begin on quest start: the DLL starts it
        elif st == "PNAM":
            v = struct.unpack("<I", b)[0]
            b = u32(pmap[v])
        elif st == "DATA" and len(b) == 4:
            v = struct.unpack("<I", b)[0]
            if v: b = u32(topic_ids[v])
        elif st == "CTDA":
            c = bytearray(b)
            if struct.unpack_from("<I", c, CTDA_P1)[0] == V_SCENE:
                struct.pack_into("<I", c, CTDA_P1, ID["SCEN_Wedding"])
            b = bytes(c)
        out.append(sub(st, b))
        i += 1
    return Record("SCEN", ID["SCEN_Wedding"], out)


# ---------------------------------------------------------------- quests, power, misc
def alias(aid, name, flags, extra=()):
    return [sub("ALST", u32(aid)), sub("ALID", zstr(name)), sub("FNAM", u32(flags))] + list(extra) + [sub("ALED")]


OPT = 0x02 | 0x200          # optional, allow reserved


def build_quests():
    dn_court = struct.pack("<HBBII", 0x0011, 60, 0, 0, 0)      # kEnabled | kStartsEnabled
    court = Record("QUST", ID["QUST_Court"], [sub("EDID", zstr("SMMCourt")), sub("FULL", zstr("Slop Multiple Marriages")),
                                             sub("DNAM", dn_court), sub("NEXT"), sub("ANAM", u32(0))])
    w = [sub("EDID", zstr("SMMWed")), sub("FULL", zstr("A Wedding")),
         sub("DNAM", struct.pack("<HBBII", 0x0008, 65, 0, 0, 6)), sub("NEXT")]  # kAllowRepeatStages
    for st in (ST_ENGAGED, ST_ARRANGED, ST_DAY, ST_VOWS, ST_MARRIED, ST_WALKOUT, ST_DONE):
        w += [sub("INDX", struct.pack("<HBB", st, 0, 0)), sub("QSDT", b"\x00")]
    objectives = [(10, "Arrange the wedding with Maramal at the Temple of Mara in Riften, or in the wedding planner", A_OFFICIANT),
                  (20, "Attend your wedding", A_CENTER)]
    for idx, text, target in objectives:
        w += [sub("QOBJ", struct.pack("<H", idx)), sub("FNAM", u32(0)), sub("NNAM", zstr(text)),
              sub("QSTA", struct.pack("<iI", target, 0))]
    w += [sub("ANAM", u32(FOLLOWER_WAIT_FIRST + FOLLOWER_WAIT_COUNT))]
    w += alias(A_LOVER, "LoveInterest", OPT, [sub("ALPC", u32(ID["PACK_LoverTravel"]))])
    w += alias(A_OFFICIANT, "Officiant", OPT, [sub("ALPC", u32(ID["PACK_PriestTravel"]))])
    for i, a in enumerate(WITNESS_A):
        w += alias(a, "PlayerWitness%02d" % (i + 1), OPT, [sub("ALPC", u32(ID["PACK_GuestA"])), sub("ALPC", u32(ID["PACK_GuestStandA"]))])
    for i, a in enumerate(WITNESS_B):
        w += alias(a, "LoverWitness%02d" % (i + 1), OPT, [sub("ALPC", u32(ID["PACK_GuestB"])), sub("ALPC", u32(ID["PACK_GuestStandB"]))])
    w += alias(A_PLAYER, "Player", OPT, [sub("ALFR", u32(0x14))])
    for a, n in ((A_CENTER, "VenueCenter"), (A_OFF_MARK, "OfficiantMarker"), (A_LOVER_MARK, "LoverMarker"),
                 (A_SIDE_A, "GuestSideA"), (A_SIDE_B, "GuestSideB"), (A_PLAYER_SPOT, "PlayerSpot")):
        w += alias(a, n, OPT)
    for i in range(GUEST_COUNT):
        pk = ID["PACK_GuestA"] if i % 2 == 0 else ID["PACK_GuestB"]
        stand = ID["PACK_GuestStandA"] if i % 2 == 0 else ID["PACK_GuestStandB"]
        w += alias(GUEST_FIRST + i, "Guest%02d" % (i + 1), OPT, [sub("ALPC", u32(pk)), sub("ALPC", u32(stand))])
    for i in range(FOLLOWER_WAIT_COUNT):
        w += alias(FOLLOWER_WAIT_FIRST + i, "FollowerWait%02d" % (i + 1), OPT, [sub("ALPC", u32(ID["PACK_FollowerWait"]))])

    # Small dedicated quest for the annulment courier (stage 0=approach, 10=delivered/waiting, 20=leaving, 30=done)
    mq = [sub("EDID", zstr("SMMMsgQ")), sub("FULL", zstr("Courier Delivery")),
          sub("DNAM", struct.pack("<HBBII", 0x0008, 70, 0, 0, 0)), sub("NEXT")]
    for st in (0, 10, 20, 30):
        mq += [sub("INDX", struct.pack("<HBB", st, 0, 0)), sub("QSDT", b"\x00")]
    mq += [sub("ANAM", u32(2))]
    mq += alias(0, "Messenger", OPT, [sub("ALPC", u32(ID["PACK_MessengerFG"])), sub("ALPC", u32(ID["PACK_MessengerLeave"]))])
    mq += alias(1, "LeaveMarker", OPT)
    return [court, Record("QUST", ID["QUST_Wed"], w), Record("QUST", ID["QUST_Messenger"], mq)]


def build_messenger_npc():
    # 1:1 clone of vanilla WICourierNPC (0x00039F83): inherit Traits, Stats, SpellList, AIData, Inventory,
    # AttackData, Keywords (0x191B), keeping our own FormID/FULL ("Courier"), no vanilla packages, and no vanilla script.
    acbs = struct.pack("<IhhHHHHhHhH", 0x00000012, 0, 0, 10, 0, 0, 100, 0, 0x191B, 0, 0)
    return Record("NPC_", ID["NPC_Messenger"], [
        sub("EDID", zstr("SMMMessenger")),
        sub("OBND", b"\x00" * 12),
        sub("ACBS", acbs),
        sub("TPLT", u32(WICOURIER_NPC)),
        sub("RNAM", u32(RACE_NORD)),
        sub("CNAM", u32(CLASS_CITIZEN)),
        sub("VTCK", u32(VOICE_MALE_YOUNG_EAGER)),
        sub("FULL", zstr("Courier")),
        sub("SHRT", zstr("Courier")),
        sub("NAM6", f32(1.0)),
        sub("NAM7", f32(50.0)),
    ])


def build_power(vm):
    m = [sub("EDID", zstr("SMMVenueEffect")), sub("FULL", zstr("Mark Wedding Venue"))]
    m += [sub(st, b) for st, b in subs_of(vm["mgef_template"]) if st not in ("EDID", "FULL", "DNAM", "VMAD")]
    m.append(sub("DNAM", zstr("Marks this spot as a wedding venue.")))
    s = [sub("EDID", zstr("SMMVenuePower")), sub("FULL", zstr("Mark Wedding Venue"))]
    for st, b in subs_of(vm["spel_template"]):
        if st in ("EDID", "FULL", "DESC", "VMAD", "CTDA"): continue
        if st == "EFID": b = u32(ID["MGEF_Venue"])
        if st == "EFIT": b = struct.pack("<fII", 0.0, 0, 0)
        s.append(sub(st, b))
        if st == "SPIT": s.append(sub("DESC", zstr("Marks a safe spot as a wedding venue for Slop Multiple Marriages.")))
    return Record("MGEF", ID["MGEF_Venue"], m), Record("SPEL", ID["SPEL_Venue"], s)


def build(vm):
    voice_rows, info_map, topic_map = [], [], []
    dial, dlbr, topic_ids = build_dialogue(vm, voice_rows, info_map, topic_map)
    packs = build_packages(vm, topic_ids)
    scene = build_scene(vm, topic_ids)
    mgef, spel = build_power(vm)

    def glob(name, edid, v):
        return Record("GLOB", ID[name], [sub("EDID", zstr(edid)), sub("FNAM", b"f"), sub("FLTV", f32(v))])

    def fact(name, edid, full):
        return Record("FACT", ID[name], [sub("EDID", zstr(edid)), sub("FULL", zstr(full)), sub("DATA", u32(0))])

    def note(name, edid, title, body):
        return Record("BOOK", ID[name], [
            sub("EDID", zstr(edid)),
            sub("OBND", b"\x00" * 12),
            sub("FULL", zstr(title)),
            sub("MODL", zstr("Clutter\\Books\\Note01.nif")),
            sub("DESC", zstr(body)),
            sub("DATA", struct.pack("<BBHiIf", 0, 0, 0, -1, 0, 0.0)),
            sub("INAM", u32(0x0001541B)),  # HighPolyNote01 (vanilla note inventory art)
        ])

    books = [
        note("BOOK_Annulment", "SMMAnnulmentNote", "Notice of Marital Annulment",
             "Blessings of Mara.\n\n"
             "By decree of the Temple of Mara, your former spouse has filed for formal marital annulment "
             "and claims the marital settlement recorded when your wedding was arranged.\n\n"
             "You may pay the settlement immediately, settle with Maramal in Riften, or refuse and face the consequences."),
        note("BOOK_ThugContract", "SMMThugContract", "Contract",
             "Find the Dragonborn out on the road and teach them a lesson for skipping out on their marital settlement.\n\n"
             "No need to be polite about it. Collect what you can."),
    ]

    globs = [glob("GLOB_Enabled", "SMM_Enabled", 1.0), glob("GLOB_HasFiance", "SMM_HasFiance", 0.0),
             glob("GLOB_Scheduled", "SMM_CeremonyScheduled", 0.0), glob("GLOB_CanRemarry", "SMM_CanRemarry", 0.0),
             glob("GLOB_Price", "SMM_RemarryPrice", 1000.0), glob("GLOB_Permission", "SMM_RemarryPermission", 0.0),
             glob("GLOB_OwnBreezehome", "SMM_OwnBreezehome", 0.0), glob("GLOB_OwnHoneyside", "SMM_OwnHoneyside", 0.0),
             glob("GLOB_OwnProudspire", "SMM_OwnProudspire", 0.0), glob("GLOB_OwnVlindrel", "SMM_OwnVlindrel", 0.0),
             glob("GLOB_OwnHjerim", "SMM_OwnHjerim", 0.0), glob("GLOB_HasAnnulmentDebt", "SMM_HasAnnulmentDebt", 0.0),
             glob("GLOB_WedPhase", "SMM_WedPhase", 0.0)]
    facts = [fact("FACT_Spouse", "MM_SpouseFaction", "Slop Multiple Marriages Spouses"),
             fact("FACT_MealReady", "MM_MealReadyFaction", "Slop Multiple Marriages Meal Ready"),
             fact("FACT_IncomeReady", "MM_IncomeReadyFaction", "Slop Multiple Marriages Income Ready"),
             fact("FACT_Fiance", "SMM_FianceFaction", "Slop Multiple Marriages Fiance"),
             fact("FACT_Asked", "SMM_AskedFaction", "Slop Multiple Marriages Asked"),
             fact("FACT_Newlywed", "SMM_NewlywedFaction", "Slop Multiple Marriages Newlywed"),
             fact("FACT_Guest", "SMM_GuestFaction", "Slop Multiple Marriages Wedding Guest"),
             fact("FACT_VanillaSpouse", "SMM_VanillaSpouseFaction", "Slop Multiple Marriages Vanilla Spouse")]
    groups = [Group("GLOB", 0, globs), Group("FACT", 0, facts), Group("BOOK", 0, books), Group("MGEF", 0, [mgef]), Group("SPEL", 0, [spel]),
              Group("NPC_", 0, [build_messenger_npc()]), Group("PACK", 0, packs), Group("QUST", 0, build_quests()), Group("DIAL", 0, dial), Group("DLBR", 0, dlbr),
              Group("SCEN", 0, [scene])]
    return groups, info_map, topic_map, voice_rows


def check_conditions(groups):
    """Every CTDA must use a condition function the vanilla data uses or this script adds, and no
    condition may still point at a vanilla marriage quest or scene that this plugin replaces."""
    known = {1, 47, 56, 58, 59, 67, 70, 71, 72, 74, 182, 249, 359, 403, 426, 550, 566}
    bad = []

    def walk(items):
        for it in items:
            if isinstance(it, Group):
                walk(it.children)
                continue
            ctdas = [raw[6:] for raw in it.subs if raw[:4] == b"CTDA"]
            for idx, c in enumerate(ctdas):
                func = struct.unpack_from("<H", c, CTDA_FUNC)[0]
                p1 = struct.unpack_from("<I", c, CTDA_P1)[0]
                if func not in known or (func in (56, 58, 59) and p1 == Q_WED) or (func == 550 and p1 == V_SCENE):
                    bad.append("%s %08X: func %d p1 %08X" % (it.typ, it.formid, func, p1))
                if c[0] & 0x01:
                    if idx + 1 >= len(ctdas) or struct.unpack_from("<H", ctdas[idx + 1], CTDA_FUNC)[0] != func:
                        bad.append("%s %08X: dangling OR on func %d at index %d" % (it.typ, it.formid, func, idx))
    walk(groups)
    if bad:
        raise SystemExit("bad conditions:\n  " + "\n  ".join(bad))


def write_map(info_map, topic_map):
    keys = sorted({k for _, k in info_map} | {k for _, k in topic_map})
    with open(MAP_PATH, "w", newline="\n") as f:
        f.write("// Generated by tools/gen_esp.py - do not edit.\n#pragma once\n\nnamespace DialogueMap\n{\n")
        f.write("\tenum class Topic : std::uint8_t\n\t{\n")
        for k in keys: f.write(f"\t\t{k},\n")
        f.write("\t};\n\n\tinline constexpr const char* kTopicNames[] = {\n")
        for k in keys: f.write(f"\t\t\"{k}\",\n")
        f.write("\t};\n\n\tinline constexpr const char* Name(Topic a_t) { return kTopicNames[static_cast<std::size_t>(a_t)]; }\n")
        f.write("\n\tstruct Entry { RE::FormID local; Topic topic; };\n\tinline constexpr Entry kTopics[] = {\n")
        for loc, k in topic_map: f.write(f"\t\t{{ 0x{loc:03X}, Topic::{k} }},\n")
        f.write("\t};\n\tinline constexpr Entry kInfos[] = {\n")
        for loc, k in info_map: f.write(f"\t\t{{ 0x{loc:03X}, Topic::{k} }},\n")
        f.write("\t};\n}\n")


def write_voice_map(rows):
    with open(VOICE_MAP, "w", newline="\n") as f:
        f.write("# own INFO (local)\tquest EDID\ttopic EDID\tvanilla INFO with the voice files\tresponses\n")
        for loc, q, tpc, van, n in rows:
            f.write(f"{loc:03X}\t{q}\t{tpc}\t{van:08X}\t{n}\n")


def check_templates(groups):
    """Ensure every NPC_ TPLT subrecord references a known NPC_ BaseID (never a REFR)."""
    own_npcs = set()
    bad = []

    def collect(items):
        for it in items:
            if isinstance(it, Group):
                collect(it.children)
            elif it.typ == "NPC_":
                own_npcs.add(it.formid)

    def walk(items):
        for it in items:
            if isinstance(it, Group):
                walk(it.children)
                continue
            if it.typ != "NPC_":
                continue
            for raw in it.subs:
                if raw[:4] == b"TPLT":
                    tplt_id = struct.unpack_from("<I", raw, 6)[0]
                    if tplt_id == 0 or tplt_id in KNOWN_REFR_IDS or (tplt_id not in KNOWN_NPC_TEMPLATES and tplt_id not in own_npcs):
                        bad.append("NPC_ %08X: invalid TPLT %08X (must reference a known NPC_ BaseID, not a REFR)" % (it.formid, tplt_id))

    collect(groups)
    walk(groups)
    if bad:
        raise SystemExit("bad templates:\n  " + "\n  ".join(bad))


def main():
    vm = json.load(open(os.path.join(HERE, "vanilla_marriage.json"), encoding="utf-8"))
    groups, info_map, topic_map, voice_rows = build(vm)
    nrec = sum(g.count() for g in groups)
    tes4 = Record("TES4", 0, [
        sub("HEDR", struct.pack("<fiI", 1.70, nrec, 0xF00)),
        sub("CNAM", zstr("Tester")), sub("SNAM", zstr("Slop Multiple Marriages - multiple spouses")),
        sub("MAST", zstr("Skyrim.esm")), sub("DATA", struct.pack("<Q", 0))], flags=TES4_FLAGS)
    blob = tes4.pack() + b"".join(g.pack() for g in groups)
    check_conditions(groups)
    check_templates(groups)
    os.makedirs(os.path.dirname(SEQ_PATH), exist_ok=True)
    with open(ESP_PATH, "wb") as f: f.write(blob)
    with open(SEQ_PATH, "wb") as f: f.write(u32(ID["QUST_Court"]))
    write_map(info_map, topic_map)
    write_voice_map(voice_rows)
    print("wrote %s (%d bytes), %d records" % (ESP_PATH, len(blob), nrec))
    for g in groups: print("  GRUP %-4s %d records" % (g.label, g.count()))
    print("infos: %d, topics: %d, voice rows: %d" % (len(info_map), len(topic_map), len(voice_rows)))


if __name__ == "__main__":
    main()
