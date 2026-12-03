[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$RunFolder
)

$ErrorActionPreference = 'Stop'
$run = Get-Item -LiteralPath $RunFolder
if (-not $run.PSIsContainer -or $run.PSProvider.Name -ne 'FileSystem') {
    throw 'Select the run_* folder that contains report.json.'
}
$recoveryRoot = [IO.Path]::Combine($run.FullName, 'recovered')
$prefix = $recoveryRoot + [IO.Path]::DirectorySeparatorChar
$reportPath = [IO.Path]::Combine($run.FullName, 'report.json')
$report = Get-Content -LiteralPath $reportPath -Raw -Encoding UTF8 | ConvertFrom-Json
$rows = @($report.files | Where-Object { $_.recovered_path -and $_.path })
if ($rows.Count -eq 0) {
    Write-Host 'report.json lists no recovery candidates.'
    return
}

# 기존 실행 결과의 파일명 대응 관계는 report.json에서 읽습니다.
$originalNames = @{}
foreach ($row in $report.files) {
    if ($row.path) { $originalNames[[IO.Path]::GetFileName($row.path)] = $true }
}

$destination = [IO.Path]::Combine($run.FullName, 'recovered_named')
if (Test-Path -LiteralPath $destination) {
    $destination += '_' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
}
[void][IO.Directory]::CreateDirectory($destination)
$log = [System.Collections.Generic.List[string]]::new()
$copied = 0

foreach ($row in $rows) {
    $temporary = [IO.Path]::Combine($destination, [Guid]::NewGuid().ToString('N') + '.tmp')
    try {
        $candidate = [IO.Path]::GetFullPath($row.recovered_path)
        if (-not $candidate.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Candidate is outside the selected run recovery folder.'
        }
        $item = Get-Item -LiteralPath $candidate
        if ($item.PSIsContainer -or $item.Length -eq 0) { throw 'Candidate is not a nonempty file.' }

        # 링크나 정션을 따라 선택한 실행 폴더 밖의 파일을 읽지 않습니다.
        $entry = $item
        do {
            if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Candidate path contains a reparse point.' }
            if ($entry.FullName -ieq $recoveryRoot) { break }
            $entry = Get-Item -LiteralPath ([IO.Path]::GetDirectoryName($entry.FullName))
        } while ($entry)

        $originalName = [IO.Path]::GetFileName($row.path)
        $stem = [IO.Path]::GetFileNameWithoutExtension($originalName)
        $extension = [IO.Path]::GetExtension($candidate)
        $converted = $extension -ine [IO.Path]::GetExtension($originalName)
        $name = $originalName
        if ($converted) { $name = $stem + $extension }
        $target = [IO.Path]::Combine($destination, $name)
        for ($suffix = 2; (Test-Path -LiteralPath $target) -or ($converted -and $originalNames.ContainsKey($name)); $suffix++) {
            $name = '{0} ({1}){2}' -f $stem, $suffix, [IO.Path]::GetExtension($name)
            $target = [IO.Path]::Combine($destination, $name)
        }

        # 복사를 마친 파일만 최종 이름으로 옮깁니다. 기존 파일은 덮어쓰지 않습니다.
        [IO.File]::Copy($candidate, $temporary, $false)
        [IO.File]::Move($temporary, $target)
        $log.Add(('COPIED [{0}] {1} -> {2}' -f $row.repair_status, $row.path, $target))
        $copied++
    } catch {
        $log.Add(('SKIPPED {0} | {1}' -f $row.path, $_.Exception.Message))
    } finally {
        if ([IO.File]::Exists($temporary)) { [IO.File]::Delete($temporary) }
    }
}

$summary = 'Copied {0} of {1} candidates to {2}' -f $copied, $rows.Count, $destination
@($summary; $log) | Set-Content -LiteralPath ([IO.Path]::Combine($destination, 'Export_Report.txt')) -Encoding UTF8
Write-Host $summary
