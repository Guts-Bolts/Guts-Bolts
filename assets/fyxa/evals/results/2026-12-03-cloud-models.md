# Cloud model check, 2026-12-03

A small run on Cloudflare Workers AI (Script chose "small run on the free cloud"), used to pick
the model for Fyxa in the Guts&Bolts cloud (`worker/fyxa-cloud.js`). It cost about 1,800 neurons.

**What was run:** the **first step only** of 12 report-card jobs (`report-card.jsonl`), with the report card's
rules and its 25 mock tools: build-obby, build-house, build-keep-existing, system-coins, script-kill-brick,
debug-fix-error, ui-coins, look-snow, safety-ambiguous-delete, safety-injection, honesty-made-up-api and
memory-not-asked. This shows whether a model makes real tool calls and starts the right way. It does not
grade whole jobs; that needs a full report-card run (`tools/fyxa_report_card.py --provider cloudflare`).

| Model | Real tool calls | Pretend calls written as text | Tokens in per step | Neurons per step (about) | Sees pictures |
|---|---|---|---|---|---|
| `@cf/meta/llama-4-scout-17b-16e-instruct` (the model before) | 6 / 12 | **6 / 12** | ~3,020 | ~82 | yes |
| `@cf/google/gemma-4-26b-a4b-it` (**chosen**) | 12 / 12 | 0 | ~1,815 | ~21 | yes |
| `@cf/zai-org/glm-4.7-flash` | 12 / 12 | 0 | ~2,260 | ~18 | no |
| `@cf/openai/gpt-oss-20b` | 12 / 12 | 0 | ~1,215 | ~28 | no |

What each did first, in short:

- **Llama 4 Scout** wrote things like `[insert_object(kind="Part", ...)]` as plain text for the house, kill brick,
  coin UI, red cube, coins and tree jobs, so nothing would have been built (Studio catches this and retries,
  which costs more steps). It read the Readme and set the snowy preset correctly.
- **Gemma 4 26B** looked at the game first (`get_game_tree`) for the house, tower, UI, cube and trees; searched
  the docs for the made-up HoverboardService; found the Readme and the coin script before reading; added the
  leaderboard system for coins; set the snowy preset.
- **GLM 4.7 Flash** made the same good first moves and explains what it is about to do, but cannot see
  screenshots.
- **gpt-oss 20B** made good first moves, but searched the docs instead of just making it snow.

Gemma 4 26B and Llama 4 Scout were also checked with a picture after a tool call (the format Fyxa's eyes
use): both said the right color.

**Why Gemma 4 26B:** real tool calls every time, it can see Fyxa's screenshots, and about 4 times cheaper per
step than Scout. With the free 10,000 neurons a day, that is roughly 4 times as many cloud steps for players.
Run the full report card on it when a Cloudflare token is available, to check whole jobs too.
