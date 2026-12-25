#requires -Version 7.0
# Offline review material only. Do not include the unpacked kit in a distribution.
param(
    [Parameter(Mandatory)][string] $StageDir,
    [Parameter(Mandatory)][string] $QtSource,
    [Parameter(Mandatory)][string] $QtKitArchive
)
$ErrorActionPreference = 'Stop'
$repo = (Get-Item -LiteralPath "$PSScriptRoot\..\..\..").FullName
$base = "$repo\target\desktop-windows\x64"
$stage = Get-Item -LiteralPath $StageDir
if ($stage.Parent.FullName -ne $base -or $stage.Name -cnotmatch '^stage-[a-f0-9-]{36}$') {
    throw 'Select a local x64 build stage.'
}
foreach ($dir in $stage, $stage.Parent, $stage.Parent.Parent, $stage.Parent.Parent.Parent) {
    if ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Redirected build path.' }
}

function Assert-Hash($Path, $Hash) {
    if ((Get-FileHash -LiteralPath $Path).Hash -ne $Hash) { throw "Unexpected SHA256 for $Path" }
}

# Official qtbase-everywhere-src-6.9.1.tar.xz and win64_msvc2022_64 qtbase.7z.
$sourceHash = '40caedbf83cc9a1959610830563565889878bc95f115868bbf545d1914acf28e'
$kitHash = 'de854818131d61c8ef1178ed5a26d181b310d90ed08e8219ec9c82b62160b962'
Assert-Hash $QtSource $sourceHash
Assert-Hash $QtKitArchive $kitHash
$crt = @(Get-ChildItem -LiteralPath "$env:VCToolsRedistDir\x64" -Directory -Filter 'Microsoft.VC*.CRT')
if ($crt.Count -ne 1) { throw 'Activate the x64 developer shell used for this build.' }

$qtPaths = @{
    'Qt6Core.dll' = 'bin/Qt6Core.dll'
    'Qt6Gui.dll' = 'bin/Qt6Gui.dll'
    'Qt6Widgets.dll' = 'bin/Qt6Widgets.dll'
    'platforms\qwindows.dll' = 'plugins/platforms/qwindows.dll'
    'styles\qmodernwindowsstyle.dll' = 'plugins/styles/qmodernwindowsstyle.dll'
}
$app = "$stage\Safeparts"
$expected = @('Safeparts.exe','LICENSE','qt.conf') + @($qtPaths.Keys) +
    @(Get-ChildItem -LiteralPath $crt[0].FullName -File -Filter '*.dll' | ForEach-Object Name)
$actual = foreach ($entry in Get-ChildItem -LiteralPath $stage.FullName -Recurse -Force) {
    if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Redirected stage entry.' }
    if (!$entry.PSIsContainer -and $entry.FullName.StartsWith("$app\")) {
        [IO.Path]::GetRelativePath($app, $entry.FullName)
    }
}
if (Compare-Object $actual $expected -CaseSensitive) { throw 'Unexpected runtime contents.' }
$hashes = @{}
$manifest = foreach ($name in $expected) {
    $hashes[$name] = (Get-FileHash -LiteralPath "$app\$name").Hash
    "$($hashes[$name])  $name"
}
if (Compare-Object $manifest (Get-Content -LiteralPath "$stage\SHA256SUMS") -CaseSensitive) {
    throw 'Staged hashes differ from SHA256SUMS.'
}
Assert-Hash "$repo\LICENSE" $hashes['LICENSE']
$portable = 'Safeparts-Portable-x64.exe'
$portableHash = $null
$build = $null
if (Test-Path -LiteralPath "$stage\$portable") {
    $build = Get-Content -LiteralPath "$stage\build-info.json" -Raw | ConvertFrom-Json
    $head = git -C $repo rev-parse HEAD
    if ($LASTEXITCODE -or $head -cne $build.commit) { throw 'The portable stage requires its original commit.' }
    $changes = git -C $repo status --porcelain
    if ($LASTEXITCODE -or $changes) { throw 'The portable stage requires a clean worktree.' }
    Assert-Hash "$repo\Cargo.lock" $build.cargoLockSHA256
    Assert-Hash "$stage\SHA256SUMS" $build.manifestSHA256
    $portableHash = (Get-FileHash -LiteralPath "$stage\$portable").Hash
    if ($portableHash -ne $build.portableSHA256) { throw 'The portable launcher differs from its build record.' }
    if ((Get-Content -LiteralPath "$stage\$portable.sha256" -Raw).Trim() -cne "$portableHash  $portable") {
        throw 'Unexpected portable checksum.'
    }
}

# Preserve previous attempts. A completed attempt has a top-level SHA256SUMS.
$id = [guid]::NewGuid()
$out = (New-Item -ItemType Directory -Path "$base\license-$id").FullName
$kit = (New-Item -ItemType Directory -Path "$base\qt-input-$id").FullName
$qt = (New-Item -ItemType Directory -Path "$out\Qt").FullName
$rust = (New-Item -ItemType Directory -Path "$out\Rust").FullName
Copy-Item -LiteralPath "$app\LICENSE" -Destination $out
Copy-Item -LiteralPath "$stage\SHA256SUMS" -Destination "$out\runtime.sha256"
Copy-Item -LiteralPath "$repo\Cargo.lock" -Destination $rust
$sourceName = 'qtbase-everywhere-src-6.9.1'
$archive = "$qt\$sourceName.tar.xz"
Copy-Item -LiteralPath $QtSource -Destination $archive
Assert-Hash $archive $sourceHash
$metadata = @('sbom/qtbase-6.9.1.spdx.json','config_qtbase.opt','config_qtbase.summary')
$kitFiles = @($qtPaths.Values) + $metadata
tar.exe -xf (Get-Item -LiteralPath $QtKitArchive).FullName -C $kit @kitFiles
if ($LASTEXITCODE) { throw 'Could not read the Qt kit.' }
foreach ($file in $metadata) { Copy-Item -LiteralPath "$kit\$file" -Destination $qt }
$sbom = Get-Content -LiteralPath "$qt\qtbase-6.9.1.spdx.json" -Raw | ConvertFrom-Json
$qtFiles = foreach ($name in $qtPaths.Keys | Sort-Object) {
    $path = $qtPaths[$name]
    Assert-Hash "$kit\$path" $hashes[$name]
    $file = @($sbom.files | Where-Object fileName -CEQ "./$path")
    if ($file.Count -ne 1) { throw "Missing Qt file record for $path" }
    $declared = ($file[0].checksums | Where-Object algorithm -EQ SHA1).checksumValue
    $observed = (Get-FileHash -LiteralPath "$app\$name" -Algorithm SHA1).Hash
    [ordered]@{ path=$name; kitAndStageSHA256=$hashes[$name]; license=$file[0].licenseConcluded
        spdxSHA1=$declared; stageSHA1=$observed; spdxMatches=($declared -eq $observed) }
}

# Preserve source notices including bundled third parties. This over-approximates the linked set.
tar.exe -xf $archive -C $qt "$sourceName/.tag" "$sourceName/LICENSES" '*/qt_attribution.json' '*/LICENSE*' '*/*_LICENSE' '*/COPYING*' '*/COPYRIGHT*'
if ($LASTEXITCODE) { throw 'Could not extract Qt notices.' }
$tag = (Get-Content -LiteralPath "$qt\$sourceName\.tag" -Raw).Trim()
if ($tag -ne '2ad23cd72d5f122f88ce95792a4323d639c27d25' -or
    $sbom.packages.externalRefs.referenceLocator -notcontains "pkg:generic/TheQtCompany/qtbase@$($tag.Substring(0,8))+HEAD") {
    throw 'Qt source tag does not match the kit package identifier.'
}
$sbom.packages | Select-Object name,versionInfo,licenseConcluded,copyrightText,comment |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$qt\packages.json"

$runtime = foreach ($dll in Get-ChildItem -LiteralPath $crt[0].FullName -File -Filter '*.dll') {
    Assert-Hash $dll.FullName $hashes[$dll.Name]
    [ordered]@{ name=$dll.Name; version=$dll.VersionInfo.FileVersion
        copyright=$dll.VersionInfo.LegalCopyright; sha256=$hashes[$dll.Name] }
}

# cargo tree limits reachability to the bridge. Include host macros and build helpers
# conservatively. The standalone CXX generator has its own locked package.
Push-Location -LiteralPath $repo
try {
    $target = 'x86_64-pc-windows-msvc'
    $metadata = cargo metadata --locked --offline --filter-platform $target --format-version 1 | ConvertFrom-Json
    if ($LASTEXITCODE) { throw 'Locked Cargo metadata failed.' }
    $cmd = @('tree','--locked','--offline','--target',$target,'-p','safeparts_desktop_bridge','--prefix','none','--no-dedupe')
    $normal = @(cargo @cmd --edges normal | Sort-Object -Unique)
    if ($LASTEXITCODE) { throw 'Cargo normal graph failed.' }
    $graph = @(cargo @cmd --edges normal,build | Sort-Object -Unique)
    if ($LASTEXITCODE) { throw 'Cargo build graph failed.' }
    $sysroot = rustc --print sysroot
    if ($LASTEXITCODE) { throw 'Cannot find the Rust sysroot.' }
    $compiler = rustc -vV
    if ($LASTEXITCODE -or $compiler -notcontains 'release: 1.93.0' -or $compiler -notcontains "host: $target") {
        throw 'Use the same Rust 1.93.0 x64 toolchain as the build.'
    }
} finally { Pop-Location }

Copy-Item -LiteralPath "$sysroot\share\doc\rust\COPYRIGHT-library.html" -Destination $rust
Copy-Item -LiteralPath "$sysroot\share\doc\rust\licenses" -Destination $rust -Recurse
$crates = foreach ($entry in $graph) {
    if ($entry -notmatch '^(\S+) v(\S+)') { throw "Unknown Cargo record $entry" }
    $name = $Matches[1]
    $version = $Matches[2]
    $pkg = @($metadata.packages | Where-Object { $_.name -ceq $name -and $_.version -ceq $version })
    if ($pkg.Count -ne 1) { throw "Ambiguous package $entry" }
    $p = $pkg[0]
    if (!$p.source) {
        if ($name -notin 'safeparts_core','safeparts_desktop_bridge') { throw 'Unexpected local dependency.' }
        continue
    }
    if ($p.source -ne 'registry+https://github.com/rust-lang/crates.io-index') { throw "Unsupported registry for $name" }
    $root = Split-Path -Parent $p.manifest_path
    $texts = @(Get-ChildItem -LiteralPath $root -File -Recurse | Where-Object {
        $_.Name -match '^(LICENSE|LICENCE|COPYING|NOTICE|COPYRIGHT|UNLICENSE)' -or $_.FullName -eq $p.license_file
    })
    $included = foreach ($file in $texts) {
        $relative = [IO.Path]::GetRelativePath($root, $file.FullName)
        $dest = "$rust\$name-$version\$relative"
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $dest))
        Copy-Item -LiteralPath $file.FullName -Destination $dest
        $relative
    }
    $fallback = $null
    if (!$texts.Count -and $p.license -ceq 'CC0-1.0') {
        # bitcoin_hashes declares CC0 but ships no text. Reuse the same SPDX license text.
        $fallback = "Qt/$sourceName/LICENSES/CC0-1.0.txt"
        if (!(Test-Path -LiteralPath "$out/$fallback" -PathType Leaf)) { throw 'Missing CC0 license.' }
    }
    [ordered]@{ name=$name; version=$version; license=$p.license; repository=$p.repository; fallbackText=$fallback
        normalReachable=($entry -in $normal); notices=@($included) }
}
$cxx = @($crates | Where-Object name -EQ 'cxx')
if ($cxx.Count -ne 1) { throw 'Expected a single CXX version.' }
$generator = "cxxbridge-cmd-$($cxx[0].version)"
$cargoHome = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { "$HOME\.cargo" }
$tools = @(Get-ChildItem -Path "$cargoHome\registry\src\*\$generator" -Directory)
if ($tools.Count -ne 1) { throw 'Expected one cached CXX generator, as for the native build.' }
$toolDir = New-Item -ItemType Directory -Path "$rust\$generator"
foreach ($doc in 'LICENSE-MIT','LICENSE-APACHE','Cargo.toml') {
    Copy-Item -LiteralPath "$($tools[0].FullName)\$doc" -Destination $toolDir.FullName
}
[ordered]@{
    status='Local review only'
    stage=$stage.Name
    portableBuild=$build
    portableSHA256=$portableHash
    qtSourceSHA256=$sourceHash
    qtSourceTag=$tag
    qtArchiveSHA256=$kitHash
    qtFiles=$qtFiles
    vcRuntime=$runtime
    rustCompiler=$compiler
    bridgeGenerator=$generator
    cargoNormalAndBuildCandidates=$crates
    missingCrateTexts=@($crates | Where-Object { !$_.notices.Count -and !$_.fallbackText } | ForEach-Object name)
    openChecks=@(
        'Confirm source sufficiency and reconcile kit SPDX checksums with shipped files.'
        'Review Qt third-party notices, Rust license choices and any missing notices against the linked code.'
        'Verify the right to redistribute the VC runtime and the statically linked launcher runtime.'
        'Verify replacement with a rebuilt compatible Qt and provide the unpacked folder alongside the launcher.'
    )
} | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath "$out\inventory.json"

@'
Safeparts uses Qt 6.9.1 Core, Gui, Widgets, the Windows platform plugin and the modern Windows style.
The Qt directory contains the source archive, notices and LGPLv3 and GPLv3 texts under LICENSES.
The inventory includes build dependencies and Qt components that might not be present in the app.

To try a modified Qt, make a separate copy of the unpacked Safeparts folder and close the app.
Replace Qt6Core.dll, Qt6Gui.dll, Qt6Widgets.dll, platforms\qwindows.dll and styles\qmodernwindowsstyle.dll
in the copy with a trusted, binary-compatible x64 MSVC build. Keep qt.conf in place.
Run Safeparts.exe directly from that copy. The portable launcher uses its own embedded libraries.
Use synthetic data when testing your changes.
'@ | Set-Content -LiteralPath "$out\Qt-replacement.txt"

$checks = foreach ($file in Get-ChildItem -LiteralPath $out -Recurse -File | Sort-Object FullName) {
    "$((Get-FileHash -LiteralPath $file.FullName).Hash)  $([IO.Path]::GetRelativePath($out, $file.FullName))"
}
$checks | Set-Content -LiteralPath "$out\SHA256SUMS"
Write-Host "Local review material in $out"
