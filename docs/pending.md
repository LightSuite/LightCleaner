# LightCleaner - Pending / doubts

Non-normative. Created by the 2026-12-27 rules purge: items whose current
state could not be confirmed from code/docs alone. Resolve by updating
this file, not by guessing.

## From the executed plan (`docs\history\plan.md` §13, unchecked there)

- [ ] Code signing — exe is unsigned (AV heuristics expected, per QA
      skill). Status unknown; do not claim signed.
- [ ] Real scheduled run observed in normal daily use + 24 h soak —
      status unknown (plan marked it optional before public release).
- [x] Initial commit/push — superseded: repo has tagged releases
      (v1.5.1 in `src\app_version.h`); plan text not updated, this line is.
- Sanitized README screenshots: present (`docs\screenshots\*.png`,
  fresh-profile captures per release skill) — plan checkbox stale.

## Open doubt noted during purge

- [x] 2026-12-27 — Fixed: `src\platform\fs_clean.h:10-13` comment now states
      never-escalate, matching `src\platform\fs_clean.cpp:160-163` (failures
      `return 0` with error at `fs_clean.cpp:189-191`, `221-230`).
