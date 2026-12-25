---
name: lightcleaner-release
description: Release and prerelease workflow for LightCleaner (version bump, packaging, repo hygiene, git/GitHub release, skills upkeep). Load before tagging or publishing.
---

# LightCleaner Release - Checklist

Only run when the user explicitly asks to push/tag/release.

## 1. Repo hygiene before any push

- No machine-specific data: grep the repo (excluding `build/`, `dist/`,
  `.git/`, `data\winapp2.ini`) for user names, drive paths (`C:\Users\...`),
  `%TEMP%` paths or local config; `docs/screenshots/` holds only
  `icon.png` (sanitized captures only when produced from empty/test data).
- No stray files: `build/` and `dist/` are gitignored; QA scripts stay under
  `build\qa\` and are never committed.
- `data\winapp2.ini` is the official MoscaDotTo/Winapp2 snapshot; its version
  and notice (`data\WINAPP2-NOTICE.txt`) are current.
- Skills under `skills/` reflect the latest audit lessons (update them for
  every new finding before tagging).
- **Pre-tag safety audit**: statically re-check level-2-eligible rules after
  Winapp2/classifier changes (shell/association/MIME/browser favicon/bookmark
  targets must be blocked or Aggressive; see `lightcleaner-qa`). New browser
  user-facing data (`favicons*`, `Bookmarks.bak`, bookmark/sync DBs) must not
  be in Standard levels. Confirm BOTH `src\app.manifest` and
  `src\setup\setup.manifest` versions match `src\app_version.h` (`<version>.0`)
  before packaging — both are separate literals and have drifted before
  (`app.manifest` was stuck at 0.1.0.0, `setup.manifest` at 1.1.0.0).
- Release notes should call out safety changes: live-shell/MIME/association
  guards, bookmark favicon/backup exclusions, Expert Levels bar + All rules
  checkbox, Suppress alert popups option, manual close-running-apps prompt
  (close only, no reopen; schedules never close apps), and the item-level log
  limitation (CSV counters only).

## 2. Version and checks

- Single source: `src\app_version.h` (`LIGHTCLEANER_VERSION_MAJOR/MINOR/PATCH`,
  `_ANSI`, `_WIDE`). Bump only there.
- `cmd /c scripts\build.bat` -> `TEST_OK <n> checks` and `BUILD_OK`, zero
  warnings. `scripts\check-winapp2.ps1` reports `UP_TO_DATE` or note the
  upstream version in the release notes.
- Fresh-launch smoke: `%APPDATA%\LightCleaner` absent, launch
  `build\LightCleaner.exe`, verify title, Standard mode shows detected apps,
  Analyze works, sidebar icon crisp.

## 3. Package

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\release-local.ps1
```

Outputs `dist\LightCleaner-v<version>-win64.zip` + `.sha256` (zip contains the
exe, scripts, resources, data, docs/screenshots, src, README/LICENSE/SECURITY)
and `dist\LightCleaner-v<version>-win64-setup.exe` + `.sha256` (installer with
the app embedded as RCDATA 501; uninstaller is the same exe copied as
`Uninstall.exe`).

QA the installer without UAC using unattended flags (sandbox dir, no HKLM):
`LightCleanerSetup.exe --unattended --dir "<sandbox>\app" --no-system` (payload
hash, `Uninstall.exe`, Desktop/Start shortcuts exist), re-run for the update
case, then `"<sandbox>\app\Uninstall.exe" --uninstall --unattended --dir
"<sandbox>\app" --no-system` and poll until the dir, temp copy and shortcuts
are gone. `--auto` is the internal self-elevated continuation flag; when `--auto`
is used the installer exits right after the action, while the normal UI
launches the installed app unelevated on Finish (checkbox on). Visual check: launch setup UI and `--uninstall` UI, PrintWindow
capture class `LightCleaner.Setup`, close with WM_CLOSE.

## 4. Git and GitHub release

- Conventional commit, English, imperative: e.g.
  `feat: initial LightCleaner 0.1.0 release` (single logical change per commit).
- First push: `git init -b main`, `git remote add origin
  https://github.com/LightSuite/LightCleaner.git`, add, commit, push `-u origin
  main`. Requires `gh auth status` to be logged in (account LeSoviet has repo
  and workflow scopes).
- Pre-1.0 releases are published as **prerelease**:
  ```powershell
  git tag v<version>
  git push origin main --tags
  gh release create v<version> dist\LightCleaner-v<version>-win64.zip dist\LightCleaner-v<version>-win64.zip.sha256 dist\LightCleaner-v<version>-win64-setup.exe dist\LightCleaner-v<version>-win64-setup.exe.sha256 --prerelease --title "LightCleaner v<version> (prerelease)" --notes "<markdown>"
  ```
  (omit `--prerelease` for a stable release; add `--latest` for stable).
- Release notes: highlights (Standard/Expert, All apps global levels, Session
  Guard, bundled Winapp2.ini version, scheduler, startup manager, uninstaller
  leftovers), test result (`TEST_OK n checks`), known limitations (unsigned
  exe / AV heuristics, real scheduled run pending, screenshots not included).
- Verify: `gh release view v<version>` lists both assets; `git status` clean.
- Leave `build\LightCleaner.exe` running for the user and report the release
  URL, tag, version and checks honestly.
