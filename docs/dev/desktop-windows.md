# Build Safeparts Desktop on Windows

Use this development build to test Split and Combine with synthetic data. It shares the [Qt app](../../apps/desktop/AGENTS.md) and [Rust bridge](../../crates/safeparts_desktop_bridge/AGENTS.md) with the Mac beta. There is no Windows release yet. Leave the retired WinUI code under `windows/` out of the build.

## Build and launch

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

## Check the staged app

1. Enter a test note. Leave the default at 2 of 3 and Words. Select **Split** and save two different shares to new files on NTFS. If Save fails, choose a fresh filename in a local folder without links or junctions. Safeparts checks for private access before overwriting. A failed save can leave an empty or partial file.
2. Switch to **Combine** (`Ctrl+2`). This clears the Split session. Select **Load share files**, choose both files and leave the format on Auto. Confirm that the app waits until you press **Combine** (`Ctrl+Enter`) and then shows the original note.
3. Select **Start over** and switch to **Split** (`Ctrl+1`). Choose a small synthetic binary file, enable **Protect with passphrase**, then repeat the round trip. Try a wrong passphrase before the right one. Save the recovered bytes to a new file and compare both files with `Get-FileHash`. Copy is for text only.
4. Close and reopen the app. Check that it starts empty. Saved files and the clipboard are separate from app state.

## Refresh the Windows icon

The icon comes from the active web artwork. To regenerate it with ImageMagick, run `magick web/public/icon-512.png -define icon:auto-resize=256,64,48,32,24,16 apps/desktop/resources/Safeparts.ico` from the repository root.

## What remains unverified

[Windows CI](../../.github/workflows/desktop-windows.yml) and the local smoke test are development checks. Neither establishes a minimum OS version or a clean offline install. Record native results separately for x64 and ARM64 against [issue 148](https://github.com/connectedloops/safeparts/issues/148) and the [desktop acceptance checklist](https://github.com/connectedloops/safeparts/issues/136#issuecomment-5740929624). Include the commit, kit and OS versions, CPU, exact commands and outcomes. Keep sensitive content out of evidence.

Windows may materialize another process's entire clipboard payload during `GetClipboardData`, before the app can measure it. The 16 MiB paste limit bounds the UTF-8 conversion, not that OS allocation. Before accepting Windows Paste, measure peak working set and private commit with oversized and delayed-rendered text from a separate synthetic clipboard owner. Confirm that rejection preserves the current selection and results. The Mac clipboard exception does not cover Windows.

Do not distribute the staged folder. Native workflow and accessibility checks, capacity measurements, network and storage traces, clean-host use, dependency and license review, corresponding sources and library replacement checks remain open. Printing is deferred.
