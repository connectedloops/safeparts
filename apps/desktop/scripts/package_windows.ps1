#requires -Version 7.0
# Internal build step. Only build_windows.ps1 supplies the hashes of the current build inputs.
param(
    [Parameter(Mandatory)][string] $StageDir,
    [Parameter(Mandatory)][Collections.IDictionary] $SourceHashes,
    [switch] $MinGW
)

$ErrorActionPreference = 'Stop'
$desktop = (Get-Item -LiteralPath "$PSScriptRoot\..").FullName
$variant = if ($MinGW) { 'mingw-only-x64' } else { 'x64' }
$output = (Get-Item -LiteralPath "$desktop\..\..\target\desktop-windows\$variant").FullName
$stage = Get-Item -LiteralPath $StageDir
if ($stage.Parent.FullName -ne $output -or $stage.Name -cnotmatch '^stage-[a-f0-9-]{36}$' -or
    [Runtime.InteropServices.RuntimeInformation]::OSArchitecture -ne 'X64' -or
    (!$MinGW -and $env:VSCMD_ARG_TGT_ARCH -ne 'x64')) {
    throw 'Expected a fresh x64 build stage.'
}

# Only these fixed names can become paths in the generated C++ and resource files.
$payload = @(
    'Safeparts.exe', 'LICENSE', 'qt.conf',
    'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll',
    'platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll'
)
if ($MinGW) {
    $payload += 'libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll'
} else {
    $payload += @(
        'concrt140.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'msvcp140_atomic_wait.dll',
        'msvcp140_codecvt_ids.dll', 'vccorlib140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll',
        'vcruntime140_threads.dll'
    )
}
if ($SourceHashes.Count -ne $payload.Count -or (Compare-Object $payload @($SourceHashes.Keys) -CaseSensitive)) {
    throw 'Unexpected build input list. Review the runtime before changing the portable payload.'
}
$expected = @('SHA256SUMS', 'Safeparts', 'Safeparts\platforms', 'Safeparts\styles')
$expected += $payload | ForEach-Object { "Safeparts\$_" }
foreach ($item in $stage, $stage.Parent, $stage.Parent.Parent, $stage.Parent.Parent.Parent) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Redirected staging directory.' }
}
$actual = foreach ($item in Get-ChildItem -LiteralPath $stage.FullName -Force -Recurse) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Redirected runtime entry.' }
    [IO.Path]::GetRelativePath($stage.FullName, $item.FullName)
}
if (Compare-Object $expected $actual -CaseSensitive) { throw 'Missing or unexpected staging entries.' }
$manifest = foreach ($name in $SourceHashes.Keys) { "$($SourceHashes[$name])  $name" }
if (Compare-Object $manifest (Get-Content -LiteralPath "$StageDir\SHA256SUMS") -CaseSensitive) {
    throw 'The staged manifest differs from the current build inputs.'
}

# Keep the verified files open for shared reading only until the resource compiler has embedded them.
$work = (New-Item -ItemType Directory -Path "$output\portable-$([guid]::NewGuid())").FullName
$launcher = 'Safeparts-Portable-x64.exe'
$streams = [Collections.Generic.List[IO.FileStream]]::new()
Push-Location -LiteralPath $work
try {
    $resources = @('#define SAFEPARTS_PORTABLE', '#include "Safeparts.rc"')
    $id = 100
    $files = foreach ($name in $payload) {
        $stream = [IO.File]::OpenRead("$StageDir\Safeparts\$name")
        $streams.Add($stream)
        if ((Get-FileHash -InputStream $stream).Hash -cne $SourceHashes[$name]) {
            throw "Portable input changed: $name"
        }
        if ($name -match '\.(dll|exe)$') {
            $stream.Position = 0
            $pe = [Reflection.PortableExecutable.PEReader]::new($stream, [Reflection.PortableExecutable.PEStreamOptions]::LeaveOpen)
            try {
                if ($pe.PEHeaders.CoffHeader.Machine -ne 'Amd64') { throw "Expected native x64: $name" }
            } finally { $pe.Dispose() }
        }
        $relative = "..\$($stage.Name)\Safeparts\$name"
        $resources += '{0} RCDATA "{1}"' -f $id, $relative.Replace('\', '\\')
        '{{{0}, LR"({1})"}},' -f $id, $name
        $id++
    }
    Set-Content -LiteralPath portable_files.inc -Encoding ascii -Value $files
    Set-Content -LiteralPath portable.rc -Encoding ascii -Value $resources
    if ($MinGW) {
        Write-Warning 'The MinGW launcher retains high-entropy ASLR, NX and System32 dependent loads but lacks MSVC Control Flow Guard and CET compatibility.'
        $compiler = (Get-Command g++.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
        $bin = Split-Path -Parent $compiler
        $sysroot = rustc --print sysroot
        if ($LASTEXITCODE -or !$sysroot) { throw 'Cannot locate the Rust GNU linker tools.' }
        $lld = "$sysroot\lib\rustlib\x86_64-pc-windows-gnu\bin\gcc-ld"
        if (!(Test-Path -LiteralPath "$lld\ld.lld.exe" -PathType Leaf)) { throw 'Missing MinGW LLD.' }
        & "$bin\windres.exe" -F pe-x86-64 -I "$desktop\resources" -O coff portable.rc portable.o
        if ($LASTEXITCODE) { throw 'Failed to embed the staged runtime with windres.' }

        # Use LLD's MinGW driver for the pre-entry System32 restriction missing from GNU ld.
        & $compiler "-B$lld/" -fuse-ld=lld -std=c++17 -O2 -Wall -Wextra -Werror -fstack-protector-strong `
            -municode -mwindows -static -s -I . "$desktop\src\portable_windows.cpp" portable.o -o $launcher `
            '-Wl,--fatal-warnings,--dynamicbase,--high-entropy-va,--nxcompat,--dependent-load-flag=0x800' `
            '-Wl,-Map,launcher.map,--verbose' -lshell32 -ladvapi32 -lole32 -luser32 -luuid *> launcher-inputs.txt
        if ($LASTEXITCODE) { throw "Failed to link the MinGW launcher. See $work\launcher-inputs.txt" }

        $pe = [Reflection.PortableExecutable.PEReader]::new([IO.File]::OpenRead("$work\$launcher"))
        try {
            $header = $pe.PEHeaders.PEHeader
            $config = $header.LoadConfigTableDirectory
            # PE32+ DependentLoadFlags is a WORD at offset 78. 0x160 is high-entropy VA, ASLR and NX.
            if (($header.DllCharacteristics -band 0x160) -ne 0x160 -or $header.DelayImportTableDirectory.Size -or
                $config.Size -lt 80 -or $pe.GetSectionData($config.RelativeVirtualAddress).GetReader(78, 2).ReadUInt16() -ne 0x800) {
                throw 'Unexpected MinGW launcher protections or delay imports.'
            }
        } finally { $pe.Dispose() }
        $imports = @(& "$bin\objdump.exe" -p $launcher | ForEach-Object {
            if ($_ -match '^\s*DLL Name:\s+(\S+)\s*$') { $Matches[1] }
        })
        $system = 'advapi32.dll', 'kernel32.dll', 'msvcrt.dll', 'ole32.dll', 'shell32.dll', 'user32.dll'
        if ($LASTEXITCODE -or (Compare-Object $system $imports)) { throw 'Unexpected MinGW launcher imports.' }
    } else {
        rc.exe /nologo /I "$desktop\resources" portable.rc
        if ($LASTEXITCODE) { throw 'Failed to embed the staged runtime.' }

        cl.exe /nologo /MT /O2 /std:c++17 /W4 /WX /EHsc /guard:cf /I . "$desktop\src\portable_windows.cpp" portable.res `
            /link "/OUT:$launcher" /SUBSYSTEM:WINDOWS /MACHINE:X64 /GUARD:CF /CETCOMPAT /DYNAMICBASE /NXCOMPAT `
            /DEPENDENTLOADFLAG:0x800 "/MANIFESTUAC:level='asInvoker' uiAccess='false'" shell32.lib advapi32.lib ole32.lib user32.lib uuid.lib
        if ($LASTEXITCODE) { throw 'Failed to compile the portable launcher.' }
    }
    [IO.File]::Copy("$work\$launcher", "$StageDir\$launcher", $false)
    "$((Get-FileHash -LiteralPath "$StageDir\$launcher").Hash)  $launcher" |
        Set-Content -LiteralPath "$StageDir\$launcher.sha256" -Encoding ascii
} finally {
    foreach ($stream in $streams) { $stream.Dispose() }
    Pop-Location
}
