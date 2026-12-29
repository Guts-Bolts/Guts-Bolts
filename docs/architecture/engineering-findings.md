# Engineering findings and priorities

A short, living list of real problems found by reading the code, with the files involved,
what a fix needs to prove, and where each one stands. Newest audit first. Keep it short:
when something is fixed, mark it done with its pull request and move on.

## December 2026 audit (founder handoff, sections 6 and 10)

### Top five, most serious first

1. **Uploads could set staff-only item settings** (security, both servers).
   `src/server/Server.cpp` upload saved the uploader's `meta` almost as sent, and the C++ server
   reads gift box, featuring, rating, group, favourites and price-cap fields from it. Both servers
   also let `clubGift`, `award`, `staffOffsale` and `limitedType` through.
   Fix: one list of server-only keys stripped on upload (`SERVER_META` / `kServerMeta`).
   Tests: `worker/test/upload-meta-guard.test.mjs`, `tests/ServerUploadMetaTests.cpp`.
   **Status: fixed in PR #527.**

2. **Windows builds broke: MSYS2 is retiring MINGW64** (build).
   `mingw-w64-x86_64-glfw` is gone, so `setup-msys2` 2.35 failed with "target not found".
   `install.py` used the same packages, so new Windows installs would break the same way.
   Fix: UCRT64 packages in `.github/workflows/build.yml`,
   `.github/workflows/trusted-self-hosted-windows-build.yml` and `install.py`.
   **Status: fixed in PR #511.**

3. **Roblox imports lose old-style joints** (compatibility).
   `src/scene/RobloxFile.cpp` (~line 1671): `Motor6D`, `Motor` and `Glue` have no branch and are
   dropped; `Weld`/`ManualWeld`/`Snap` become WeldConstraints without C0/C1. The engine already
   supports legacy joints (`SceneNode.h` `jointC0`/`jointC1`, `LuaInstance.cpp` ~3814). Rigs, NPCs,
   vehicles, doors and tools break.
   Test needed: `tests/RobloxJointImportTests.cpp` importing an `.rbxmx` with a Motor6D and an offset
   Weld; check `legacyJoint`, C0/C1 (scaled) and the part's position after a physics step.
   **Status: fixed in PR #528** (`tests/RobloxJointImportTests.cpp`).

4. **The C++ server is missing 31 rate limits the website server has** (abuse).
   `src/server/ServerShield.cpp` `kCostly` lacks party, calendar, jam, events/missions claim, watch,
   tourney, press, gamelist, poll votes, gamelog, con, space and journeys limits that
   `worker/server.js` (`COSTLY`, ~518-576, plus module tables) defines.
   Fix: add the rows; better, a node test that parses both tables and fails on a difference.
   **Status: fixed in PR #529** (`worker/test/server-rate-limit-parity.test.mjs`).

5. **Imported pictures don't show, and the import report hides what was skipped** (compatibility).
   Decals, Textures, GUI images and skies keep `rbxassetid://` links that nothing loads; Terrain,
   `Animation` objects and unknown classes are dropped without a note; the report only goes to
   Output and is capped at 30 notes. (`README.md`'s import notes are corrected in PR #528.)
   Also `LuaInstance.cpp` ~1622 turns `rbxassetid://N` into a Library id (wrong asset).
   **Status: pictures fixed in the Picture Perfect pull request** (`RobloxMesh::fetchPicture`, decal assets
   followed to their image, links written back on export, `tests/RobloxPictureImportTests.cpp`; the wrong
   Library id is gone). The report part was done in PR #530. Still open: Terrain, Animation objects.

### Owner decisions

- `admin.farmBanAll` (the poison ban) can be used by any staff member and bans (optionally
  permanently, plus device and network blocks), while `admin.ban`, unban and accepting appeals are
  official-account only (`worker/farmguard.js` ~294, `src/server/ServerFarm.cpp` ~293).
  **Decided (Dec 24, 2026): the owner chose to keep `farmBanAll` open to all staff**, so staff can
  clear Bolts farms without waiting for the owner. Single bans stay owner only. Not a bug: don't
  raise it again unless the owner asks.

### Other findings

- Backend parity: ~45 website-server requests (`ai.*`, `launchpad.*`, `team.*`, `bridge.*`, a few
  staff ones) answer "Unknown request." on the C++ server instead of a clear "main server only"
  message. C++ upload checks are weaker for models (no JSON check), accessories (no `node`) and
  faces (only 3 bytes of the PNG header). C++ `update` never sets `meta.updated`; the website server
  lets staff edit anyone's catalog item, C++ doesn't. Request size cap: 40 MB (worker) vs 64 MB (C++).
- No test runs one request list against both servers. Proposal: fixtures in `tests/parity/*.json`
  run by `worker/test/parity.test.mjs` and `tests/ServerParityTests.cpp`.
- Roblox import: WedgePart, CornerWedgePart and unions come in as blocks; UIPageLayout,
  UISizeConstraint, UITextSizeConstraint and CanvasGroup are dropped; GUI fonts aren't read;
  SurfaceGui/BillboardGui `Adornee` isn't linked; failed mesh downloads are retried for every part
  that shares the id; import never runs `ScriptCheck` on scripts. No binary `.rbxl` test exists.
- CI: GitHub often has no macOS machine free, so macOS/iOS jobs get cancelled after 15 minutes with
  no steps run. That is not a code failure; re-run the failed jobs.
- Payments: see `STRIPE_INTEGRATION_TODO.md`. Not production-ready until the whole lifecycle
  (purchase, webhook, refund, reconciliation, payouts) is tested end to end.
