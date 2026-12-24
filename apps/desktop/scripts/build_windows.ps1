#requires -Version 7.0
param([switch] $DesktopActions)

$ErrorActionPreference = 'Stop'
$arch = [Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString().ToLowerInvariant()
$rustArch = @{ x64 = 'x86_64'; arm64 = 'aarch64' }[$arch]
if (!$rustArch -or $env:VSCMD_ARG_TGT_ARCH -ne $arch -or !$env:VCToolsRedistDir) {
    throw 'Use an x64 or ARM64 native Visual Studio developer shell with the matching C++ redistributables.'
}
if (!$env:QT_ROOT_DIR) { throw 'Set QT_ROOT_DIR to the native Qt 6.9.1 MSVC kit.' }
$qt = (Get-Item -LiteralPath $env:QT_ROOT_DIR).FullName
$crt = @(Get-ChildItem -LiteralPath "$env:VCToolsRedistDir\$arch" -Directory -Filter 'Microsoft.VC*.CRT')
if ($crt.Count -ne 1) { throw "Expected one $arch Visual C++ runtime directory." }

$repo = (Get-Item -LiteralPath "$PSScriptRoot\..\..\..").FullName
$output = "$repo\target\desktop-windows\$arch"
$build = "$output\build"
$actions = if ($DesktopActions) { 'ON' } else { 'OFF' }
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH
$oldPlatform = $env:QT_QPA_PLATFORM_PLUGIN_PATH
Push-Location -LiteralPath $repo
try {
    $rust = rustc -vV
    if ($LASTEXITCODE -or $rust -notcontains 'release: 1.93.0' -or
        $rust -notcontains "host: $rustArch-pc-windows-msvc" -or $env:CARGO_BUILD_TARGET) {
        throw "Use Rust 1.93.0 ($rustArch-pc-windows-msvc) without a target override."
    }
    $rust
    cmake -S apps/desktop -B $build -G Ninja -DCMAKE_CXX_COMPILER=cl.exe -DCMAKE_BUILD_TYPE=Release `
        "-DQt6_DIR=$qt/lib/cmake/Qt6" "-DDESKTOP_RUST_TARGET_DIR=$output/cargo" `
        -DBUILD_TESTING=ON "-DDESKTOP_ACTIONS_TEST=$actions"
    if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
    cmake --build $build --parallel 2
    if ($LASTEXITCODE) { throw 'Desktop build failed.' }

    $env:PATH = "$qt\bin;$oldPath"
    $env:QT_PLUGIN_PATH = "$qt\plugins"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $null
    ctest --test-dir $build --output-on-failure --no-tests=error
    if ($LASTEXITCODE) { throw 'Desktop tests failed.' }
} finally {
    Pop-Location
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $oldPlatform
}

# Start empty without deleting a previous installation, user files or test evidence.
$stage = (New-Item -ItemType Directory -Path "$output\stage-$([guid]::NewGuid())").FullName
$app = (New-Item -ItemType Directory -Path "$stage\Safeparts 測試").FullName
Copy-Item -LiteralPath "$build\Safeparts.exe", "$repo\LICENSE" -Destination $app
foreach ($dll in 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll') {
    Copy-Item -LiteralPath "$qt\bin\$dll" -Destination $app
}
foreach ($plugin in 'platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll') {
    $dir = New-Item -ItemType Directory -Path "$app\$(Split-Path -Parent $plugin)"
    Copy-Item -LiteralPath "$qt\plugins\$plugin" -Destination $dir
}
Set-Content -LiteralPath "$app\qt.conf" -Encoding ascii -Value '[Paths]', 'Plugins=.'
Get-ChildItem -LiteralPath $crt[0].FullName -File -Filter '*.dll' | Copy-Item -Destination $app

& "$PSScriptRoot\smoke_windows.ps1" -AppDir $app
Rename-Item -LiteralPath $app -NewName Safeparts
$install = "$stage\Safeparts"
Get-ChildItem -LiteralPath $install -File -Recurse | Get-FileHash -Algorithm SHA256 | ForEach-Object {
    "$($_.Hash)  $([IO.Path]::GetRelativePath($install, $_.Path))"
} | Set-Content -LiteralPath "$stage\SHA256SUMS"
Write-Host "Local staging passed: $install\Safeparts.exe"
