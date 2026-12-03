# Video Recovery Toolkit — native C++ preview

**2.0.0-alpha.7 · Windows x64 GUI source + portable native CLI**

A local, non-destructive video integrity scanner and recovery coordinator. The C++17 core directly inspects MP4 top-level box headers, runs native FFmpeg/FFprobe, and routes missing-moov files to native Untrunc. No Python interpreter or Python packages are required to run the C++ application. The FFmpeg and Untrunc binaries are separate dependencies, not statically linked into this preview.

## Start on Windows

1. Extract the ZIP and double-click `Build_and_Run.cmd` to build and open the native application.
2. The source preview builds the Win32 GUI and CLI with installed Visual Studio C++ Build Tools and CMake, then opens the GUI. If these are missing, install the **Desktop development with C++** workload (including MSVC, Windows SDK and CMake) first. The compiler is needed to build the preview, not to use a prebuilt executable.
3. FFmpeg and FFprobe must be available. Chocolatey installs, PATH and the per-user directory from the previous Toolkit launcher are detected. If they are installed already, start with those copies. If Untrunc is missing, use `Setup_Media_Tools.cmd` (prompts before downloads) or select the executable from [upstream releases](https://github.com/anthwlock/untrunc/releases). The helper also offers FFmpeg installation and verifies SHA-256 before extraction. Its Untrunc digest is pinned to protect against a changed rolling release.
4. Choose a source folder, an output folder, **Quick scan**, one worker on HDD, and leave **Auto-repair damaged files** enabled. Use a matching reference recording for missing-moov recovery if available. Start the scan. To repair an individual file, wait until the scan is complete, select that file's row and click **Repair selected**. Click any column header to sort the results. Click it again to reverse the order. Size and duration sort numerically.

The source archive builds the native Win32 GUI and CLI. The earlier Python launcher is available in `legacy/`. Windows compilation and interactive testing of alpha.7 are pending. GitHub Actions can build Windows binaries and supply them as downloadable artifacts.

### Downloaded PowerShell helpers

If an optional helper reports that its `.ps1` file is unsigned, use `Get-ExecutionPolicy -List` in **Windows PowerShell** to see the active scopes. Under `RemoteSigned`, Windows can mark a downloaded script as coming from the internet. After reviewing the script, remove that marker from the one file you intend to run. For example, to use the media installer from the extracted Toolkit directory:

```powershell
Unblock-File -LiteralPath '.\Setup_Media_Tools.ps1'
.\Setup_Media_Tools.cmd
```

`AllSigned` requires a script from a trusted signer. The app launcher and native named export are available with the PowerShell policy in place. You can also select existing media tools directly in the app. [Microsoft Learn](https://learn.microsoft.com/powershell/module/microsoft.powershell.core/about/about_execution_policies)

## Scan policy and performance

| Mode | What it checks | Limitations |
|---|---|---|
| Quick (default) | Native MP4 headers and FFprobe metadata | Does not decode frames |
| Sample | Short decoded windows near start, middle and end where length is known | Can miss corruption between windows |
| Packet | Full compressed packet read without decoding | Cannot identify all decode errors |
| Deep | All mapped video/audio streams decoded | CPU and disk intensive |

For recognizable MP4 files with `ftyp`, `mdat`, and no `moov`, the native header scan may detect the problem without starting FFprobe. This is a heuristic, not a complete ISO BMFF validator. Parallel diagnosis is optional (1–8 CLI workers, 1–4 GUI). A single worker is recommended for rotating disks; multiple workers can worsen HDD seeking and CPU contention. All diagnosis finishes before automatic repair. Recovery remains sequential. The separate **Repair validation** selector defaults to Sample (short decoded windows); choose Deep for full decoding. The status line identifies scan, repair and recovery validation separately.

## GPU acceleration

**Use GPU when available** is enabled by default. Clear the checkbox or pass `--gpu off` to use the CPU for all decoding and re-encoding.

| Stage | Hardware used when available |
|---|---|
| Sample and Deep scans, including repair validation | NVIDIA NVDEC via CUDA, with D3D11VA on Windows and VAAPI on Linux as alternatives |
| Optional H.264 salvage re-encoding after remux attempts | NVIDIA NVENC, plus Intel Quick Sync and AMD AMF on Windows |

Toolkit checks the installed FFmpeg build and tests device or encoder initialization. Supported codecs, profiles, resolutions and drivers vary by device. If hardware decoding fails or produces decode errors or an incomplete result, Toolkit retries with another available decoder or the CPU and uses the successful attempt for the report. H.264 salvage decodes input in software and sends frames to the hardware encoder. If hardware encoding fails or the candidate cannot pass validation, Toolkit continues to the next encoder and eventually to `libx264`.

Quick and Packet scans, stream-copy remuxing, audio processing and Untrunc do not use video acceleration. Hardware helps most when decoding or encoding limits throughput. Disk speed and GPU initialization can dominate short scans or runs from an HDD. Use `scan_decoder`, `validation_decoder`, `method` and the subprocess logs to compare runs. For an independent check, repeat a Deep validation with GPU disabled. CPU and hardware decoders can report errors differently.

## Recovery behavior

- Normal damage: stream-copy remux, preferring MOV for a MOV original or MKV for an MKV original, then trying the remaining MP4/MKV options and optional H.264/AAC salvage. Re-encoding can alter quality and timestamps; subtitles/data/attachments are not targeted.
- Missing `moov`: use the selected reference or up to three healthy-looking nearby same-extension recordings in the same directory. Try Untrunc's normal recovery and unknown-byte skipping. Reference selection by modification-time proximity is a heuristic; match the actual encoder, resolution, FPS, and audio settings manually when possible. Reference-based outputs are always marked uncertain even when sampled or fully decoded successfully.
- `SAMPLE_VALIDATED` means sampled windows passed and available duration/stream counts agree; gaps have not been checked. `VERIFIED` means deep validation passed with no detected significant duration/stream count discrepancy; it does not prove bit-for-bit equivalence or complete content. `UNCERTAIN` means a playable candidate with potentially missing content. `UNVERIFIED` is a candidate that did not pass the selected validation. No candidate or missing engine/reference is explicitly reported. Inspect actual playback and audio sync.
- Zero-byte inputs cannot be recovered by this toolkit. Physical disk failure is outside scope. If a disk has I/O failures, stop repeated scans and prioritize imaging or professional recovery.

Each run creates a subfolder such as `run_2026-12-03_23-54-10_Drive-D_quick-repair` under the output folder. The name uses the computer's local start time, the source folder or filename stem, and the scan mode and action. Name collisions get a suffix such as `_2`. Open a run to find its UTF-8 TXT/CSV/JSON reports, subprocess logs and recovery candidates.

The status area shows **Elapsed** while work runs and **Total time** when it ends. It estimates the active scan or repair queue after measuring completed files. When FFmpeg provides media progress, the status area can also estimate the current step. Remaining time starts at **Estimating...** and may change as file sizes, codecs and repair methods change. An auto-repair queue is established after scanning. The CLI and text report include total time, and `report.json` records `elapsed_ms`.

Output directories and symlinks/junctions are excluded during discovery. Cancel stops the current native child process and saves completed rows. Reports are written at completion/cancellation; abrupt power loss may prevent a final report. Keep all originals. Logs and reports contain paths and may expose private data: redact before sharing.

## Recovered filenames

Open `run_*/recovered` to find the selected recovery candidate for each source. A repair of `2026-12-03/22-03.mp4` is saved as `recovered/2026-12-03/22-03.mp4`. If the recovery uses a different container, the stem stays the same and the extension follows the output format. When two outputs would occupy the same path, a suffix such as ` (2)` resolves the collision. Other attempts remain in `run_*/attempts`. The report records the selected file's path and validation status.

To organize an older run, build the Toolkit and run this in the extracted Toolkit folder after the run has saved `report.csv`. The command runs the native CLI and can be used from either PowerShell or Command Prompt.

```powershell
.\build-native\Release\vrt.exe --export-named "D:\_VideoRecovery\run_123_456"
```

The CLI copies candidates listed in `report.csv` to a new `recovered_named` folder without rescanning. The export is flat and adds numeric suffixes for duplicate names. It needs enough free space for the copies and records their paths and repair status in `Export_Report.txt`. The earlier `Export_Named_Recoveries.ps1` helper is also included.

## Native CLI

```powershell
.\build-native\Release\vrt.exe 'D:\' --repair --mode quick
.\build-native\Release\vrt.exe 'D:\Recordings' --mode packet --recursive --jobs 1
.\build-native\Release\vrt.exe 'D:\Recordings\clip.mp4' --mode deep --gpu auto
.\build-native\Release\vrt.exe 'D:\damaged.mp4' --repair --reference 'D:\healthy.mp4'
.\build-native\Release\vrt.exe 'D:\suspect.mp4' --force-repair --no-reencode -o 'E:\Recovered'
.\build-native\Release\vrt.exe --help
```

`--ffmpeg-dir` selects the directory containing both tools (or its parent); `--untrunc` selects an executable or directory. `--validation sample|deep` selects the independent recovery validation (default sample). A sample-validated recovery remains unconfirmed and returns exit code 2 for damaged inputs. `--no-auto-reference` disables automatic reference lookup. `--jobs 1..8` controls scan concurrency. Exit codes: 0 = no unresolved scan results; 1 = execution error; 2 = unresolved/uncertain; 130 = cancelled. CLI default is scan only; GUI default is scan and repair.

## Build on Linux/macOS

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/vrt --help
ctest --test-dir build --output-on-failure
# Optional developer tests (Python 3 and FFmpeg installed):
python3 tests/integration.py build/vrt
```

Portable C++ CLI uses POSIX spawn; Win32 GUI is Windows only. macOS build is not tested here. On Windows, build with MSVC and `/MT` static C++ runtime; third-party media executables may have their own dependencies. No direct libav* linking in this preview. Future work: direct library integration where justified by profiling, more complete report/checkpoint support, signed prebuilt releases and real Untrunc compatibility tests.

## Validation and license

See `TEST_RESULTS.txt`. Tests use generated synthetic media only. MIT license applies to Toolkit sources. FFmpeg, Untrunc, Python (legacy only) and build tools retain their own licenses; third-party executable binaries are not bundled. No telemetry or media uploads. Public bug reports should include version, mode, OS and redacted error details only.
