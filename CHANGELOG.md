# Changelog

## 2.0.0-alpha.7
- Display elapsed time, scan and repair estimates, and total time in the Windows status area. Include total time in CLI output and run reports.
- Name output folders with local start time, source name, scan mode and action.

## 2.0.0-alpha.6
- Sort results by clicking a column header. Click the same header again to reverse it. Size and duration use numeric order.
- Enable **Repair selected** when a file is selected and keep that file selected during a sort.
- Exclude personal GitHub publishing helpers from the public source package.

## 2.0.0-alpha.5
- Add native `--export-named` for previous runs. Export reads `report.csv` and works without PowerShell scripts.
- Clarify the build launcher, optional helper roles and Windows PowerShell policy messages.

## 2.0.0-alpha.4
- Save each selected recovery under its original filename and relative folder, using the actual extension for converted containers.
- Keep other attempts in their own directory and record the selected output path in the report.
- Add a PowerShell exporter for named copies from earlier runs.

## 2.0.0-alpha.3
- Use available hardware video decoders for Sample and Deep scans and repair validation, with CPU fallback.
- Try FFmpeg hardware H.264 encoders during optional salvage and fall back to libx264.
- Add the **Use GPU when available** checkbox, `--gpu auto|off` and decoder details in reports.

## 2.0.0-alpha.2
- Separate scan mode from recovery validation; default to sampled validation. Full decoding is opt-in for recovery candidates.
- Report validation mode and actual result; sampled checks never confer VERIFIED status.
- Label repair and validation phases and reset progress for the repair queue.

## 2.0.0-alpha.1 (native preview)
- C++17 native engine and Win32 GUI source; no Python runtime for the native app.
- Native MP4 top-level box scanning, four scan modes, optional parallel diagnosis.
- Native FFmpeg stream-copy and salvage, Untrunc reference routing, candidate deep validation.
- UTF-8 paths and reports, cancellation, shell-free process launching, isolated recovery outputs.
- Windows build script and CI artifact workflow. Actual Windows build/GUI and actual Untrunc recovery still need verification.
- Preserve v1.2 Python launcher and source under `legacy/` for fallback.

## 1.2.0
- Quick-first scans, sample and packet modes, Untrunc reference recovery integration.

## 1.1.0
- English interface and public source packaging.

## 1.0.0
- Initial diagnostic and recovery application.
