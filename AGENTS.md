# keebart-display-presets — Agent Instructions

This file is auto-loaded by Vibe (and other agent harnesses) at the start of every session in
this project. Keep it current: when the stack, layout, or conventions change, update it.

## What This Project Is

Keebart display-presets: design and render OLED / Sharp MiP display images and animations for Keebart split keyboards via a browser simulator/designer or hand-written C renderers; CI builds firmware variants per preset.

- Run/build the project: `python3 preview.py`
- Run the tests: `.venv/Scripts/python.exe -m py_compile *.py` (runner: No local test runner; validation is GitHub Actions CI (build.py + gallery.py per pull request). Locally: .venv/Scripts/python.exe -m py_compile *.py — see `.vibe/references/testing-patterns.md`)

## Layout

```
.github/workflows/ (build-preset, contest-registration, test-on-keyboard) + pull_request_template.md
README.md (creator guide)
animation.py, build.py, contest_entries.py, gallery.py, keyboard_build.py, preview.py, publish_catalog.py, site_metadata.py, stack_usage.py (Python tooling)
presets/official/keebart_horizon/ and presets/community/<id>/ (preset.json + oled/ and/or sharp_mip/ preset.c + LICENSE)
preview/ (browser simulator, designer, guide, contest pages — HTML/CSS/JS)
sdk/ (oled_canvas.h, oled_preset.h, mip_canvas.h, mip_preset.h, mip_animation.inc, animation.h)
```

## Knowledge map — where AI-relevant docs live

One line per artifact. Every repo-relative path named in this section must exist (or be a
gitignored ephemeral dir) — enforced by the vibe-config guard tests.

1. `README.md` — creator guide, preset structure, build/preview/test commands, review and inclusion rules
2. `sdk/oled_preset.h` and `sdk/mip_preset.h` — the renderer API contracts (state fields, flags, bounds)
3. No docs/ knowledge dirs exist yet; create docs/adr/ when a decision needs recording

- `CONSTRAINTS.md` (repo root) — the measurable quality floor (numbers + enforcing commands),
  maintained by `constraint-driven-development`. Read it before writing code; never weaken it
  to make a change pass. The Definition of Done below points at it.

- `.vibe/references/` — workflow references: `ai-workflow.md` (per-task load order),
  `delegation-workflow.md` (who does the work: subagent vs. session), `definition-of-done.md`
  (the standing quality bar), `security-checklist.md`, `testing-patterns.md`,
  `performance-checklist.md`, `accessibility-checklist.md`, `observability-checklist.md`,
  `session-handoff-template.md` (task boundaries; scratchpad only, never committed).
- `.vibe/agents/` — persona definitions (`.md`) plus matching TOML subagent profiles spawnable
  by config name: code-reviewer,security-auditor,test-engineer,delegate-worker,comment-hunter,interrogator.
- `graphify-out/` — ephemeral full-repo graph for ad-hoc whole-repo questions (via the
  `graphify`/`understand-*` skills); gitignored, rebuilt per session, never committed.


## Conventions

- Python 3.10+ for all tooling; run commands from the repo root
- Preset folder IDs match [a-z][a-z0-9_]{0,31} and equal the preset.json `id`
- C renderers: bounded, integer-only drawing; no heap, sleeps, polling loops or device access; <=2 KiB static writable data, <=1 KiB stack per render path
- Animated presets: load `motion-skills:animation-principles` and `motion-skills:motion-art-direction` (skills of the `motion-skills` plugin in `~/.vibe/plugins/`) for easing, timing and what to animate. Adapt their numbers to the displays: 1-bit, <=10 fps, integer-only, durations quantized to whole 100 ms frames; keep animations procedural in `now_ms` — baked frame sequences exceed the 2 KiB static limit
- `presets/official/` is read-only; community designs live in `presets/community/<id>/` with a LICENSE
- Commit only the design folder; never commit compiled firmware, generated previews (site/, out/) or local settings
- Docs and comments in English

## Security

Follow `.vibe/references/security-checklist.md` (threat model, input validation, output-path containment, secrets/PII, dependency supply chain): threat model,
input validation, output-path containment, secrets/PII, dependency supply chain.
Hard rules: no secrets or real PII in code/logs/commits; no evaluation of input data as code;
clean error messages without stack traces.

## Git

- Default branch: `main`. Commit style: Short imperative subject line without trailing period (e.g. 'Pin firmware sources once per gallery build'); commit only the design folder for preset PRs.
  Merge policy: Pull requests into main; human maintainer review required before merge.
- Commit policy: pr-human-approval — who may create commits. `pr-human-approval` (default):
  the agent commits on feature branches, the human merges via PR. `agent-commits-per-slice`:
  the agent commits after each verified slice. `human-commits-only`: the agent never commits;
  it leaves a clean, verified working tree. The `guard-git-commit-push` hook enforces this,
  and pushing to the default branch is always denied (Pull requests into main; human maintainer review required before merge). The user can
  override the policy for a session in a prompt.
- Never commit build output, logs, or real data files (see the `guard-git-commit-push` hook).
- Record design decisions as ADRs (use `documentation-and-adrs`).

## Testing

- Test suite: `.venv/Scripts/python.exe -m py_compile *.py`; runner: No local test runner; validation is GitHub Actions CI (build.py + gallery.py per pull request). Locally: .venv/Scripts/python.exe -m py_compile *.py. Test files and fixtures:
  see `.vibe/references/testing-patterns.md`.
- Fixtures stay synthetic — never real personal data.
- Every behavioral change gets a failing-first test (red-green-refactor, see
  `test-driven-development`).
- The vibe-config guard tests (`test/vibe-config.tests.sh`, run with `bash test/vibe-config.tests.sh`)
  protect the `.vibe/` config itself; they register zero tests when `.vibe/` is absent.

## AI Assistant System (`.vibe/`)

The `.vibe/` directory is this project's AI setup. Vibe auto-loads `AGENTS.md` (this file);
the rest is used on demand:

- **`.vibe/skills/`** — the process skill pack (loaded via the `skill` tool). All skills are
  generic process skills and apply here; `using-vibe-stack-skills` is the meta-skill for picking
  the right one.
- **`.vibe/agents/`** — persona definitions (`code-reviewer,security-auditor,test-engineer,delegate-worker,comment-hunter,interrogator`, each `.md` + `.toml`). The
  TOML profiles make the personas spawnable by config name; their `instructions` just point
  at the `.md`, so the markdown stays the single source of truth. Reviewer/auditor profiles
  are report-only (`write_file`/`edit` disabled, shell tools `permission = "ask"`);
  `test-engineer` keeps the full tool set because it writes tests and runs the suite. Personas
  never invoke other personas — recommendations go in the report.
- **Built-in `explore` subagent** — read-only exploration (grep + file reads + skills).
  Delegate codebase searches to it and keep only its answer in the main context.
- **Delegation and sessions** — child agent / persona subagent for subtasks, searches and
  reviews inside the current session; `start_session` (attached, `new_worktree`) for
  independent parts that need their own branch/PR; small coherent changes stay in the main
  session. Every spawn message states the task and the expected report (minimum 40
  characters). Decision table and pitfalls: `.vibe/references/delegation-workflow.md`.
- **`.vibe/hooks.toml`** + **`.vibe/hooks/`** — project hooks, written in bash and run as
  `bash .vibe/hooks/<Name>.sh` (fresh process per event, JSON payload on stdin, answer via exit
  code + stdout, fail open on error). Prerequisite: bash where Vibe runs sessions —
  Git Bash on Windows (ships with Git for Windows), bash on Linux/macOS:
  `session-context` (session_start: branch + `git status` into new sessions),
  `guard-shell` and `guard-git-commit-push` (pre_tool deny matrices — command-shaped rules
  only: force-push, root deletes, `eval`/`iex`, forbidden commands and staged files,
  pushes to the default branch), `guard-file-write` (pre_tool on `write_file`/`edit`:
  denies writes into protected read-only dirs by path identity — the primary protected-dir
  enforcement), `guard-shell-audit` (post_tool on the shell tools: log-only, never denies),
  `run-fast-checks` (post_agent match `main`: the fast-check command once per main-agent
  turn, not after every edit — a hard failure returns as a deny, which post_agent injects as
  a retry message so the agent fixes its own output; the command must complete in seconds,
  never the full test suite; a commented-out post_tool per-edit alternative with path filter
  and debounce sits in `hooks.toml` — see `CONSTRAINTS.md`) and
  `run-tests-after-test-engineer` (post_agent). All hook behavior is covered by the
  vibe-config guard tests.
- **`.vibe/references/`** — `ai-workflow.md` (per-task load order: AGENTS.md + `git status` →
  graph/decision docs → source + tests → analyses on failure), `security-checklist.md`,
  `testing-patterns.md`, `definition-of-done.md`, `delegation-workflow.md`,
  `performance-checklist.md`, `accessibility-checklist.md`, `observability-checklist.md`,
  `session-handoff-template.md`.

## Definition of Done

Every change must clear `.vibe/references/definition-of-done.md`: verified at runtime,
covered by tests, scoped to the task, documented (ADR for design decisions),
security-reviewed, and human-approved before merge.
