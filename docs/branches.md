# Branches and versions

Every RAC-Native repository (the four ports and rac-engine) keeps the same layout.

| Branch | What it is | Who moves it |
| --- | --- | --- |
| `main` | the released game: what the Stable update channel builds (its release tags `vX.Y.Z`) | merged from `dev` at a release, never pushed to directly |
| `dev` | the one development branch: every change lands here first; the Development channel and the launcher's preview build it | pull requests and merges |
| `feat/<name>`, `fix/<name>`, `port/<name>` | short-lived work (e.g. `port/android`, `port/wiiu`); merged into `dev` and deleted, or deleted unmerged | their author |

No other long-lived branch. A feature that is not finished enters `dev` only behind an option that is off by default, or stays
on its `feat/` branch.

## The engine pin

`engine/` (the submodule rac-engine) is pinned to a **release** of the engine: a tag `vX.Y.Z` on rac-engine's `dev`
(rac-engine's CHANGELOG.md). Never to a commit between two releases, never to another branch. CMakeLists.txt says the same
version in `RAC_GAME_ENGINE_VERSION`, and the configure stops when engine/ is another one.

Moving to a newer engine is a commit of its own on `dev` ("Engine vX.Y.Z: ..."), after the short checks (docs/testing.md
in rac-engine: T0 and T1).

Checks:

- `python3 tools/check_engine_pin.py`: the pin is a release on rac-engine dev and matches RAC_GAME_ENGINE_VERSION.
- `git config core.hooksPath tools/hooks` once per clone: the pre-push hook runs that check on every push of `main` or `dev`.
- tools/setup.py warns when the pin is not a release.

## Test builds

A build given to testers carries a preview tag on `dev`, `vX.Y.Z-preview.N` (never a GitHub release: the Stable channel
ignores it). The window and the logs show `git describe`, so a report names exactly what was tested.
