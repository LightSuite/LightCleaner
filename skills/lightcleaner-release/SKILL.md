---
name: lightcleaner-release
description: Release and prerelease workflow for LightCleaner (version bump, packaging, repo hygiene, git/GitHub release, skills upkeep). Load before tagging or publishing.
---

# LightCleaner Release - Checklist

Only when the user explicitly asks to push/tag/release. No step softens:
a failed check stops the release.

## 1. Repo hygiene before any push

- No machine-specific data: grep (excluding `build/`, `dist/`, `.git/`,
  `data\winapp2.ini`) for usernames, `C:\Users\...` paths, `%TEMP%`
  paths, local config. `docs/screenshots/` holds only the sanitized
  shipped captures (`icon.png`, `main.png`, `collage.png`,
  `installer.png`, `quick-panel.png` — fresh default profile only).
- No stray files: `build/`/`dist/` gitignored; QA scripts stay in
  `build\qa\`, never committed.
- `data\winapp2.ini` is the official MoscaDotTo/Winapp2 snapshot; version
  and `data\WINAPP2-NOTICE.txt` current (`scripts\check-winapp2.ps1`).
- Skills under `skills/` reflect the latest audit lessons — update them
  for every new finding before tagging.
- **Pre-tag safety audit**: re-check level-2-eligible rules after any
  Winapp2/classifier change (shell/association/MIME/browser favicon/
  bookmark targets blocked or Aggressive; see `lightcleaner-qa`). New
  browser user-facing data must not enter Standard levels.
- **Manifests**: confirm BOTH `src\app.manifest` and
  `src\setup\setup.manifest` versions match `src\app_version.h`
  (`<version>.0`) — separate literals that have drifted before.
- Release notes call out safety changes (live-shell/MIME/association
  guards, bookmark exclusions, close-apps prompt close-only, item-level
  log limitation: ordered TXT = per-rule counters only, legacy CSV
  readable).

## 2. Version and checks

- Bump only in `src\app_version.h` (`LIGHTCLEANER_VERSION_*`).
- `scripts\build.bat` → `TEST_OK <n> checks` + `BUILD_OK`, zero warnings.
  `check-winapp2.ps1` → `UP_TO_DATE` or note upstream version in notes.
- Fresh-launch smoke: `%APPDATA%\LightCleaner` absent → launch
  `build\LightCleaner.exe`, verify title, Standard shows detected apps,
  Analyze works, sidebar icon crisp.

## 3. Package

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\release-local.ps1
```

Outputs `dist\LightCleaner-v<version>-win64.zip` + `.sha256` (exe,
scripts, resources, data, docs/screenshots, src, README/LICENSE/SECURITY)
and `dist\LightCleaner-v<version>-win64-setup.exe` + `.sha256`
(RCDATA 501; same exe copied as `Uninstall.exe`).

QA the installer without UAC: `LightCleanerSetup.exe --unattended
--dir "<sandbox>\app" --no-system` (payload hash, `Uninstall.exe`,
shortcuts exist), re-run for update, then `Uninstall.exe --uninstall
--unattended --dir "<sandbox>\app" --no-system` and poll until dir, temp
copy and shortcuts are gone. (`--auto` = internal self-elevated
continuation; normal UI launches the app unelevated on Finish when
checked.) Visual: setup + `--uninstall` UI via `PrintWindow`
(class `LightCleaner.Setup`), close with `WM_CLOSE`.

## 4. Git and GitHub release

- Conventional commit, English, imperative; one logical change. First
  push ever: `git init -b main`, remote
  `https://github.com/LightSuite/LightCleaner.git`, push `-u origin main`
  (requires `gh auth status` logged in).
- Pre-1.0 = prerelease (omit `--prerelease`/`--latest` only for stable):

```powershell
git tag v<version>
git push origin main --tags
gh release create v<version> dist\LightCleaner-v<version>-win64.zip dist\LightCleaner-v<version>-win64.zip.sha256 dist\LightCleaner-v<version>-win64-setup.exe dist\LightCleaner-v<version>-win64-setup.exe.sha256 --prerelease --title "LightCleaner v<version> (prerelease)" --notes "<markdown>"
```

- Notes: highlights (Standard/Expert, Session Guard, Winapp2 version,
  scheduler, startup, uninstaller), `TEST_OK n checks`, known limits
  (unsigned exe/AV heuristics, real scheduled run pending, screenshots).
- Verify: `gh release view v<version>` lists all four assets; `git
  status` clean. Leave `build\LightCleaner.exe` running and report
  URL, tag, version and checks honestly.
