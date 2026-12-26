#requires -Version 7.0
param([Parameter(Mandatory)][string] $StageDir, [switch] $MinGW)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if ([Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -ne 'X64') {
    throw 'Run the portable x64 check on an x64 Windows host.'
}

function Assert-NativeGui([string] $Path) {
    $pe = [System.Reflection.PortableExecutable.PEReader]::new([IO.File]::OpenRead($Path))
    try {
        $headers = $pe.PEHeaders
        if ($headers.CoffHeader.Machine.ToString() -ne 'Amd64' -or
            $headers.PEHeader.Subsystem.ToString() -ne 'WindowsGui') {
            throw "Expected a native x64 GUI executable at $Path."
        }
    } finally {
        $pe.Dispose()
    }
}

function Assert-Runtime([Diagnostics.Process] $Child, [hashtable] $Expected) {
    Assert-NativeGui $Child.MainModule.FileName
    $dir = Split-Path -Parent $Child.MainModule.FileName
    if ((Split-Path -Parent $dir) -ne "$env:LOCALAPPDATA\Temp" -or
        (Split-Path -Leaf $dir) -notmatch '^Safeparts-\{[a-f0-9-]{36}\}$') {
        throw 'Unexpected extraction directory.'
    }

    $user = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $entries = @((Get-Item -LiteralPath $dir)) + @(Get-ChildItem -LiteralPath $dir -Force -Recurse)
    $seen = 0
    foreach ($entry in $entries) {
        if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected runtime link.' }
        $acl = Get-Acl -LiteralPath $entry.FullName
        $rules = @($acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier]))
        if ($rules.Count -ne 1 -or $rules[0].IdentityReference.Value -ne $user -or
            $rules[0].AccessControlType -ne 'Allow') {
            throw "Expected a user-only ACL on $($entry.Name)."
        }
        if (!$entry.PSIsContainer) {
            $relative = [IO.Path]::GetRelativePath($dir, $entry.FullName)
            if ($Expected[$relative] -ne (Get-FileHash -LiteralPath $entry.FullName).Hash) {
                throw "Unexpected runtime file or hash mismatch for $relative."
            }
            ++$seen
        }
    }
    if ($seen -ne $Expected.Count) { throw 'Incomplete runtime.' }

    $loaded = @($Child.Modules | ForEach-Object { $_.FileName })
    $required = @('Safeparts.exe', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'platforms\qwindows.dll')
    if ($MinGW) {
        $required += 'libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll'
    } else {
        $required += 'msvcp140.dll', 'vcruntime140.dll'
    }
    foreach ($file in $required) {
        if ($loaded -notcontains "$dir\$file") { throw "Did not load the extracted $file." }
    }
    foreach ($path in $loaded) {
        $module = Split-Path -Leaf $path
        if ($MinGW -and $module -match '^(vcruntime|msvc[pr]\d|concrt|vccorlib|vcomp\d)') {
            throw "MinGW loaded a Visual C++ runtime: $path"
        }
        if ($module -match '^(Qt6|qwindows|qmodernwindowsstyle|vcruntime140|msvcp140(?!_win)|libgcc|libstdc\+\+|libwinpthread)' -and
            !$path.StartsWith("$dir\", [StringComparison]::OrdinalIgnoreCase)) {
            throw "Loaded a runtime outside extraction: $path"
        }
    }
    return $dir
}

$stage = (Get-Item -LiteralPath $StageDir).FullName
$name = 'Safeparts-Portable-x64.exe'
$launcher = "$stage\$name"
Assert-NativeGui $launcher
$hash = (Get-FileHash -LiteralPath $launcher).Hash
if ((Get-Content -LiteralPath "$launcher.sha256" -Raw).TrimEnd() -cne "$hash  $name") {
    throw 'Portable checksum mismatch.'
}
$expected = @{}
foreach ($line in Get-Content -LiteralPath "$stage\SHA256SUMS") {
    if ($line -notmatch '^([A-F0-9]{64})  (.+)$') { throw 'Invalid stage manifest entry.' }
    $expected.Add($Matches[2], $Matches[1])
}

# Copy only the launcher, preserving the stage. No developer kit or sidecars may be needed.
$scratch = (New-Item -ItemType Directory -Path "$PSScriptRoot\..\..\..\target\Portable 測試 $([guid]::NewGuid())").FullName
$copy = "$scratch\$name"
$instances = @()
try {
    [IO.File]::Copy($launcher, $copy)
    if ((Get-FileHash -LiteralPath $copy).Hash -ne $hash) { throw 'Relocated checksum mismatch.' }
    foreach ($i in 1,2) {
        $start = [Diagnostics.ProcessStartInfo]::new($copy)
        $start.UseShellExecute = $false
        $start.WorkingDirectory = [Environment]::SystemDirectory
        $start.Environment['PATH'] = [Environment]::SystemDirectory
        foreach ($key in @($start.Environment.Keys)) {
            if ($key -match '^(QT_|QML|CARGO_|VSCMD|RUSTUP_|CMAKE_|VCINSTALL|VSINSTALL)') {
                [void]$start.Environment.Remove($key)
            }
        }
        $instances += [pscustomobject]@{ Launcher = [Diagnostics.Process]::Start($start); Child = $null; Dir = $null }
    }
    foreach ($item in $instances) {
        $outer = $item.Launcher
        $timer = [Diagnostics.Stopwatch]::StartNew()
        do {
            if ($outer.HasExited -or $timer.Elapsed.TotalSeconds -gt 30) { throw 'Portable launch failed.' }
            Start-Sleep -Milliseconds 100
            if (!$item.Child) {
                $filter = "ParentProcessId = $($outer.Id) AND Name = 'Safeparts.exe'"
                $children = @(Get-CimInstance Win32_Process -Filter $filter -OperationTimeoutSec 5)
                if ($children.Count -eq 1) {
                    $child = [Diagnostics.Process]::GetProcessById($children[0].ProcessId)
                    [void]$child.Handle
                    if ($child.StartTime -lt $outer.StartTime -or $outer.HasExited) { throw 'Unexpected child.' }
                    $item.Child = $child
                }
            }
            if ($item.Child) { $item.Child.Refresh() }
        } while (!$item.Child -or $item.Child.MainWindowTitle -ne 'Safeparts')
        $item.Dir = Assert-Runtime $item.Child $expected
    }
    if ($instances[0].Dir -eq $instances[1].Dir) { throw 'Shared extraction directory.' }
    foreach ($item in $instances) {
        $child = $item.Child
        $outer = $item.Launcher
        if ($child.HasExited -or !$child.CloseMainWindow() -or !$child.WaitForExit(15000) -or $child.ExitCode) {
            throw 'Abnormal application exit.'
        }
        if (!$outer.WaitForExit(15000) -or $outer.ExitCode) { throw 'Abnormal launcher exit.' }
        if (Test-Path -LiteralPath $item.Dir) { throw 'The extracted runtime was left behind.' }
    }
    if (@(Get-ChildItem -Force -LiteralPath $scratch).Count -ne 1 -or (Get-FileHash -LiteralPath $copy).Hash -ne $hash) {
        throw 'Unexpected portable directory changes.'
    }
} finally {
    foreach ($item in $instances) {
        if ($item.Child -and !$item.Child.HasExited) {
            [void]$item.Child.CloseMainWindow()
            [void]$item.Child.WaitForExit(5000)
        }
        if (!$item.Launcher.WaitForExit(5000)) {
            $item.Launcher.Kill($true)
            [void]$item.Launcher.WaitForExit(5000)
        }
        $item.Launcher.Dispose()
        if ($item.Child) { $item.Child.Dispose() }
    }
    [IO.File]::Delete($copy)
    [IO.Directory]::Delete($scratch)
}
Write-Host "Portable x64 passed two simultaneous launches, $($expected.Count) hashes, private ACLs, local DLLs and cleanup."
