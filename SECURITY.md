# Security Policy

## Reporting a vulnerability

Please do not open a public issue for security problems.

Use GitHub's private vulnerability reporting: open the repository **Security** tab and click **Report a vulnerability**. This sends the report privately to the maintainers.

Include as much detail as possible:

- Affected version (`LightCleaner vX.Y.Z`) and Windows build.
- Steps to reproduce or a proof of concept.
- Impact and any suggested fix.

## Scope notes

- LightCleaner never downloads or executes rule files. `data/winapp2.ini` is
  embedded declarative data; custom and Winapp3 `.ini` files are imported only
  by explicit user action and parsed as plain text.
- No telemetry, no network requests at runtime.
- Deletions are guarded by the deletion-pipeline invariants in `AGENTS.md`
  and validation in `src\platform\fs_clean.*`; the bundled Winapp2.ini snapshot is
  treated as opt-in and classified by the built-in risk classifier.
