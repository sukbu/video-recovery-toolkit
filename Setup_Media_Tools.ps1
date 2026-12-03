# Optional per-user media tools. No Python or system-wide PATH changes.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if (-not [Environment]::Is64BitOperatingSystem -or $env:PROCESSOR_ARCHITECTURE -eq 'ARM64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'ARM64') { throw 'This setup supports Windows x64 only. Install matching binaries manually on other architectures.' }
$toolsRoot = Join-Path $env:LOCALAPPDATA 'VideoRecoveryToolkit\tools'
$ff = Join-Path $toolsRoot 'ffmpeg'
$un = Join-Path $toolsRoot 'untrunc'
New-Item -ItemType Directory -Force -Path $toolsRoot | Out-Null
$work = Join-Path $toolsRoot ('setup-native-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
function GetVerified([string]$url,[string]$target,[string]$hash) {
    if ($hash -notmatch '^[0-9A-Fa-f]{64}$') { throw 'Invalid expected SHA-256.' }
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $target -UseBasicParsing -TimeoutSec 900
    $actual = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    if ($actual -ine $hash) { throw "SHA-256 mismatch. Refusing to extract or run $target." }
    Write-Host "Verified $actual"
}
try {
    $ffPresent = ((Test-Path (Join-Path $ff 'bin\ffmpeg.exe')) -and (Test-Path (Join-Path $ff 'bin\ffprobe.exe'))) -or ((Get-Command ffmpeg.exe -ErrorAction SilentlyContinue) -and (Get-Command ffprobe.exe -ErrorAction SilentlyContinue))
    if (-not $ffPresent) {
        if ((Read-Host 'Download FFmpeg/FFprobe from Gyan (Y/N)') -match '^(?i:y|yes)$') {
            $url='https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip'
            $sum=Join-Path $work 'ff.sha256'; $archive=Join-Path $work 'ff.zip'
            Invoke-WebRequest -Uri ($url+'.sha256') -OutFile $sum -UseBasicParsing -TimeoutSec 120
            $hash=[regex]::Match((Get-Content -LiteralPath $sum -Raw),'(?i)\b[a-f0-9]{64}\b').Value
            GetVerified $url $archive $hash
            $expanded=Join-Path $work 'ff'; Expand-Archive -LiteralPath $archive -DestinationPath $expanded
            $exe=Get-ChildItem -LiteralPath $expanded -Recurse -File -Filter 'ffmpeg.exe' | Where-Object { Test-Path (Join-Path $_.DirectoryName 'ffprobe.exe') } | Select-Object -First 1
            if (-not $exe) { throw 'Expected FFmpeg and FFprobe not found.' }
            if (Test-Path -LiteralPath $ff) { throw 'Existing incomplete FFmpeg directory. Keep it; select the extracted tool manually or move the old directory before retrying.' }
            Move-Item -LiteralPath (Split-Path -Parent $exe.DirectoryName) -Destination $ff
        }
    } else { Write-Host 'FFmpeg/FFprobe already present.' }
    if (-not (Test-Path (Join-Path $un 'untrunc.exe')) -and -not (Get-Command untrunc.exe -ErrorAction SilentlyContinue)) {
        if ((Read-Host 'Download Untrunc x64 for missing-moov recovery (Y/N)') -match '^(?i:y|yes)$') {
            $archive=Join-Path $work 'untrunc.zip'
            GetVerified 'https://github.com/anthwlock/untrunc/releases/download/latest/untrunc_x64.zip' $archive '4d6af7944f524d868dba3600ceee02fee5398e9369acce8cf68a2b83de6fd422'
            $expanded=Join-Path $work 'un'; Expand-Archive -LiteralPath $archive -DestinationPath $expanded
            $exe=Get-ChildItem -LiteralPath $expanded -Recurse -File -Filter 'untrunc.exe' | Select-Object -First 1
            if (-not $exe) { throw 'Untrunc executable not found.' }
            if (Test-Path -LiteralPath $un) { throw 'Existing incomplete Untrunc directory. Preserve it and select the extracted executable manually.' }
            Move-Item -LiteralPath $exe.DirectoryName -Destination $un
        }
    } else { Write-Host 'Untrunc already present.' }
    Write-Host 'Setup complete. Launch the native app; it searches the per-user tools directory automatically.'
    Remove-Item -LiteralPath $work -Recurse -Force
} catch { Write-Error ($_.Exception.Message + "`nTemporary downloads retained at $work. If a rolling release changed, use the upstream site and verify its new digest manually."); exit 1 }
