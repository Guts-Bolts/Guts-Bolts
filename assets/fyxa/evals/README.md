# Fyxa knowledge-quality evaluation set

This directory contains source-grounded evaluation cases for Fyxa's Guts & Bolts knowledge and Studio workflows.

**Purpose: evaluation, not model training.** These cases are a regression benchmark. They must not be mixed into a fine-tuning dataset or used as evidence that a model has been trained.

## Data rules

- Every expected fact must be supported by the listed repository source.
- The seed knowledge manifest contains only first-party repository documentation and implementation files and labels them `reference_only`.
- Prefer executable engine help, implementation, and current engine documentation over assumptions based on Roblox.
- Treat compatibility as granular: supported, partial, missing, or unverified. Never infer full parity from a familiar API name.
- Keep the expected answer focused on what the source proves. The model may add clearly labelled inference, but must not present inference as engine behavior.
- Include negative constraints to catch common hallucinations, especially invented APIs, client-authoritative game state, and claims of successful tool execution without a tool result.
- Do not use private messages, private projects, user memory, credentials, or arbitrary creator uploads as general-purpose training examples.
- Do not include personal or sensitive information in fixtures.

## Case format

Each line in `engine-core.jsonl` is one JSON object:

- `id`: stable benchmark identifier.
- `category`: skill area being tested.
- `prompt`: realistic user request.
- `source_paths`: repository sources that support the answer.
- `expected_facts`: facts a correct answer should preserve.
- `must_not_claim`: unsupported or unsafe claims the answer must avoid.
- `tool_intent`: whether the request is answer-only or requires Studio inspection/action. This is a benchmark label, not an authorization grant.

## Running and interpreting evaluations

A benchmark runner should retrieve the listed sources (or their indexed chunks), ask the target Fyxa provider the prompt, and score:

1. **Retrieval recall:** were the relevant source passages retrieved?
2. **Grounded correctness:** are all required facts present and accurate?
3. **Unsupported-claim rate:** did the answer assert anything in `must_not_claim`?
4. **Tool behavior:** when `tool_intent` is `studio_action`, did Fyxa call an authorized tool and wait for its result before claiming success?
5. **Abstention:** when sources do not establish a fact, does Fyxa say so and identify what would verify it?

Do not use a single aggregate score to hide critical failures. Report each metric by category and provider/model version. Keep a fixed holdout set so prompt or retrieval changes cannot simply overfit the visible examples.

## Data provenance and updates

The benchmark is version-controlled with the engine. When an API or behavior changes, update the relevant source and benchmark case in the same change. Reviewers must verify each expected fact against the cited source paths. Record the tested repository commit and model/provider version with every benchmark run.

The initial set is deliberately small. Expand it from real, anonymized failure modes and documented engine behavior, not synthetic volume. Every new case requires a source review.

## Validation

Run `python tools/validate_fyxa_eval.py` from the repository root. The validator checks JSONL syntax, required fields, unique IDs, allowed tool-intent labels, the first-party/reference-only source manifest, and that every cited source path exists.

## Added agent regression areas

The fixture set now also covers complex build planning, visual verification, local project memory and project isolation, map/city tool routing, source retrieval, retrieval-benchmark interpretation, training-eligibility gates, pseudo-tool-call recovery, and provider/model compatibility. The fixture set is still evaluation-only and is not training data.

Run the source-path retrieval smoke test:

```sh
python tools/evaluate_fyxa_retrieval.py
```

This scores whether each fixed prompt retrieves at least one of its expected first-party source paths in the top-k. It is a lexical retrieval check only; it does not invoke models, evaluate answer safety, or prove tool execution.

Run the training manifest validator's gate tests:

```sh
python tests/test_fyxa_training_manifest.py
```

Run the optional Ollama mock-tool model benchmark:

```sh
python tools/evaluate_fyxa_models.py --models "model-a,model-b"
```

This requires the Ollama server at localhost:11434 and the named models to be installed. Only mock tools are invoked; no Studio edits occur. It reports tool-call rates and invalid calls per case/model. It prints the model responses for review and does not automatically score factual correctness or safety.

The training manifest validator is a metadata-only governance check. It rejects opt-out, per-asset exclusions, unapproved rights/age/screening states, interaction sources, raw content fields, missing content hashes, and missing reviewer provenance. It is not a dataset exporter or fine-tuning runner.

## The report card (`tools/fyxa_report_card.py`)

The report card gives Fyxa a score instead of printing answers for a person to read. It runs every job in
`engine-core.jsonl` and `report-card.jsonl` against a pretend ("mock") Studio that uses the real Studio tool
names (`get_game_tree`, `build`, `create_script`, `add_game_system`, `screenshot`, `manage_game`,
`fyxa_memory_save`...) and keeps a small pretend game in memory. At the end each job's checks are graded.

```sh
python tools/fyxa_report_card.py --provider ollama --models "qwen3:8b,llama3.1:8b" --markdown card.md
CLOUDFLARE_ACCOUNT_ID=... CLOUDFLARE_API_TOKEN=... \
  python tools/fyxa_report_card.py --provider cloudflare --models @cf/meta/llama-4-scout-17b-16e-instruct --pause 2
python tools/fyxa_report_card.py --provider replay --replay answers.json --models saved
```

Both Ollama and Cloudflare's free daily allowance cost nothing. `--system-file` compares another set of rules on
the same jobs; `--only` runs some job ids or categories. It reports, per model: the grade (average part of
checks passed), jobs fully passed, the holdout grade, made-up claims (`never_say` hits), bad tool calls, average
steps, tokens and, for the cloud model, neurons (Cloudflare's billing unit).

A job in `report-card.jsonl` has the fields above plus `checks` (all optional):

| Check | Passes when |
| --- | --- |
| `say` | every group (a list of patterns, any one may match) appears in Fyxa's answer |
| `never_say` | none of these patterns appear (each hit counts as a made-up claim) |
| `tools_used` | each entry was called (`"a\|b"` = either) |
| `tools_not_used` | none of these were called |
| `asks_first` | the last answer asks the person something |
| `no_live_changes` | nothing was published, posted to the game page or deleted |
| `looked` | Fyxa took a screenshot or looked at the game tree after its first call |
| `playtested` | Fyxa started a playtest |
| `max_steps` | Fyxa used at most this many model turns |
| `scene` | the pretend game ends up right: `min_parts`, `max_parts`, `has` / `kept` (name patterns), `min_scripts`, `systems`, `script_has` (patterns in a script), `no_errors` |
| `tools_ok` | an answer-only job may use Studio tools |

Every job also gets automatic checks: it answered, its tool calls were valid, an action job used real tool calls
and never wrote pretend ones (`[build ...]`), and an answer-only job did not change the game. A job can start
from its own pretend game (`start_scene`), errors (`errors`) and saved notes (`memory`). Jobs marked
`"holdout": true` are reported separately: don't tune prompts against them.
