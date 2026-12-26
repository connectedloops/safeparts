#requires -Version 7.0
param([Parameter(Mandatory)][string] $AppDir, [switch] $MinGW)

$ErrorActionPreference = 'Stop'
$app = (Get-Item -LiteralPath $AppDir).FullName
# A successful launch under x64 emulation does not validate an ARM64 build.
$expected = switch ([Runtime.InteropServices.RuntimeInformation]::OSArchitecture) {
    'X64'   { 'Amd64' }
    'Arm64' { 'Arm64' }
    default { throw 'Run this smoke check on Windows x64 or ARM64.' }
}
$exe = "$app\Safeparts.exe"
$pe = [System.Reflection.PortableExecutable.PEReader]::new([IO.File]::OpenRead($exe))
try {
    $machine = $pe.PEHeaders.CoffHeader.Machine.ToString()
    if ($machine -ne $expected) { throw "Expected a native $expected executable, found $machine." }
} finally {
    $pe.Dispose()
}
$start = [Diagnostics.ProcessStartInfo]::new($exe)
$start.UseShellExecute = $false
$start.WorkingDirectory = [Environment]::SystemDirectory
$start.Environment['PATH'] = [Environment]::SystemDirectory
foreach ($name in @($start.Environment.Keys)) {
    if ($name -like 'QT_*' -or $name -like 'QML*') { $start.Environment.Remove($name) | Out-Null }
}

$process = [Diagnostics.Process]::Start($start)
try {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($process.MainWindowTitle -ne 'Safeparts') {
        if ($process.HasExited -or $timer.Elapsed.TotalSeconds -ge 20) {
            throw 'The staged Safeparts window did not open.'
        }
        Start-Sleep -Milliseconds 100
        $process.Refresh()
    }
    $loaded = @($process.Modules | ForEach-Object { $_.FileName })
    $required = @('Safeparts.exe', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'platforms\qwindows.dll')
    if ($MinGW) {
        $required += 'libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll'
    } else {
        $required += 'msvcp140.dll', 'vcruntime140.dll'
    }
    foreach ($file in $required) {
        if ($loaded -notcontains "$app\$file") { throw "Did not load the staged $file." }
    }
    foreach ($path in $loaded) {
        $module = Split-Path -Leaf $path
        if ($MinGW -and $module -match '^(vcruntime|msvc[pr]\d|concrt|vccorlib|vcomp\d)') {
            throw "MinGW loaded a Visual C++ runtime: $path"
        }
        if ($module -match '^(Qt6|qwindows|qmodernwindowsstyle|vcruntime140|msvcp140(?!_win)|libgcc|libstdc\+\+|libwinpthread)' -and
            !$path.StartsWith("$app\", [StringComparison]::OrdinalIgnoreCase)) {
            throw "Loaded a runtime outside staging: $path"
        }
    }
    if (!$process.CloseMainWindow() -or !$process.WaitForExit(10000) -or $process.ExitCode -ne 0) {
        throw 'Safeparts did not close normally.'
    }
} finally {
    if (!$process.HasExited) {
        $process.Kill($true)
        if (!$process.WaitForExit(5000)) { throw 'Could not stop the smoke process.' }
    }
    $process.Dispose()
}
Write-Host "Native $machine staged launch, local Qt and compiler runtimes and normal exit passed."
