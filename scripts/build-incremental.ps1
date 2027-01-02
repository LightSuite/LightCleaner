# Incremental compile+link for LightCleaner (invoked by scripts\build.bat).
# Recompiles only sources whose .cpp or tracked headers changed (via .d
# dependency files from -MMD) and relinks only when an object changed.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

$running = Get-Process -Name LightCleaner -ErrorAction SilentlyContinue
if ($running) {
    Write-Host "error: LightCleaner.exe is running (pid $($running[0].Id)). Close the app before building."
    exit 1
}

$cxxflags = @('-std=c++17','-O2','-Wall','-Wextra','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-Isrc','-Isrc\core','-Isrc\platform','-Isrc\ui')
$ldlibs = @('-lgdiplus','-ldwrite','-lgdi32','-luser32','-lshell32','-lshlwapi','-lcomdlg32','-lcomctl32','-lole32','-loleaut32','-luuid','-ladvapi32','-ldwmapi','-ltaskschd','-lwinhttp','-lbcrypt','-lversion','-lntdll')
$peflags = @('-Wl,--major-subsystem-version,6,--minor-subsystem-version,0')
# Static GCC/C++ runtime *and* winpthread: a setup/portable exe must not depend on
# MSYS2 runtime DLLs (libwinpthread-1.dll) being present on a clean Windows host.
$ldstatic = @('-static','-static-libgcc','-static-libstdc++')

$objDir = 'build\obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

function Get-ObjPath([string]$src) {
    $name = ($src -replace '[\\/:\.]', '_')
    return Join-Path $objDir ($name + '.o')
}

function Test-NeedsRebuild([string]$src, [string]$obj) {
    if (-not (Test-Path $obj)) { return $true }
    $objTime = (Get-Item $obj).LastWriteTime
    if ((Get-Item $src).LastWriteTime -gt $objTime) { return $true }
    $dep = $obj -replace '\.o$', '.d'
    if (-not (Test-Path $dep)) { return $true }
    $text = (Get-Content $dep -Raw) -replace '\\\r?\n', ' '
    $colon = $text.IndexOf(':')
    if ($colon -lt 0) { return $true }
    $rest = $text.Substring($colon + 1)
    foreach ($token in ($rest -split '\s+' | Where-Object { $_ })) {
        $depPath = $token.Trim('"')
        if ((Test-Path $depPath) -and ((Get-Item $depPath).LastWriteTime -gt $objTime)) {
            return $true
        }
    }
    return $false
}

function Quote-Arg([string]$value) {
    if ($value -match '[\s"]') {
        return '"' + ($value -replace '"', '\"') + '"'
    }
    return $value
}

function Build-ObjectSet([string[]]$sources, [string]$label) {
    $objects = @()
    $cores = [Environment]::ProcessorCount
    $jobCount = [Math]::Min(8, [Math]::Max(1, $cores))
    $running = @()
    $failed = $null
    $rebuilt = 0
    foreach ($src in $sources) {
        $obj = Get-ObjPath $src
        $objects += $obj
        if (-not (Test-NeedsRebuild $src $obj)) {
            continue
        }
        while ($running.Count -ge $jobCount) {
            $running = @($running | Where-Object { -not $_.Process.HasExited })
            if ($running.Count -ge $jobCount) {
                Start-Sleep -Milliseconds 20
            }
        }
        Write-Host "  CXX $src"
        $dep = $obj -replace '\.o$', '.d'
        $argList = @($cxxflags) + @('-MMD', '-MP', '-MF', $dep, '-c', $src, '-o', $obj)
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = 'g++'
        $psi.Arguments = (($argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $false
        $proc = [System.Diagnostics.Process]::Start($psi)
        $running += [PSCustomObject]@{ Process = $proc; Source = $src }
        $rebuilt++
    }
    foreach ($job in $running) {
        $job.Process.WaitForExit()
        if ($job.Process.ExitCode -ne 0 -and -not $failed) {
            $failed = $job.Source
        }
    }
    if ($failed) {
        throw "compile failed: $failed"
    }
    Write-Host "$label`: $rebuilt recompiled, $($sources.Count) total"
    return $objects
}

function Test-NeedsLink([string]$exe, [string[]]$objects, [string[]]$extraInputs) {
    if (-not (Test-Path $exe)) { return $true }
    $exeTime = (Get-Item $exe).LastWriteTime
    foreach ($o in ($objects + $extraInputs)) {
        if ((Test-Path $o) -and ((Get-Item $o).LastWriteTime -gt $exeTime)) { return $true }
    }
    return $false
}

$sharedSources = @(
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$guiOnlySources = @(
    Get-ChildItem 'src\*.cpp' -File
    Get-ChildItem 'src\ui\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique
$guiOnlySources += 'src\setup\setup.cpp'

$testOnlySources = @(
    Get-ChildItem 'src\tests\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$packedWinapp2 = 'build\winapp2.lznt1'
$packScript = 'scripts\pack-winapp2.py'
$packStale = -not (Test-Path $packedWinapp2)
if (-not $packStale) {
    $packTime = (Get-Item $packedWinapp2).LastWriteTime
    if (((Get-Item 'data\winapp2.ini').LastWriteTime -gt $packTime) -or
        ((Get-Item $packScript).LastWriteTime -gt $packTime)) {
        $packStale = $true
    }
}
if ($packStale) {
    Write-Host '  PACK data\winapp2.ini'
    & python $packScript 'data\winapp2.ini' $packedWinapp2
    if ($LASTEXITCODE -ne 0) {
        throw 'winapp2 pack failed'
    }
    $packStale = -not (Test-Path $packedWinapp2)
}

$resObj = 'build\LightCleaner.res'
$resInputs = @('resources\LightCleaner.rc', 'resources\lightcleaner.ico',
               'src\app_version.h', 'src\app.manifest',
               'data\builtin_rules.ini', $packedWinapp2, 'data\WINAPP2-NOTICE.txt')
$resStale = -not (Test-Path $resObj)
if (-not $resStale) {
    $resTime = (Get-Item $resObj).LastWriteTime
    foreach ($inputPath in $resInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $resTime)) {
            $resStale = $true
            break
        }
    }
}
if ($resStale) {
    Write-Host '  RC resources\LightCleaner.rc'
    & windres -I src -I resources resources\LightCleaner.rc -O coff -o $resObj
    if ($LASTEXITCODE -ne 0) {
        throw 'resource compile failed'
    }
}

$sharedObjects = @()
try {
    Write-Host 'incremental build:'
    $sharedObjects = Build-ObjectSet $sharedSources 'shared'
    $guiOnlyObjects = @()
    if ($guiOnlySources.Count -gt 0) {
        $guiOnlyObjects = Build-ObjectSet $guiOnlySources 'app'
    }
    $testOnlyObjects = @()
    if ($testOnlySources.Count -gt 0) {
        $testOnlyObjects = Build-ObjectSet $testOnlySources 'tests'
    }
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}

$guiObjects = $sharedObjects + $guiOnlyObjects
$testObjects = $sharedObjects + $testOnlyObjects

$exe = 'build\LightCleaner.exe'
if ($guiOnlySources.Count -gt 0 -and (Test-NeedsLink $exe $guiObjects @('build\LightCleaner.res'))) {
    Write-Host '  LINK build\LightCleaner.exe'
    & g++ @cxxflags @peflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        @ldstatic -o $exe $guiObjects 'build\LightCleaner.res' @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} elseif ($guiOnlySources.Count -gt 0) {
    Write-Host 'app up to date'
}

# DEV sandbox copy: never kill a running DEV instance; warn and keep going.
$devExe = 'build\LightCleaner-DEV.exe'
if (Test-Path $exe) {
    $needDevCopy = -not (Test-Path $devExe)
    if (-not $needDevCopy) {
        $srcItem = Get-Item $exe
        $devItem = Get-Item $devExe
        $needDevCopy = ($srcItem.LastWriteTime -gt $devItem.LastWriteTime) -or ($srcItem.Length -ne $devItem.Length)
    }
    if ($needDevCopy) {
        try {
            Copy-Item -LiteralPath $exe -Destination $devExe -Force -ErrorAction Stop
            Write-Host '  COPY build\LightCleaner-DEV.exe'
        } catch {
            Write-Host "warning: could not update build\LightCleaner-DEV.exe ($($_.Exception.Message)); keeping existing copy"
        }
    }
}

$testExe = 'build\LightCleaner-tests.exe'
if ($testOnlySources.Count -gt 0 -and (Test-NeedsLink $testExe $testObjects @())) {
    Write-Host '  LINK build\LightCleaner-tests.exe'
    & g++ @cxxflags @peflags @ldstatic -o $testExe $testObjects @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} elseif ($testOnlySources.Count -gt 0) {
    Write-Host 'tests up to date'
}

# ---- Windowless render + UX harness (tests only; unity-includes every UI
# TU + ScanPool + setup so render_cleaner.cpp can supply hermetic fakes for
# dialogs, scan/clean, scheduler, startup, uninstaller, storage and shell;
# their normal objects are excluded from this link) ----
$renderSources = @('src\tests\render\render_cleaner.cpp')
try {
    $renderOnlyObjects = Build-ObjectSet $renderSources 'render'
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}
# All UI translation units and ScanPool are unity-included by render_cleaner.cpp
# (with tests-side fakes), so only these helper TUs link separately.
$renderUiSources = @('src\ui\theme.cpp', 'src\ui\text.cpp', 'src\ui\gfx.cpp', 'src\ui\widgets.cpp',
                     'src\ui\app_icon.cpp', 'src\ui\tray.cpp', 'src\ui\themed_menu.cpp')
$renderObjects = $sharedObjects + $renderOnlyObjects + @((Get-ObjPath 'src\app_model.cpp')) +
    ($renderUiSources | ForEach-Object { Get-ObjPath $_ })
$renderExe = 'build\LightCleaner-render.exe'
if (Test-NeedsLink $renderExe $renderObjects @('build\LightCleaner.res')) {
    Write-Host '  LINK build\LightCleaner-render.exe'
    & g++ @cxxflags @peflags "-specs=$root\scripts\no-default-manifest.specs" @ldstatic -o $renderExe $renderObjects 'build\LightCleaner.res' @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'render up to date'
}

# ---- Setup / uninstaller: same binary as the app (no embedded payload) ----
$setupExe = 'build\LightCleanerSetup.exe'
Write-Host '  COPY build\LightCleanerSetup.exe'
Copy-Item -LiteralPath $exe -Destination $setupExe -Force

# Guard against issue #2 regressions: shipped binaries must not import
# MSYS2/MinGW runtime DLLs (libwinpthread-1.dll, libgcc, libstdc++).
$objdump = Get-Command objdump -ErrorAction SilentlyContinue
if ($objdump) {
    $forbidden = @('libwinpthread', 'libgcc', 'libstdc++')
    foreach ($bin in @($exe, $testExe, $renderExe, $setupExe)) {
        if (-not (Test-Path $bin)) { continue }
        $imports = & $objdump.Source -p $bin 2>$null | Select-String -Pattern 'DLL Name:' | ForEach-Object { $_.Line.Trim() }
        foreach ($line in $imports) {
            foreach ($bad in $forbidden) {
                if ($line -match [regex]::Escape($bad)) {
                    Write-Host "error: $bin imports dynamic runtime DLL ($line); link with -static"
                    exit 1
                }
            }
        }
    }
}
