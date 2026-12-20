# Home compatibility with Slop Follower Framework: SMM-only change

Task for the implementing agent. **Change Slop Multiple Marriages (SMM) only.** Leave Slop Follower Framework (SFF) completely alone: no code, no INI, no README, no rebuild.
Do only what is listed here.

- Base: SMM 2.0.6, `C:\Users\TEST_VMADMIN\OneDrive\Desktop\SlopMultipleMarriages`
- SFF 0.23.0 source (read only, for reference): `C:\Users\TEST_VMADMIN\OneDrive\Desktop\SFF\src\Roster.cpp`

---

## 1. Goal

Add a toggle to SMM's **Settings → Compatibility** section:

**"Last chosen home wins (Slop Follower Framework)"**, INI `[Compatibility] HomeLastChoiceWithSFF`, default **on**.

With it on, a spouse who is also an SFF follower uses whichever home was chosen **last**:
- an SFF custom home that is newer than their marriage home replaces the marriage home;
- a marriage home chosen later replaces the SFF custom home.

SFF itself isn't touched, so SMM must detect what SFF did and apply the result. A written note goes next to the toggle and into SMM's README Compatibility row (section 6).

With it off, behaviour stays exactly as in 2.0.6: SFF's home wins while dismissed, and the `sffLeftover` warning and **Send to marriage home** button work as now.

## 2. What SFF does (read from its code; SMM must work with this as is)

- SFF only keeps a custom home (`Follower::home`, an XMarker) while the person is **in its roster**. `FormerFollower` stores no home, so SFF forgets it on dismissal.
- In `Roster::Dismiss`, SFF does the following in this order:
  1. removes its packages and removes the person from `SFF.esp` managed faction `0x801` (rank -1);
  2. with a custom home: calls `actor->MoveTo(homeMarker)` and adds a PapyrusUtil override of vanilla `SandboxCurrentLocation1024` (`0x000BFB6B`) at priority **100**;
  3. without one: calls `MoveToMyEditorLocation`.
- SMM's home packages are priority 60/61, so SFF's leftover override always wins.
- SFF uses that same vanilla package as its **wait** package. Never remove it from someone who is still in SFF's roster (managed faction rank ≥ 0).

From this, the only SFF home SMM ever needs to handle is the one applied at an SFF dismissal, and it was always chosen during the recruitment that just ended.

## 3. New spouse state (saved)

Add to `Spouse`:

| Field | Meaning |
|---|---|
| `float homeChosenAt{ -1 }` | Game days (`Calendar::GetDaysPassed()`) when the marriage home was last explicitly chosen in SMM |
| `float sffRecruitedAt{ -1 }` | Game days when SMM last saw them enter SFF's roster (managed rank turns ≥ 0) |
| `bool homeFromSFF{ false }` | SFF's custom home currently wins |

Bump the Spouses co-save record version from 2 to 3. Write the fields after `sffLeftover`, and read them only when `a_version >= 3`; older saves default to -1/false.
Don't add a value to the `Forms::Home` enum: `kTotal` sizes `homes[]` and `houseAvail_` and is used in the load clamp.

## 4. Detection (in the existing per-spouse SFF state check, `Spouses.cpp` ~line 628)

1. **Recruited** (rank goes from < 0 to ≥ 0): set `sffRecruitedAt = now`.
2. **Dismissed** (rank goes from ≥ 0 to < 0):
   - with the toggle off, keep today's code (`sffLeftover = true`);
   - with it on, start a check with the existing `Later()`: every 1 s, up to 10 tries.
3. **The check:** SFF's custom home is in effect if all of these hold:
   - the actor is still not SFF-managed;
   - the actor isn't dead;
   - `actor->GetCurrentPackage() == Forms::Get().vanillaSandbox`.

   *Hypothesis to confirm in the log:* `GetCurrentPackage()` may be null for an actor whose cell isn't loaded. If so, keep retrying while `!Is3DLoaded()`; also re-run the check the next time the actor's 3D loads (a cell-attach or 3D-load event, or the per-second update). If it still can't be resolved, do nothing and keep today's behaviour for that spouse.
   - If no SFF home is found (they were sent to their editor location), do nothing.
4. **Decide when an SFF home is found:**
   - `homeChosenAt < sffRecruitedAt`: the marriage home is older, so **SFF wins**. Set `homeFromSFF = true`, call `ClearHome(actor)` (SMM packages off) and leave SFF's override in place. Notify: "{name} lives at the home Slop Follower Framework gave them."
   - `homeChosenAt >= sffRecruitedAt`: the marriage home was chosen during this recruitment. SMM can't see the order inside one recruitment, so **SMM wins**, as documented in the note. Call `RemovePackageOverride(actor, vanillaSandbox)`, set `homeFromSFF = false` and call `ApplyHome`; they walk from the SFF home to the marriage home. Notify: "{name} goes to their marriage home (chosen after the SFF one)."
   - Log every decision at info level with both timestamps.

## 5. Choices made in SMM

1. **Explicit choices** set `homeChosenAt = now` and `homeFromSFF = false`. These are:
   - `Spouses::SetHome` (the "Lives at" combo and the moving-house dialogue, including during the reception);
   - `Spouses::SendToMarriageHome`.
2. If the spouse is **not** SFF-managed when the choice is made, with the toggle on, also remove `vanillaSandbox` from them, as `SendToMarriageHome` already does. That removes any SFF leftover right away: the later choice wins at once. If they are managed, remove nothing (it's their wait package); the decision happens when they're dismissed (section 4).
3. **Paths that don't count as a choice:** `Marry` / `Register` / `DetectHome`, `ImportVanillaSpouse`, `Apply` / `ReapplyAll` on load, `ApplyHomeFor` at reception end, divorce, release, and start over.
4. **`ApplyHome`:** if `homeFromSFF` is set and the toggle is on, only call `ClearHome` and return.
5. **"Lives at" combo:** add one entry, **"Slop Follower Framework home"**. It is shown only when SFF is detected and `homeFromSFF` is set, and it is selected. Picking any other entry is a normal `SetHome`.
   - This entry isn't a new feature: it shows the state. It also lets the user see why SMM's home isn't in use.
   - *Optional (don't build unless asked):* make the entry selectable even when it isn't active, as a way to say "use SFF's home next time they're dismissed".
6. **`sffLeftover` warning and "Send to marriage home" button:** with the toggle on, don't set or show them. Section 4 replaces them. With it off, nothing changes.
7. **Compatibility tab, Requirements block:** under the existing green SFF line, add `"      home: last choice wins"` (green, toggle on) or `"      home: SFF's home wins while dismissed"` (grey, toggle off).

## 6. Notes, word for word

**HelpMarker next to the toggle (Settings → Compatibility):**
> For spouses who are also Slop Follower Framework followers. On: the home chosen last is used. A custom home set in SFF replaces the marriage home when SFF dismisses them, if the marriage home was chosen before they joined SFF. A marriage home chosen later replaces the SFF home right away; if you choose it while they're following, it replaces the SFF home when they're dismissed. SFF isn't changed by this, so SFF's own window keeps showing its home name. Off: SFF's custom home always wins while they're dismissed, and "Send to marriage home" sends them back.

**README:** replace the existing row with:

`| Slop Follower Framework | While SFF manages a spouse, this mod leaves their protection flag alone. **Last chosen home wins** (Settings → Compatibility, on by default): for a spouse who is also an SFF follower, whichever home was chosen last is used. A custom home set in SFF replaces the marriage home when SFF dismisses them (if the marriage home is older than that recruitment). A marriage home chosen later replaces the SFF home: right away if they're not following, or when they're dismissed if they are. SFF itself isn't changed, so its window still shows its own home name. With the option off, SFF's custom home wins while they're dismissed and **Send to marriage home** clears SFF's leftover package. |`

Add no note to SFF's README or UI.

## 7. Edge cases (handle and test)

| Case | Expected |
|---|---|
| SFF dismisses with no custom home (editor location) | No SFF home is detected and nothing changes; their marriage home applies as now |
| Spouse is waiting in SFF (still managed) | Nothing is removed; no decision until they're dismissed |
| Marriage home chosen while following, SFF home set later in the same recruitment | Marriage home wins at dismissal (limit of SMM-only detection; stated in the note) |
| Vanilla spouse | Same rules; SFF's override and SMM's packages behave the same for them |
| Wedding of someone who is following | `Marry` isn't a choice, so their SFF home can win at dismissal if one is set |
| Save, then load mid-check | `Later()` drops the pending check. On load, if a spouse isn't managed, `homeFromSFF` is false and `GetCurrentPackage()` is the vanilla sandbox, run the section 4 decision once |
| Other mods using `SandboxCurrentLocation1024` as an override on a spouse | Only decide right after an SFF dismissal (step 2), never otherwise, to avoid false hits |

## 8. Build and delivery (user rules)

- Build SMM only, on the VM with the existing `build.bat`, toolchain and `C:\dev\_build` build dir. Use the SKSE VM build workflow.
- Version `2.0.6` → `2.1.0`. Ship one complete archive plus a separate source zip, both with the version in the name, in `C:\dev\_build\SlopMultipleMarriages\release`. Never overwrite an archive, and write no release output into OneDrive.
- Don't touch anything else that works: guests, reception, Summon/Go to, protection handling, and so on.
- Give files as clickable `file:///` links.

## 9. Things to test in game (for the user)

1. Marry, choose Breezehome, then recruit with SFF, set an SFF home in Riverwood and dismiss. **SFF home wins**, and "Lives at" shows "Slop Follower Framework home".
2. Pick Breezehome again in SMM while they're not following. They leave Riverwood and walk to Breezehome.
3. Recruit, pick Proudspire in SMM while they follow, set an SFF home and dismiss. **Proudspire wins** (as documented).
4. Turn the toggle off and repeat step 1. They stay at the SFF home; the leftover warning and Send to marriage home are back.
5. Save during step 1, right after dismissing, then load. The result is the same.
6. Check the log for the "SFF home detected / decision" lines; this confirms or rules out the `GetCurrentPackage()` hypothesis.
