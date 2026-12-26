#requires -Version 7.0
[CmdletBinding()]
param([switch] $DesktopActions, [switch] $Portable, [switch] $MinGW)

$ErrorActionPreference = 'Stop'
$arch = [Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString().ToLowerInvariant()
$rustArch = @{ x64 = 'x86_64'; arm64 = 'aarch64' }[$arch]
if ($Portable -and $arch -ne 'x64') { throw 'The Windows portable candidate requires native x64.' }
if ($MinGW) {
    if ($arch -ne 'x64' -or $DesktopActions) { throw 'MinGW requires native x64 and offscreen tests only.' }
    $compiler = (Get-Command g++.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    if ((& $compiler -dumpmachine) -ne 'x86_64-w64-mingw32' -or $LASTEXITCODE) { throw 'Expected x64 MinGW.' }
    $abi = 'gnu'
    $variant = 'mingw-only-x64'
    $bin = Split-Path -Parent $compiler
} else {
    if (!$rustArch -or $env:VSCMD_ARG_TGT_ARCH -ne $arch -or !$env:VCToolsRedistDir) {
        throw 'Use an x64 or ARM64 native Visual Studio developer shell with the matching C++ redistributables.'
    }
    $compiler = 'cl.exe'
    $abi = 'msvc'
    $variant = $arch
    $crt = @(Get-ChildItem -LiteralPath "$env:VCToolsRedistDir\$arch" -Directory -Filter 'Microsoft.VC*.CRT')
    if ($crt.Count -ne 1) { throw "Expected one $arch Visual C++ runtime directory." }
}
if (!$env:QT_ROOT_DIR) { throw 'Set QT_ROOT_DIR to the matching native Qt 6.9.1 kit.' }
$qt = (Get-Item -LiteralPath $env:QT_ROOT_DIR).FullName

$repo = (Get-Item -LiteralPath "$PSScriptRoot\..\..\..").FullName

function Get-PortableSource {
    $commit = git -C $repo rev-parse --verify HEAD
    if ($LASTEXITCODE -or !$commit) { throw 'Cannot identify the portable source commit.' }
    $changes = @(git -C $repo status --porcelain=v1 --untracked-files=all --ignore-submodules=none)
    if ($LASTEXITCODE) { throw 'Cannot check the portable source tree.' }
    if ($changes.Count) { throw 'Portable builds require a clean checkout including nonignored untracked files.' }
    return [ordered]@{
        commit = $commit
        cargoLockSHA256 = (Get-FileHash -LiteralPath "$repo\Cargo.lock").Hash
    }
}

if ($Portable) { $sourceInfo = Get-PortableSource }
$output = "$repo\target\desktop-windows\$variant"
$build = "$output\build"
$actions = if ($DesktopActions) { 'ON' } else { 'OFF' }
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH
$oldPlatform = $env:QT_QPA_PLATFORM_PLUGIN_PATH
$oldRustFlags = $env:CARGO_ENCODED_RUSTFLAGS
$oldCxxFlags = $env:CXXFLAGS_x86_64_pc_windows_gnu
$oldEscaping = $env:CC_SHELL_ESCAPED_FLAGS
Push-Location -LiteralPath $repo
try {
    if ($Portable) {
        # Rust embeds source locations in panic messages even in release builds.
        # Use Cargo's encoded form to keep paths containing spaces in one argument.
        $cargoHome = [IO.Path]::GetFullPath(($env:CARGO_HOME ?? "$HOME\.cargo"), $repo)
        $flags = if ($null -ne $oldRustFlags) { $oldRustFlags } else { $env:RUSTFLAGS -split ' +' }
        $env:CARGO_ENCODED_RUSTFLAGS = (@($flags | Where-Object { $_ }) + @(
            "--remap-path-prefix=$HOME=/user",
            "--remap-path-prefix=$cargoHome=/cargo",
            "--remap-path-prefix=$repo=/safeparts"
        )) -join [char]31
        if ($MinGW) {
            # Cargo's cxx crate also compiles native C++ containing __FILE__.
            $env:CC_SHELL_ESCAPED_FLAGS = '1'
            $env:CXXFLAGS_x86_64_pc_windows_gnu = "$oldCxxFlags -fstack-protector-strong `"-ffile-prefix-map=$cargoHome=/cargo`""
        }
    }
    $rust = rustc -vV
    if ($LASTEXITCODE -or $rust -notcontains 'release: 1.93.0' -or
        $rust -notcontains "host: $rustArch-pc-windows-$abi" -or $env:CARGO_BUILD_TARGET) {
        throw "Use Rust 1.93.0 ($rustArch-pc-windows-$abi) without a target override."
    }
    $rust
    cmake -S apps/desktop -B $build -G Ninja "-DCMAKE_CXX_COMPILER=$compiler" -DCMAKE_BUILD_TYPE=Release `
        "-DQt6_DIR=$qt/lib/cmake/Qt6" "-DDESKTOP_RUST_TARGET_DIR=$output/cargo" `
        -DBUILD_TESTING=ON "-DDESKTOP_ACTIONS_TEST=$actions"
    if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
    cmake --build $build --parallel 2
    if ($LASTEXITCODE) { throw 'Desktop build failed.' }
    if ($Portable) {
        $image = [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes("$build\Safeparts.exe")).Replace('/', '\')
        foreach ($prefix in $HOME, $cargoHome, $repo) {
            if ($image.Contains("$prefix\", [StringComparison]::OrdinalIgnoreCase)) {
                throw 'The desktop executable contains a local build path.'
            }
        }
    }

    $env:PATH = "$qt\bin;$oldPath"
    $env:QT_PLUGIN_PATH = "$qt\plugins"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $null
    $selection = @()
    if ($MinGW) {
        $tests = 'desktop-bridge-contract', 'desktop-file-io', 'desktop-paste-admission', 'desktop-file-roundtrip', 'desktop-format-menu'
        $report = "$build\mingw-tests.xml"
        $selection = @('-R', "^($($tests -join '|'))$", '--output-junit', $report)
    }
    ctest --test-dir $build --output-on-failure --no-tests=error @selection
    if ($LASTEXITCODE) { throw 'Desktop tests failed.' }
    if ($MinGW) {
        [xml]$results = Get-Content -LiteralPath $report -Raw
        $suite = $results.testsuite
        if ([int]$suite.disabled -or [int]$suite.skipped -or (Compare-Object $tests @($suite.testcase.name) -CaseSensitive)) {
            throw 'Expected all five MinGW desktop tests to run.'
        }
    }
} finally {
    $env:CARGO_ENCODED_RUSTFLAGS = $oldRustFlags
    $env:CXXFLAGS_x86_64_pc_windows_gnu = $oldCxxFlags
    $env:CC_SHELL_ESCAPED_FLAGS = $oldEscaping
    Pop-Location
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $oldPlatform
}

# Start empty without deleting a previous installation, user files or test evidence.
$stage = (New-Item -ItemType Directory -Path "$output\stage-$([guid]::NewGuid())").FullName
$app = (New-Item -ItemType Directory -Path "$stage\Safeparts 測試").FullName
$sources = [ordered]@{ 'Safeparts.exe' = "$build\Safeparts.exe"; 'LICENSE' = "$repo\LICENSE" }
foreach ($dll in 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll') {
    $sources.Add($dll, "$qt\bin\$dll")
}
foreach ($plugin in 'platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll') {
    $null = New-Item -ItemType Directory -Path "$app\$(Split-Path -Parent $plugin)"
    $sources.Add($plugin, "$qt\plugins\$plugin")
}
if ($MinGW) {
    foreach ($dll in 'libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll') {
        $sources.Add($dll, "$bin\$dll")
    }
} else {
    foreach ($dll in Get-ChildItem -LiteralPath $crt[0].FullName -File -Filter '*.dll') {
        $sources.Add($dll.Name, $dll.FullName)
    }
}
$expected = [ordered]@{}
foreach ($name in $sources.Keys) {
    $source = $sources[$name]
    $expected.Add($name, (Get-FileHash -LiteralPath $source).Hash)
    if ($MinGW -and $name -match '\.(dll|exe)$') {
        # Check every binary, including plugins that the smoke launch may not load.
        $imports = @(& "$bin\objdump.exe" -p $source | ForEach-Object {
            if ($_ -match '^\s*DLL Name:\s+(\S+)\s*$') { $Matches[1] }
        })
        if ($LASTEXITCODE -or !$imports.Count -or $imports -match '^(vcruntime|msvc[pr]\d|concrt|vccorlib|vcomp\d)') {
            throw "Cannot verify MinGW imports or found a Visual C++ runtime dependency: $name"
        }
    }
    Copy-Item -LiteralPath $source -Destination "$app\$name"
}
Set-Content -LiteralPath "$app\qt.conf" -Encoding ascii -Value '[Paths]', 'Plugins=.'
$expected.Add('qt.conf', (Get-FileHash -LiteralPath "$app\qt.conf").Hash)

& "$PSScriptRoot\smoke_windows.ps1" -AppDir $app -MinGW:$MinGW
Rename-Item -LiteralPath $app -NewName Safeparts
$install = "$stage\Safeparts"
$manifest = foreach ($name in $expected.Keys) {
    if ((Get-FileHash -LiteralPath "$install\$name").Hash -ne $expected[$name]) {
        throw "Staged $name differs from the original build input."
    }
    "$($expected[$name])  $name"
}
Set-Content -LiteralPath "$stage\SHA256SUMS" -Value $manifest
Write-Host "Local staging passed: $install\Safeparts.exe"

if ($Portable) {
    & "$PSScriptRoot\package_windows.ps1" -StageDir $stage -SourceHashes $expected -MinGW:$MinGW
    $launcher = "$stage\Safeparts-Portable-x64.exe"
    $sourceInfo.portableSHA256 = (Get-FileHash -LiteralPath $launcher).Hash
    $sourceInfo.manifestSHA256 = (Get-FileHash -LiteralPath "$stage\SHA256SUMS").Hash
    & "$PSScriptRoot\test_portable_windows.ps1" -StageDir $stage -MinGW:$MinGW
    if ($LASTEXITCODE) { throw 'Portable smoke test failed.' }

    $after = Get-PortableSource
    if ($after.commit -ne $sourceInfo.commit -or $after.cargoLockSHA256 -ne $sourceInfo.cargoLockSHA256 -or
        (Get-FileHash -LiteralPath $launcher).Hash -ne $sourceInfo.portableSHA256 -or
        (Get-FileHash -LiteralPath "$stage\SHA256SUMS").Hash -ne $sourceInfo.manifestSHA256) {
        throw 'The portable source or staged output changed during the build or checks.'
    }
    $sourceInfo | ConvertTo-Json | Set-Content -LiteralPath "$stage\build-info.json" -Encoding utf8
    Write-Host "Local portable candidate passed: $launcher"
}
