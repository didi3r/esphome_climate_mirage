# Notes for agents working on this repo

ESPHome external component `mirage` (IR climate for Mirage air conditioners), consumed by the owner's ESPHome
nodes directly from `github://didi3r/esphome_climate_mirage@main`. **Anything pushed to `main` ships on the next
compile of every AC node.**

Read [`docs/FINDINGS.md`](docs/FINDINGS.md) first. It has:

- the byte map and the raw remote captures every value came from (§2–§3),
- what was verified on real hardware and what was not (§6, §8),
- unit behaviours that look like bugs but are not — especially that the physical remote resends its own stale
  full state and overwrites HA changes (§7),
- how to debug a suspected misread with logs (§9), deployment and entity IDs (§10), a code walkthrough (§11),
  ESPHome 2026.11 API notes (§12) and the capture procedure (§13).

Rules of thumb:

- Don't change a bit value without a fresh capture from the real remote that proves it.
- Never set byte 5 `0x04` in normal frames (it toggles the display light).
- Keep the full-state model: every transmission carries the complete state, as the remote does.
- Test on the Office AC (`office-ac`) first; other units are in bedrooms.
