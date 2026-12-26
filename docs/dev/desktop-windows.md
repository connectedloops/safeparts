# Build Safeparts Desktop on Windows

The [Windows x64 release](surfaces/release.md#windows-x64) shares the [Qt app](../../apps/desktop/AGENTS.md) and [Rust bridge](../../crates/safeparts_desktop_bridge/AGENTS.md) with the Mac app. ARM64 builds are for local testing only. Use synthetic data to test Split and Combine. Leave the retired WinUI code under `windows/` out of the build.

## Build and launch

Use [MinGW-w64 for the x64 release](#build-the-x64-portable-candidate). The default development build and GitHub-hosted Windows CI use MSVC on x64 and ARM64. They don't verify the MinGW build.

### MSVC development build

Install the Visual Studio C++ desktop workload with the VS 2022 (v143) tools, Windows SDK and matching VC redistributable files. You also need PowerShell 7, CMake 3.21 or newer, Ninja, Rust 1.93.0 and the Qt 6.9.1 MSVC desktop kit. Match the CPU across the developer shell, Rust host (`rustc -vV`) and Qt kit:

| Machine | Rust host | Qt kit |
| --- | --- | --- |
| x64 | `x86_64-pc-windows-msvc` | `msvc2022_64` |
| ARM64 | `aarch64-pc-windows-msvc` | `msvc2022_arm64` |

Open a Visual Studio developer shell with v143 active for that target. From the repository root, point `QT_ROOT_DIR` at the kit directory, not its `bin` subdirectory. For example, on x64:

```powershell
$env:QT_ROOT_DIR = 'C:\Qt\6.9.1\msvc2022_64'
pwsh -NoProfile -File .\apps\desktop\scripts\build_windows.ps1
```

The build may fetch Rust dependencies. It checks the generated CXX contract, file I/O, paste handling and an offscreen Split and Combine round trip, then stages the GUI and checks that it launches. Open `Safeparts.exe` in the new `target\desktop-windows\<arch>\stage-<id>\Safeparts` folder. The build writes `SHA256SUMS` beside the folder. For an offline test, copy the entire `Safeparts` folder to an isolated, disconnected Windows machine with the same CPU. Run the staged executable, not the one under `build`.

To check a relocated copy, run the following in PowerShell 7. It checks the executable's CPU type against the host before launch, then checks the loaded Qt and VC runtime paths and closes the window. An emulated x64 app does not count as an ARM64 test.

```powershell
.\apps\desktop\scripts\smoke_windows.ps1 -AppDir 'C:\Test\Safeparts'
```

For the full Qt action tests, run `./apps/desktop/scripts/build_windows.ps1 -DesktopActions` in an isolated interactive PowerShell 7 developer session. These tests replace the system clipboard with synthetic text. Clipboard history and sync can retain copies. Windows treats a NUL character as the end of ordinary clipboard text. For text containing NUL, Safeparts uses a custom clipboard format that other apps may not recognize. Use Save to get the complete bytes into other apps.

## Build the x64 portable candidate

Start with a clean checkout on native x64. Check that `git status --porcelain --untracked-files=all` prints nothing. For 0.1.0, use PowerShell 7, CMake 3.21 or newer, Ninja and Qt 6.9.1 (`win64_mingw`). Put Qt's MinGW-w64 GCC 13.1.0 and `windres` first on `PATH`. Use Rust 1.93.0 with host `x86_64-pc-windows-gnu` and its bundled LLD. Check `rustc -vV` and leave `CARGO_BUILD_TARGET` unset. Adjust the Qt paths to match your installation:

```powershell
$env:QT_ROOT_DIR = 'C:\Qt\6.9.1\mingw_64'
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;$env:PATH"
pwsh -NoProfile -File .\apps\desktop\scripts\build_windows.ps1 -MinGW -Portable
```

This builds both the launcher and app with MinGW-w64 under `target/desktop-windows/mingw-only-x64`. The offscreen tests cover the bridge contract, file I/O, paste admission, file round trip and format menu. The app ships with Qt, `libgcc_s_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll`. It uses Windows' `msvcrt.dll` and needs no Visual C++ Redistributable.

The launcher allows only listed Windows system DLL imports, restricts dependent loads to System32 and retains high-entropy ASLR and NX. The launcher, Qt and GNU runtime DLLs lack Control Flow Guard (CFG) and Control-flow Enforcement Technology (CET) compatibility.

For an MSVC development comparison, use `build_windows.ps1 -Portable` in the x64 developer shell. ARM64 builds use the folder format only.

The last line gives the path to `Safeparts-Portable-x64.exe`. Check the Windows properties of both the launcher and the staged `Safeparts.exe` against the [release versions](surfaces/release.md#windows-x64). The file `Safeparts-Portable-x64.exe.sha256` covers the unsigned launcher. `SHA256SUMS` covers the contents of the `Safeparts` folder. Keep that folder for tests with replacement Qt libraries.

After both smoke tests, the build checks the checkout again. It writes `build-info.json` beside the launcher with the Git commit and SHA-256 hashes of `Cargo.lock`, the portable EXE and `SHA256SUMS`. Keep this file with the test evidence.

Copy just the portable EXE to try it elsewhere. Each launch needs a writable `%LOCALAPPDATA%\Temp` on a fixed drive with persistent access controls. The launcher unpacks the app and runtime into a new folder private to your account. After the app closes it removes unchanged runtime files and empty folders. A locked file or forced termination can leave files behind.

The build tests two concurrent launches from a path with spaces and non-ASCII characters. It checks native x64, runtime hashes, file permissions, loaded DLL paths and cleanup. To repeat the test, set `$stage` to the exact directory from that build, replacing `<id>` below. For the separate smoke test, point `-AppDir` at the extracted app folder.

```powershell
$stage = 'target\desktop-windows\mingw-only-x64\stage-<id>'
.\apps\desktop\scripts\test_portable_windows.ps1 -StageDir $stage -MinGW
.\apps\desktop\scripts\smoke_windows.ps1 -AppDir 'C:\Test\Safeparts' -MinGW
```

## Check the staged app

1. Enter a test note. Leave the default at 2 of 3 and Words. Select **Split**, choose **Inputs**, then scroll back to the same result cards. Save two different shares to new files on NTFS before switching modes. If Save fails, choose a fresh filename in a local folder without links or junctions. Safeparts checks for private access before overwriting. A failed save can leave an empty or partial file.
2. Switch to **Combine** (`Ctrl+2`). This clears the Split session. Select **Load share files**, choose both files and leave the format on Auto. Confirm that the app waits until you press **Combine** (`Ctrl+Enter`) and then shows the original note.
3. Select **Start over** and switch to **Split** (`Ctrl+1`). Choose a small synthetic binary file, enable **Protect with passphrase**, then repeat the round trip. Try a wrong passphrase before the right one. Save the recovered bytes to a new file and compare both files with `Get-FileHash`. Copy is for text only.
4. Close and reopen the app. Check that it starts empty. Saved files and the clipboard are separate from app state.

## Collect license material for review

For 0.1.0, compare the staged DLLs with the MinGW Qt kit and GCC installation. Review the Rust dependencies and match the [Windows notices and source archives](surfaces/release.md#windows-x64) to the binaries, including the launcher's statically linked runtime code. Test library replacement in the folder build. Safeparts' MIT license does not cover bundled dependencies.

### MSVC only

`windows_license_material.ps1` checks MSVC x64 stages only. Use Windows `tar.exe` with `.7z` and `.tar.xz` support. Check that the Rust toolchain includes its license files under `share/doc/rust` in the directory printed by `rustc --print sysroot`.

Keep the original [Qt 6.9.1 x64 kit archive](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_691/qt6_691/qt.qt6.691.win64_msvc2022_64/6.9.1-0-202505291653qtbase-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z) and the [Qt Base source archive](https://download.qt.io/archive/qt/6.9/6.9.1/submodules/qtbase-everywhere-src-6.9.1.tar.xz) locally. With the build environment still active, set `$stage` to `target\desktop-windows\x64\stage-<id>` and adjust the archive paths to match your machine.

```powershell
pwsh -NoProfile -File .\apps\desktop\scripts\windows_license_material.ps1 `
    -StageDir $stage `
    -QtSource target/windows-license-input/qtbase-everywhere-src-6.9.1.tar.xz `
    -QtKitArchive "$HOME/Qt/qtbase.7z"
```

The script compares the staged DLLs with the Qt kit and VC runtime. Review the notices, source material, Rust dependencies and checksums under `target\desktop-windows\x64\license-<id>`. The Rust inventory can include crates the linker omitted. Confirm which dependencies ship, check the corresponding sources and test library replacement before distribution.

## Refresh the Windows icon

The icon comes from the active web artwork. To regenerate it with ImageMagick, run `magick web/public/icon-512.png -define icon:auto-resize=256,64,48,32,24,16 apps/desktop/resources/Safeparts.ico` from the repository root.

## What remains unverified

[Windows CI](../../.github/workflows/desktop-windows.yml) and the local smoke test are development checks. Neither establishes a minimum OS version or a clean offline install. Record native results separately for x64 and ARM64 against [issue 148](https://github.com/connectedloops/safeparts/issues/148) and the [desktop acceptance checklist](https://github.com/connectedloops/safeparts/issues/136#issuecomment-5740929624). Include the commit, kit and OS versions, CPU, exact commands and outcomes. Keep sensitive content out of evidence.

Windows may materialize another process's entire clipboard payload during `GetClipboardData`, before the app can measure it. The 16 MiB paste limit bounds the UTF-8 conversion, not that OS allocation. Before accepting Windows Paste, measure peak working set and private commit with oversized and delayed-rendered text from a separate synthetic clipboard owner. Confirm that rejection preserves the current selection and results. The Mac clipboard exception does not cover Windows.

Keep new local builds private until publication is explicitly authorized. Track native workflows and accessibility, memory use, network and file activity, and clean-host offline tests separately from release availability. Review the dependency audit, license material, signing plan and SmartScreen behavior for each release. Printing remains deferred.
