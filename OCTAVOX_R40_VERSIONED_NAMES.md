# OCTAVOX / PitchLab — R40 VERSIONED-NAMES ROUND: the round-tagged plugin identity (side-by-side builds)

**Round:** R40 · **Core:** octavox-native 16.6.0 (UNCHANGED) · **Plugin identity:** 1.3.0 · **Branch:** r31-telemetry-demo
**User request (verbatim):** „PitchLab_Lagrange6_Balanced.vst3 - szeretném, ha bevezetnénk egy vst
verziózást a névbe. A probléma az, hogy mindig felül kell írjam a régit és a vst sem jelenik meg
ugyanazzal a névvel, nem tudom őket összehasonlítani."

---

## 1. THE PROBLEM, MADE PRECISE

The request names three coupled defects, and all three trace to the SAME root: the plugin's
VST3 identity was round-INDEPENDENT. Every delivery (R31…R39) shipped the exact same three
identity values, no matter which round built it:

| identity element | value in R31…R39 | consequence |
|---|---|---|
| bundle folder | `PitchLab_Lagrange6_Balanced.vst3` | every new round's install **overwrites** the previous one — the user must keep manual copies |
| factory display name | `PitchLab Harmonizer Lagrange6 Balanced` | the host's plug-in list shows **the same name** for every round — two installed builds are indistinguishable at a glance |
| processor class FUID | `{6F4E6258-9A31-42E1-8F3C-5A971D2B4E60}` | even with both bundles kept (e.g. the old folder renamed by hand), hosts key a plug-in by its **class FUID**, never by its folder or display name — two modules sharing one FUID cannot coexist as two plug-ins; the scan conflict silently resolves to one of them |

The third row is the decisive one and the least obvious: renaming the old `.vst3` folder (the
natural first try) changes NOTHING the host shows — the display name comes from the module's
registered factory, and the plug-in's IDENTITY is the class FUID. „a vst sem jelenik meg
ugyanazzal a névvel" is exactly this: the folder was renamed, the host list was not.

## 2. THE LAW (the round-tagged identity)

From R40 on, **every delivery round is part of the plugin's identity**, stamped from ONE
place — `#define OCTAVOX_BUILD_TAG_STR "R40"` in `vst3/octavox_build_config.h` (the single
identity authority; CMake parses the tag OUT OF THE HEADER for the bundle directory name, so
the two can never drift):

1. **the display name** carries the tag — `PitchLab Harmonizer Lagrange6 Balanced R40` —
   so two installed rounds are told apart at a glance in any host's plug-in list;
2. **the bundle base name** carries the tag — `PitchLab_Lagrange6_Balanced_R40.vst3` —
   so no round's install ever overwrites a previous round's folder;
3. **the class FUIDs are MINTED PER ROUND** — `tools/mint_round_fuids.sh R40` deterministically
   derives the processor + factory FUID of all NINE build variants as the first 16 bytes of
   `sha256("PitchLab round-tagged deterministic FUID mint v1 (2026-12-04) :: <kind> UID for
   the PitchLab Harmonizer <VARIANT> variant :: <ROUND>")` — the exact convention of the R21
   Hybrid mint (whose namespace was reproduced byte-exactly before this law was written:
   `bd4a5ddf24b12c39dd2b7f74a7a867cb`). This round's shipped identity:
   `processor {2463B082-0D3A-BAAD-5CB5-B374A4A5F9BE} · factory {C4577231-FB3D-EB97-118C-9C5C0563CC7C}`.

**The compatibility record** (each implication deliberate, none accidental):

* the R16–R39 lineage FUIDs are **RETIRED with the installed older builds**: a session saved
  with an old round keeps loading that old round (the host stores the FUID it instantiated);
  deleting an old build removes only the inserts that explicitly reference it — the intended,
  documented price of true side-by-side versions;
* the state blob is **round-INDEPENDENT**: `'OVR1' v5` never carried the class identity, and
  a blob saved by any round restores in any other (the compile-time selections stay
  authoritative — the R21 law, unchanged);
* the `LAGRANGE6Q+DECIMATED` auxiliary stops **sharing** the Lagrange6-Balanced class FUID
  (two build variants with one class identity could never coexist either — a latent conflict
  of its own, closed by the same law);
* `kPluginVersion` 1.2.0 → **1.3.0** (the versioned-build round; the 16.6.0 DSP core, the
  50-parameter host surface and the state layout are UNCHANGED).

## 3. THE PROOF (the coexistence probe — `vst3/octavox_r40_coexistence.cpp`)

The crown proof of the round runs on the two REAL shipped bundles — the previous delivery
(`PitchLab_Lagrange6_Balanced.vst3`, extracted from the delivered R38 zip) and this round's
build — loaded **simultaneously into one process** (two real `dlopen()`s of distinct `.so`
files exporting identical symbol names), which is exactly the situation in a host whose
plug-in folder contains both rounds:

| law | measured |
|---|---|
| both modules load, each factory answers with its OWN class | ok (R40: `2463B082…`, lineage: `6F4E6258…`) |
| the processor class FUIDs differ | ok — **two distinct plug-ins for the host** |
| the registered names differ exactly by the round tag | ok — `…Balanced` vs `…Balanced R40` |
| both expose the identical host surface | ok — 50 parameters (ids 0..49) |
| lockstep audio, pitch −5 st, all-wet, 3 s | **144 000 / 144 000 samples BIT-IDENTICAL** — the round changed the identity, not the sound |
| the saved state blobs across the two rounds | ok — `'OVR1'` v5, 552 bytes, **BYTE-IDENTICAL** |
| the old round's blob restored into BOTH engines | ok — post-restore lockstep **BIT-IDENTICAL** (old sessions' settings carry into the new round) |

## 4. THE GATES

* **wrapper suite 22 → 23** — the new `identity_round_tag_r40` case pins the law five ways:
  the tag itself (`R<digits>`), the display name (ends with the space-separated tag, keeps the
  `PitchLab Harmonizer` identity), the bundle law (`PitchLab_<Variant>_<Tag>.vst3`,
  `bundleFileName()` exact), **the side-by-side law** (both the processor and the factory FUID
  differ from the retired lineage identities — if this ever fails after a round bump, the FUID
  matrix was not re-minted), and the version string.
* **UI golden frame re-pinned** `0x6ea5817f05d2f2a9 → 0x9574cf7dcb479c22` (DELIBERATE identity
  change, documented): the editor header's variant label gained the round tag — the label now
  comes from `build::kPluginDisplayName` directly (no hardcoded copy left in the test).
* The CMake ↔ header bundle-name parity remains enforced by the module-integration tests
  (they locate the bundle THROUGH the header).

## 5. THE FULL MATRIX (core 16.6.0 / identity 1.3.0 — all green, `octavox-work/r40/evidence/`)

| leg | result |
|---|---|
| core suite | **147/147 Release** (26.2 s) **AND 147/147 ASan/UBSan** (143.3 s) — every pinned number UNCHANGED (the four r15 hashes, all r35–r38 gates) |
| wrapper suite | **23/23** (the new identity case + the full state v5/v4/v3/v2 chain) |
| module integration (the shipped `.so`) | **19/19** — real dlopen + factory + interface contract, bit-exact vs the hand-driven core |
| UI suite (real X11 under Xvfb) | **13/13** — incl. the X11 pixel-identity attach + the re-pinned golden frame |
| Steinberg validator | **47/47** |
| coexistence probe | **ALL LAWS HOLD** (§3) |
| Linux machine-code record | ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 — IDENTICAL counts to the R35–R38 twins |
| moduleinfo.json | carries the round-tagged name, CID and version 1.3.0 (the Windows twin's byte-identity check unchanged) |

## 6. WHAT THIS MEANS IN PRACTICE (the A/B workflow the request asked for)

1. extract the R40 zip next to the previous round's bundle — **nothing is overwritten**
   (`…Balanced_R40.vst3` beside `…Balanced.vst3`);
2. rescan the plug-ins in the host: **both rounds appear** as separate plug-ins
   (`PitchLab Harmonizer Lagrange6 Balanced` and `… Balanced R40`);
3. put them on two tracks with identical settings and compare — the probe's §3 table is the
   offline guarantee of what you will hear: the two rounds' audio is bit-identical this time
   (no DSP change), so a difference you ever hear between two rounds is a REAL DSP change,
   never an identity artifact;
4. keep or delete old rounds freely: deleting a round removes only inserts that explicitly
   reference it.

## 7. DOCUMENTED LIMITS

* The Windows PE32+ twin is **not rebuilt in this environment** (the Zig toolchain is absent
  after the sandbox reset — the same honest note as R38); CI builds and machine-code-verifies
  it on every push (`pitchlab-windows-x64-vst3` artifact).
* Host-side duplicate-class behavior varies by vendor (some hosts list duplicates of one FUID,
  some keep only one) — the round-tagged mints make the law PORTABLE: distinct FUIDs coexist
  everywhere.
* The dual-nulltest tool's hardcoded class constants were re-minted for R40 (it is not part of
  the CI matrix; kept correct for offline use).

*Delivery: `public/PitchLab_R40_VersionedNames_VST3.zip` — the Linux bundle + this report +
package README + the full verification logs + the coexistence probe's output + the editor
screenshots, with the `.sha256` sidecar.*
