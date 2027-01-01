# Slop Multiple Marriages 2.3.26

Marry as many NPCs as you like. The first marriage is the normal vanilla one. Every marriage after that goes through the mod's own quest, dialogue and ceremony, so no vanilla record is edited and load order doesn't matter.

## Supported Game Versions
- **Confirmed compatible:** **Skyrim Special Edition (SE 1.5.97)** and **Skyrim Anniversary Edition (AE 1.6.x, including 1.6.1170)** via `CommonLibSSE-NG` (`SKSE::VersionIndependence::AddressLibrary`, `StructCompatibility::Independent`).
- **Not supported:** **Skyrim VR** (`ENABLE_SKYRIM_VR OFF`).

## Requirements
### Required
- **Skyrim SE (1.5.97)** or **Skyrim AE (1.6.x)**
- **SKSE64** (matching your Skyrim version)
- **Address Library for SKSE Plugins** (matching your Skyrim version)
- **PapyrusUtil SE/AE** (required for spouse homes)
- **SKSE Menu Framework** (required for the in-game `F8` configuration window)

### Optional / Supported
- **Hearthfire** DLC (`HearthFires.esm` — adds three Hearthfire homes)
- **Slop Follower Framework** (`SFF.esp` — allows spouses to follow you; includes *"Last chosen home wins"* compatibility)
- **Fuz Ro D-oh - Silent Voice** (keeps silent subtitles readable for non-vanilla voice types)
- **JaySerpa's Amulets of Mara** (optional compatibility for removing spouses' Amulets of Mara)

## Install
Install `SlopMultipleMarriages-<version>.zip` with MO2 and enable `SlopMultipleMarriages.esp` (ESL-flagged). The archive includes the copied voice files (`Sound/Voice/SlopMultipleMarriages.esp`). Settings are stored in `SKSE/Plugins/SlopMultipleMarriages.ini` inside the mod folder.

## How the dialogue works (2.0)
- The plugin has its own copies of the vanilla marriage lines: the text is stored in the plugin, and the vanilla voice files are copied from `Skyrim - Voices_en0.bsa` and renamed to the plugin's lines (`tools/copy_voices.py`, run by `build.bat`).
- `tools/extract_vanilla.py` reads Skyrim.esm and the English string files and writes `tools/vanilla_marriage.json`. `tools/gen_esp.py` builds the plugin, `src/DialogueMap.inl` and `tools/voice_map.tsv`.
- Voice file names: first 10 characters of the quest EditorID, first 15 of the topic EditorID, the INFO FormID within the ESL (`00000xxx`), and the response number.
- Spouses with a voice type that has no vanilla marriage lines get the dialogue silent, with subtitles.

## Flow
| Step | What happens |
|---|---|
| First marriage | Vanilla, untouched. |
| Permission | Ask Maramal: "I'd like to marry again. (N gold)". N is 1000 for each spouse you have (2nd marriage 1000, 3rd 2000, ...). It only shows with enough gold. He answers with his vanilla voiced "Blessings of Mara upon you!" and you may propose again. |
| Courtship | Wear an Amulet of Mara. Candidates greet you with the vanilla lines (copied), and saying yes makes them your fiancé. |
| Journal | "A Wedding": arrange the wedding, then attend it (marker on the venue). |
| Arranging | Ask Maramal (vanilla "I'd like to have a wedding at the temple" line), or press **Arrange the wedding** in the planner (Wedding tab). Pick the venue and the officiant first. The wedding is held from the next day. Guests, your fiancé and the officiant run to the venue. |
| Venues | The Temple of Mara, or any spot you mark with the **Mark Wedding Venue** lesser power (given automatically). Stand where the couple should stand, facing where the altar should be. Marking scans nearby chairs, pre-arranges floor seats (up to 20 total), and displays 20-second glowing preview orbs for the officiant, couple, and seats (also toggleable via **Preview** in the F8 Wedding tab). Refuses during combat or with hostiles nearby. |
| Officiant | Maramal by default, or any NPC selected from the **Officiant** dropdown (close the menu, look at them with your crosshair, and reopen to pick them). The ceremony lines are voiced for voice types that have them; otherwise they show as silent subtitles. |
| Wedding day | When you arrive at the venue on or after the wedding day (indoors on entry, outdoors once the area loads), the seat limit is applied and the officiant, fiancé, and guests are placed directly at their altar markers, reachable free chairs, or temporary floor sit-markers (leaving anyone in combat or dialogue alone until they're free). Floor sit-markers are deleted when the wedding ends. Step up to the altar to begin the ceremony; a brief settle check (capped at 20 s) ensures the officiant, fiancé, and most guests are in place before the scene starts. Leaving the venue puts the wedding off until you return. |
| Active followers | **Settings -> Wedding**: **Active followers** controls what following companions do during the ceremony (**Off**, **Sit as guests** [default], or **Wait outside**), including followers who enter the venue shortly after you. The fiancé and officiant are always excluded from follower handling. |
| Reception & after | After saying "I do", you and your spouse exchange **Bonds of Matrimony** (equipped on your spouse) and guests remain seated at the venue through the reception so the officiant can finish their closing speech and you can choose your spouse's home or talk to guests. The reception ends when you leave the venue or click **End reception** in the Wedding tab. |
| Divorce & Annulment | Divorce any spouse via native dialogue (*"I think we should end our marriage."*) or the **Divorce...** button in the Spouses tab. Optional **Divorce penalties** (Settings -> Marriage, off by default): the annulment settlement is locked when each wedding is arranged (half the gold you carried at arrangement, minimum 100 gold). ~1 in-game day after a divorce, a **Courier** (voiced vanilla courier clone) approaches you outdoors in a settlement, delivers the immersion notice, and opens a two-choice popup to **Pay** or **Refuse to pay**. Pressing **Pay** without enough gold shows the exact missing amount and gives 3 days to pay Maramal (or via the F8 window). If you evade 3 real delivery attempts, the courier stops coming and the debt remains open at the original amount with no deadline or thugs until settled with Maramal or F8. You can also pay Maramal early at any time. While any annulment debt is unpaid, new marriages are blocked at every step (buying permission, proposing, arranging, and starting a wedding gathering) without discarding existing engagement/wedding progress. Missing the 3-day deadline (**Overdue**) sends periodic hired thugs in the wilderness and bars the ex-spouse until you pay the original debt. Clicking **Refuse to pay** is permanent: the debt rises by 50% (rounded up), the ex-spouse is permanently barred from remarriage/following even after paying, and paying only calls off the thugs. Killing the ex-spouse ends the debt with a hold bounty equal to the current debt. Turning the setting off pauses active debts and thugs. |
| Guests | Vanilla-style friends of both of you (controlled by **Invite friends**) plus the optional groups (other spouses, followers and housecarls, family, guild and faction members incl. Dawnguard/Volkihar and Solstheim, jarls and stewards where you're thane). On the wedding day, guests receive high-priority sit/stand packages (with random chatter/world-interaction interrupts locked) so existing spouses and overridden NPCs stay focused on the ceremony instead of sandboxing. Guests use nearby chairs and benches first; overflow guests without a seat sit cross-legged on the floor around the venue (and at seatless outdoor venues), and if sitting isn't possible they stand calmly as a backup. **Guest limit** selects **No limit**, **Number of seats**, or **Fixed number** (1-46, overrides seats when set). |
| Summon & Teleport | **Summon Maramal** button on the Wedding tab. Select a spouse in the **Spouses** tab to use **Summon** and **Teleport to** in the details pane (with a **Filter spouses...** search box when you have 6 or more spouses). |
| Spouse lines | Moving house, home-cooked meals and store gold. Each spouse has their own meal cooldown and earnings. The vanilla spouse keeps the vanilla quest's lines. |
| Reset the vanilla marriage | Resets the vanilla courtship, wedding and spouse quests so the next marriage is the vanilla one again. A vanilla spouse stays married through this mod (Tools -> Recovery). |
| Start over | **Mark \<NPC\> as spouse** and **Release all spouses and engagements...** (Tools -> Recovery). |
| Marry anyone | Hotkey or **Add \<NPC\>** button (Wedding -> Marriage Candidates): the NPC under the crosshair becomes a marriage candidate. |
| JaySerpa's Amulets of Mara | Uses the same amulet. Spouses take theirs off (optional, Settings -> Marriage). |
| Slop Follower Framework | While SFF manages a spouse, this mod leaves their protection flag alone. **Last chosen home wins** (Settings -> Home Life, on by default): for a spouse who is also an SFF follower, whichever home was chosen last is used. A custom home set in SFF replaces the marriage home when SFF dismisses them (if the marriage home is older than that recruitment). A marriage home chosen later replaces the SFF home: right away if they're not following, or when they're dismissed if they are. SFF itself isn't changed, so its window still shows its own home name. With the option off, SFF's custom home wins while they're dismissed and **Send to marriage home** clears SFF's leftover package. |

## Hotkeys
Every hotkey can be rebound in Settings with one key or two keys together (for example `Left Ctrl + F8`). Keys show by name everywhere, including the INI. Defaults: F8 opens the window, Marry anyone is unbound.

## Building
Run `build.bat` on the VM. The release zip, source zip and PDB go to `C:\dev\_build\SlopMultipleMarriages\release`, and existing archives are never overwritten. `tools/dump_esp.py` validates the plugin.

## Status
Built and checked for exports, untested in game. Read `SlopMultipleMarriages.log` when testing: it logs every mod line spoken (with the vanilla line it uses), the prompt fill count, and the vanilla quest state.

## Credits
- **SKSE64** (SKSE Team)
- **Address Library for SKSE Plugins** (meh321)
- **SKSE Menu Framework** (MIT)
- **PapyrusUtil SE/AE** (exiledviper & contributors)
- **Slop Follower Framework** (`SFF.esp`)
- **Fuz Ro D-oh - Silent Voice** (shad0wshayd3)
- **JaySerpa's Amulets of Mara** (JaySerpa)
- **CommonLibSSE-NG** (`CharmedBaryon/CommonLibSSE-NG`, MIT / GPL-3.0-or-later)
- **Mutagen (`Mutagen.Bethesda.FormKeys.SkyrimSE`)**, **spdlog**, **fmt**, **rapidcsv**

## License & AI Disclosure
- **License:** `GPL-3.0-or-later` (see `LICENSE`).
- **AI Disclosure (AI Assisted):** Developed with AI coding assistance (Claude / LLM tooling) for C++ SKSE plugin code, Python ESP/voice tooling, and documentation. All game-facing dialogue and voice files are extracted/copied from vanilla Skyrim assets at build time and are excluded from this repository.
