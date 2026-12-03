@echo off
setlocal DisableDelayedExpansion
set "VRT_SELF=%~f0"
title Video Recovery Toolkit - One-click launcher
powershell.exe -NoLogo -NoProfile -Command "$ErrorActionPreference='Stop'; $s=[IO.File]::ReadAllText($env:VRT_SELF); $marker=[string][char]35+' VRT_POWERSHELL_PAYLOAD'; $i=$s.IndexOf($marker); if($i -lt 0){throw 'Launcher payload missing.'}; & ([ScriptBlock]::Create($s.Substring($i+$marker.Length)))"
set "VRT_EXIT=%ERRORLEVEL%"
if not "%VRT_EXIT%"=="0" pause
exit /b %VRT_EXIT%
# VRT_POWERSHELL_PAYLOAD
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
# Only this application's own directory is written; no administrator rights or PATH changes.
$homeDir = Join-Path $env:LOCALAPPDATA 'VideoRecoveryToolkit'
$appDir = Join-Path $homeDir 'app-1.2.0'
$toolsDir = Join-Path $homeDir 'tools'
$pythonHome = Join-Path $toolsDir 'Python314'
$ffHome = Join-Path $toolsDir 'ffmpeg'
$unHome = Join-Path $toolsDir 'untrunc'
$logDir = Join-Path $homeDir 'setup-logs'
New-Item -ItemType Directory -Force -Path $homeDir,$appDir,$toolsDir,$logDir | Out-Null
$log = Join-Path $logDir ('setup-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.txt')
$work = $null
$mutex = $null
$locked = $false
$exitCode = 0
function Say([string]$msg) {
    Write-Host $msg
    Add-Content -LiteralPath $log -Value ('[' + (Get-Date -Format s) + '] ' + $msg) -Encoding UTF8
}
function Fetch([string]$url, [string]$out) {
    Say ('Downloading: ' + $url)
    Invoke-WebRequest -Uri $url -OutFile $out -UseBasicParsing -TimeoutSec 900
}
function Check-Hash([string]$file, [string]$expected) {
    if ($expected -notmatch '^[A-Fa-f0-9]{64}$') { throw 'Invalid published SHA-256.' }
    $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
    if ($actual -ine $expected) { throw ('SHA-256 mismatch: ' + $file) }
    Say ('SHA-256 OK: ' + $actual)
}
function Test-Python([string]$exe, [string[]]$prefix = @()) {
    if (-not $exe -or $exe -like '*\Microsoft\WindowsApps\python*.exe') { return $null }
    try {
        # Test both interpreter version and Tcl/Tk; isolate from PYTHONPATH and user-site packages.
        $test = 'import sys, tkinter; assert sys.version_info >= (3,10); w=tkinter.Tk(); w.withdraw(); w.update(); w.destroy(); print(sys.executable)'
        $result = & $exe @prefix -I -c $test 2>$null
        if ($LASTEXITCODE -eq 0) {
            $real = [string]($result | Select-Object -Last 1)
            if (Test-Path -LiteralPath $real -PathType Leaf) { return $real }
        }
    } catch { }
    return $null
}
function Find-Python {
    $paths = @((Join-Path $pythonHome 'python.exe'), (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python314\python.exe'))
    foreach ($p in $paths) {
        if (Test-Path -LiteralPath $p -PathType Leaf) {
            $good = Test-Python $p
            if ($good) { return $good }
        }
    }
    $launcher = Get-Command py.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    # Avoid invoking the new install manager when no runtime exists: use installed-runtime paths from -0p.
    if ($launcher) {
        try {
            $entries = & $launcher.Source -0p 2>$null
            foreach ($line in $entries) {
                if ($line -match '([A-Za-z]:\\.*?python(?:w)?\.exe)\s*$') {
                    $good = Test-Python $Matches[1]
                    if ($good) { return $good }
                }
            }
        } catch { }
    }
    foreach ($p in @(Get-Command python.exe -CommandType Application -All -ErrorAction SilentlyContinue)) {
        $good = Test-Python $p.Source
        if ($good) { return $good }
    }
    return $null
}
function Test-FFmpeg([string]$dir) {
    if (-not $dir) { return $false }
    $mpeg = Join-Path $dir 'ffmpeg.exe'
    $probe = Join-Path $dir 'ffprobe.exe'
    if (!(Test-Path -LiteralPath $mpeg -PathType Leaf) -or !(Test-Path -LiteralPath $probe -PathType Leaf)) { return $false }
    try {
        & $mpeg -version 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) { return $false }
        & $probe -version 2>$null | Out-Null
        return ($LASTEXITCODE -eq 0)
    } catch { return $false }
}
function Find-FFmpeg {
    $local = Join-Path $ffHome 'bin'
    if (Test-FFmpeg $local) { return $local }
    foreach ($cmd in @(Get-Command ffmpeg.exe -CommandType Application -All -ErrorAction SilentlyContinue)) {
        $dir = Split-Path -Parent $cmd.Source
        if (Test-FFmpeg $dir) { return $dir }
    }
    return $null
}
try {
    $mutex = New-Object System.Threading.Mutex($false, 'Local\VideoRecoveryToolkitBootstrap')
    try { $locked = $mutex.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { $locked = $true }
    if (-not $locked) { throw 'Video Recovery Toolkit is already running or setting up.' }
    Say 'Video Recovery Toolkit - One-click setup and launch'
    Say ('Application directory: ' + $appDir)
    $work = Join-Path $homeDir ('setup-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    # Embedded English engine, documentation and license.
    $payload = @'
UEsDBBQAAAAIAAAAg13X/yz8pDYAALCyAAARAAAAdmlkZW9fcmVjb3ZlcnkucHnVfWtz21aS6Hf/
CoxyfQ8QQRAlP+JQgWdtWZ7RjW15ZDnZKUWFAklQQkQCDABSUrSqmh+xv+H+sPkltx/nhRcl7c7U
7FUlBgGcZ5/uPv06jW/+sL0si+1Rmm0n2cpZ3FQXefbsyTfO1rdbzjifpNn50FlW061X+OTJxsbG
T+kkyZ3jZJyvkuLGOcnz2WVaOTvBrvP3v/2n8yEfxzNnRYUmaXye5WVaOnE2cQpVxf3T10Nn09n/
cOgF0OCTaZHPnSiaLqtlkUSRk84XeVFBnSyv4irNs/KJelScL+KiTHxnXK58ZxJXSZXOEycunUnl
O7+WeeY787i68J289J3flskSypYXyyqdwbUqluNKtVUuR4siHyclFCxv4J8qmS+m6QwqVBdFEuPU
4Sc07zvLZTrhYUKX8XgWl2VS6nGWk3Rc+eaV70zTZCYrLGA0s3SkCn+G2ydPfjo4/nJ49MkJHQFw
CwbiycG/n3yB21sRzBfPhQ+XfEWX53y5pEu8SvFylYzmdJ3T0+mMLlVJJXflVV4W53xJ6PrsfIGX
VT6ip9dTarWkS36+EndPPn5+Ht0zGGzk7smHN28PPnCxox/FULxLkoVTjuMMpgzgmUDJz8dHbw8i
evuXZTq+bLz+8ubj5w/y/Zd4vpglzfpv9n88OOECn+PxZVI1W/j65fPB/gnWX5aLZFwlE1iGeXye
wMuvn44P3rx78/bDAbz/muGSxqMZvvl4dPRT9PHwy5fDT3+Cdx/TsoTFduZ5vgK0kA1BuYOPn0/+
CgUO5ovqxkHcgIf7fz7Y/zF6/+bww8E7eLd/kcDEpjG8xCr7bz7tH3yQr+JsnMzw+d2T44PPbw6P
IwtoUADoBSfx4+Hnz1ThUw7YBHSyiNPCqQDZkwreHx+8Pzg+gGaj44O/fD08pqIf42p8gYMukmlS
JNAR/PptmRY0iq+fTo6/ftq3K3zNAPuzsV0KsPDw/SG9leQM4MNZGgBDIwfHJ28OP+EKzOIbBKAD
SzBJkfacbWARuG5VkgEdOcvsMsuvMqpnNf41g6ZToImJVbVIqjjNqBMNy2Oe+b3APDyKTg6OPyIc
XbFIijkuYJ45kyRLqWI8Rrp2gPHoR2m2WFbb+bKCi5MURV7gw+1c/85yWPvxBQMgL4B5AcOq8uJG
vlvEAONZMq0c6mmVjhN6A61l+fL8gkvAI37n4BvEOaxPfTiSqTAieU9Ojo4+WPOYwBJMkoLqTfNl
hoOWAHXkO2qcmTKtY1ICnvrOCGYEI1QNmMrlcoFMB+EOb8ZWg4AwssFlhnz5PEt/h2L5AtktPOUf
tbHwHJD9YvdcAFkMMNEqH+czKgx1ri7SKpmlZQVTfEL80NFr5x5cjxOq6Q0JyZ48+TfNNmVhRMVi
MnziwB8yzyHybborYYzR6KZKyqGTZhVAbcDPYZdYllQOOWqNQKnAZFnQPhJBoeksjyvnP5xPeZZA
abxwGYLeZF2RaRHPm33TRqe75u7i5SRtPqNy0RhgWdUboMJdL8Z5RhRSNFoa5ddJ2XgGoE8aj5iL
RA3Y8Lt5Arv8pFVBsoBIQ73r5UNgqakcyiAmwDvaEd1JMo2XsyqaxkRZIb70qMosP39Y4SdP4DlM
+MoFFAImsiyAPKpAiQIBvYEtDW9+hwHBTVrm07wAscDFh8jeQ1HChLJJCThKzS3no6RwVx6jXVXc
8A/8u8YB4UThtX4oO7520inJG9DHNM0A8d1rz0lmZWKAkRDKO+5P8WyZHCAR+c7JzYJ/mjlQeRpM
mpWALO6CxJhRXCbWqIgigiKZwRqskqjKXSqwp1o5KZa1Xk2nuqP3MQyPe4IhT6CNfFa603wG/CDE
UcjuvnE+094Cchi0tpilY5DyNFPcc/LqIimuUpjqmLbAz29O/kxyHjx34smvwAwBm0GwNJUCRlak
ImJ50ynKJUFyjWxzOgVOMkrozkO45mWARZ0QsDCrBINVVTIVhNfAOWj69IyeQSM8L7OaC3iLMpic
sAfdLaDmsoTl9wCwZT5bAc7o8vVmF76z2BYwJ8Ed4JBM2wCPRDUP4ixw+Siy2gyAdwJIeprGyttq
ctyH7/BD85t7nSIfBjSx6cxMEHfQ0KmWsC27QMPuYjvzqEqGVQj4ZnoAoXg2c2nI10gpNGyXK1xj
BWzPYCneKdDy5tAAb613krsD2BDGF+79g+jpqYgRx46BPwLxEiq74v17BBNh2/v3hAVmqwqcN5MJ
cMnqwqlyxkrot0xmgIOImzBAREoeeYCbFJICcdUozaY5EZ6kAdBOjmHThoYWW7NklcwcEI+xLKxG
DNVZsSmT5BJ3s8qZoczmzGFJ4P4GmMakDByW6pSg5Bx+OXLefnz/3lnFM1y8vCAliCgc2AJoDyDN
LBPCYl/x3xpHSqDPkDkBsnfArLKKcHPUJa5SmD0VyBdJ5opiBCQFStLUNEKrlZd6u1F/uEgRLlIR
Z+eJuzuAP69eTa4Z1Q5xNENnBLLNZVcheLuFBX9wXg31xMRhpsFhgOnEFU0tn7KEtNfT6jRAgLvQ
KvA9rIoMOkDhyn3ldY1hBiDAcl5jFPv5cjbRcpocRW+3CGAfoHIFVVmTDJYZiHyXrnh9+BwkIeqi
q3/sARH82a7zQ+iM8J+d3ZcE6RFD+qoDwlRZDfWrLaUhyBBVeocKL6ESNBuwVOOKuBynqQB4EYoF
8QLQYuLCjQRhglT7qmvwOG1c5p3uESbXIPuD3GSvgdXkzsvuefGiqMrNhbHQQxXZonHcs0RqmTpW
6C/C172dDs5aVUFiNXMdDFUzEn27AENAhsGibUAM1ZQ3O+es2v5BFjNznYpbaOjOuYiRlwA2EFeg
0r3TZNrbpBZfM/01m0MU4fmWzii5AVHnQaSFlAozqPEShg7sc2Z93ua4NZCejFrCLJ2nREMgCEyE
LX4cfSGGjazHqo+7UsKUsszS3+gZCncu2lECtJpcJjelS6jqeVL+pE2BiwNXhP+CX/M0c/mJ52w6
ritAFBWb1AsJENwfiQ1CeJKvSgFykpYk0bpFnlc+yrdLUGxW0DariL7cMZIJyUS+cxUXWTiL56NJ
7FwP+RkJPtGYtBv5bmhJULjqshFURZEN4FtDSHJWHXOnDXkBcuwIhIdlpXZk2vVVmxI00AvOwezd
egs9xedaEiI+JwuCREblaGs1MqI7Fdix2UuHzi1WuZMyFkmnZTRLM2C/Fsuq7U7WxBbYV3kzpwoe
bsPnoPVXKJSA7l1Gvy6zMSucEngkm3pcdARyqavLBzPe6nwBex2JVvg8BdU3AdY78Jz/7Qyun8NW
ZXbJGgoOWxIyNmLJisSNYzQtAnBgE2YpFcANYuhVPLuUiAJiwyy/wgmVIY0WECYj1VghByA64orL
WO5ZYLLRxRIxsVclNpI0r9/gSE6HZzjICQ1w4rA4XaoFVauB9baBj6I4Qs9Zh1DPjRCq8JuLTgKY
DEq+spJzK/4XkMLNeJYEJHWK8qaskrmzAiwEURzlI1SkcM3uDBOtC3Z1VOiZNHEbmBgNMKs9RvYW
lMvpNL3Ww4O2ySip56exsDnlhTVXOdUhr7Xa9RY1yZO3f0n9tiAj8aUkA4pLLfhAm2qZF0MSrr1g
DDNAYdL1UDllG8ZBdp4qQkeiiSJUDqPIBdqdAhKRlI9Xkl2R15ABy3cYTr6TAEdVPX0bS3azZBOe
raThH7YZqCblDcvEYbOneh3dK92prukG+0dO3TWueiOguE9I5pdltwWq8rDDWG+D+SVyHNZ/yhBJ
EHZj4HpRfkl3Xr1NUEuT65pkSo/l/OGF/PVEA7iGZVjYgg+zYTVBYklJZdifMU55pj1oXa4VSPQl
7Q++U8XSIQB4JXcFZQ1prglI9J8REaA20A1MmkRyqAeaQHkB3ZE3IonnZPhARQU2pEuf9Wc0aGZo
I0VNenyRgpCaZ3IJZtSd1hg0bOpktmfDEUUSUxipmeQEU2I4eDm5i25hendCF4Rx0aLqRdx2se6m
CKrrCiVJnEx3gbKawMugmi+EbTEZYzlNhUg9cF+zZdhY6XkWUlRxgZ2RgWeeA8nmWTrGaeKTCY+E
uPGeAhNJpPLRLC6rGjaReoSds3Z0JbUjYOPEHhuPeTp1rgZFg6sC7T2u2D/6+PHNp3eO+3++HH3S
K067OiCZ2ESvVDBZzhelS8iUZCX6uUgk5z3E2xS/ZL9kwgvYLusK8rgJD2aIPU1ny/KiyTyLHCnB
eLGCzzRs6gKGnGah9e7dwU+fvn744PNcQr7gHTQf4rw7ZWlnDCiK+DadxedlqDZjy3Mm9o8P3pwc
RJ+Oop8PP707+pn2YmO8CUNjuhnUJ9ASGmhlLsj9AK0HC9hpkfOXDaGptgyzeFHSUjdRY4twpk/5
6OIHKHO4krqJDlXjrxXN9yhpBCgL67oar2Eqbjm6Qm+TBATNC9y2ZmkDkktfxWmlphA+668hRSML
P0640sH1An1DsrnLdEa8xLTd32S/QgbgVlzSBusWUeXrXsUS/yThyhprAdD7Ev+I3g1hK2tIMV1f
Df8KaW2Yx9fuAAWKhsll6/ng+5dIp1WczsJC6sCeVryZkH1RJIsZuof6IYh/kV8mSNUA8XMQY0AH
glbXVyFsHtf0C7OFo1cJmxA+KobA30GgB3xydwYDH/7/Fmpuq8XxhsFgevfUcWFnGA+Dnend9q16
R7elt2b0TWmbnDtdBYlQy1mSLNxgp8ESZCNvQaLSjqJu01MHg3g4ztK+XxdSYa0Y7K1K3zhvURNy
5sk8L26cJTCyZJVkjFPzOLthB2K5Jz2aznQ5mznMWVFsxT0ct5q+zafHNMeIBDJugrOp30HLFSj3
oUS2nQH9rcE5QNYiXViTalEM2jPi8wDtBTg+V0jTehv6vHVENAAkBxwC3bm0d6XZeagGwIAJe3C/
bjuvQadNqj2Ueh9xvnzx4hlRpz3qR9JoY73i/hFNlUgwpe384N8PT4DesI+7PcXEwtvunWoY7AKF
gQyw6bji5PDjwdHXE7ijhVE7h7JkoLHD+MZlKbMDqWIoVHw5eQcNOS7rA2hBkJyF+JU3xA4t2DQF
EAsmBihT2JBmM9hzEODLjPSwOYdQtOV5e2RdErcqJ7Ut7Ny3V8tX2O5rOBgpnWbFcjp5y1BKBzQO
RZkvi3EStZBY6XTIH1HEP7XVJV9srZSfG65byrEdGY+2LyhAaJEu0GO1VV7kVxFrxPqWxXp0jG/l
GFaD0p/wSVdEv8KZGqSv9umd3YGleMiQKXtWv2HojDQ2zAE+TV1jzsyLLijDCKpASEG/JEJMgOXW
5fGQXe2uHpzSG3p09g4zzzgwTvlwnUdC4oLUtgPblU/35KYOZcTNHj1Dp3YoBg4VE9rFCa9qrY7y
64hMheHp2R7dkZ0vFKLZOY+vZVhQEU9tgtZN46IF5CLyTQdNl1FrR0GOhExQLzUBl5FW4avXYsNc
dmiBQLm4cHtM0Naegj4JaLPFTmxVJXDeUeiTkgUSAOoI0PYimQT94CPpEWMwQtJTyGflorDbtTO7
VAb1nHfEO9mdbXuzqaXbu1plSRIhvgtAiXCFJpLTM5K7T+sG+RWsZUlWJbLAydIk6nB9CmehpREe
qBgUXCG0JUgWAo16kZcpGxhv7zx+ChoM2amjRTpGZaXec7x8ZNcUviHOWmRhxXsQ8lhhHiG6Plal
5+MVOvS6K4ewZtLIPd24rfWOmhWwlj8K785Rb67SSXUhH16rhxdJen5RNYvGq/OIYlkikO5UQ9NF
uWHmveoYFU3hkaMqKazP7ufPv+uX44s4y4A5yTfjC2sALbhM55WFQIrpwrIi/tzeMcvQMTMhFLdL
qsE19vZJKCM/dHEl8ZLuPQFkkAXK1msbWJsw3DMuf21c5xPCm2tbNiccvX49aCOMiasJJ6QztapN
Xg9kDATKO5OS9GzoQ4ebtHgJibV/CJ0BwgjbWpWd4jRoqRgFEtHW58K/Xp0rtyOqarwBXWcCnd4C
Z62ZJg3aFRhVKZR92byEEdErJ67yuRVohqXQ5iEZdGMktcjNjpGgm8oub8WAttUAxWDR2RiPK5w4
DetT7ixUrCMHMktbHY+wQ6HoZq0YG0R7c+jIPbkNfXuwKpqV/OY8Fr3byE1cR9TePxtDqBZKnuJ2
pBv1xXtUVogXODqy8AptXpfpYpFMxBlhsPfoKZMrgYkfQwQpdlfctaf/jSMDfzHkOnFAgioqkLiz
SX5lTKZ6ZKhLpVmVFKCA4T28Lcqgo1EZLExDQWG/pKpJVqVFQpEYKALDRsrryhGUkzxhgmO1ADbZ
dssI4DqN1wHK4Gp7lyVYYL+QMOlWZyZhnRN0Fsqn0zKpylA6JtC8dDoIBhj3jlqQO0G8GXjbu1s7
XvPh1jPvrGMx8Q9nxE2T04s76bePrJMTO8s2zRFy3ePKueXO2MawxsQwnk/CU9vZIbYugDqjEe4i
JLGD4IyGT9GU5PF5TPHwW0r/QawEKX6480BJv2QZnofqwZPUEurhFmvsYsl5jBH2g+FP9k38R7yD
LTZCNCCKKEtAeYwbxjfxCBYzosjbBGPNI/ZcSWWC6mKsMRAr/hZtBFN/xRhG5YPoWeWh1nIAcKR1
aIKsqR59TXG0qx+F2hhVVh5vs/xqM+RrbwsozeaIePX9ZZJ4wza7YuVFoQXpeqhgCq9Xcm10VYwp
ajtRe52K1iWaVV4HjXc1pAMtnettfFJh1BNZ39mGBrLfkyIHGTitNu56ELSPj1Pvknmb8w69TfRw
cGrF8ywITdgpsj1PJ5NZso3BHVcUf2hsrSugNNzD9mo8U06LbNBIvipiw/7rNs3g37+SBhsUt4bQ
MNJ9nC9uHkg464mGNy8YrPb11Zl0Nz7IWj4sTI2A+kzkjyYU+zzMY6ilg1LkWOmhmtYsh/HWJ4pz
8Rr0VB8MhdFxOFgSF7Mbhw494HAS1MykMKUA+l8nJHMu6L9DSPtGDlAQwAns2SQimUGXuNUJ5W8c
VoxJ3ri6yIHT0HkSpk1QR8t0hCfMCrK8aHp0SDFk7y+eZyMLM0uBeQELMx4vi7o0gm6+/w8o8Z+0
5QHFom0FbeywQWmaJd8nES2v2wNp1mxppKrrkyCGcFv2kPsEQRpalzRIEm64lsxqY2jpdNRAgwrF
O7lnJQqBQHcs0/MsnabAHyqgRKqWFICXMWKtPBakNws+GVHB1lKCyHjjTNLpNCmaDh/LgNe5uwpr
+2Ral6TUpTi19M7JYxRPUjqZkTFnkLzMHlsXK2m7IGrFmizlgawE5i1D0iXFgpwr4/7YAzRHCEmg
bJMhRZmWTH/SxrbfMJc337vSx+ZbB0rs6HhPRlv2wtGyrlqRmDxbzdRMJAyfI9LHDNkwjURG0XL6
edmMSOpRDiQO2QE9baNy7fBS2D7OuNdeGPVgE6NADzOoOptty6h/IIGLq1k+vlSBQ7jdxhUe+K1q
Byj5gHJgttHmsM107x10x7HN+4b9RQ4Xo4Rn1cWNtU2QFwoxqcTtQh7fk6cPqgpKlF2jZj9ISKGF
2FPdTl0ks5BLtE8UEXlyRB0X8fkxbcDUnqyJhjUrYhGYSGiH8WwLfXRMbEMv8hDMtou/se6miCKx
iUHUAf7z3PWCi+T6dPjqDA1w0Nza4DEOn7Gcte+gBgZMIFMDJqgOLu3plYfhJDDRUsJGnkxXKBCz
DLCVZ8Az6cioZV/4xvlSFem4MifZp2lRVgR1uKElkgcst9BpwVYUOi1JzQEKkf3etIi7R2poiGxf
2XKeoL3UNbjm7zQcsWR6hMaxgsueIXK7dbhrH6Cn83HAcCokjJDYb9M7semKCHsh+Yu6U67FVhN8
WDnE9dp2ub1NPj3eLqtPLYW3gouKIV/R3SjnLCi8Ut96KD9UF2IoSLSfz6GNCBUywbGRQh6mQdMs
lTH7qSrBu4IYDujQboLF7lpjIyOyPlWl9jX9pD2ZTtvGcYulgIZp0csdaJW3kijVBM0LhkWXomm0
L7lSKM2Js033VGyVbKszy3R65m3C8wmKbwhLXiLPb8AVb3loXls76o2sIZVpovxbUVtt4kl4e2a1
T+vrdhYWvQoKcloernUiTW7w8nndzdhvp5LFe9zUteERVpx1WYM1vbOMiowWPQ1ptkw6O/4GY+r5
mDuFcOpD7xgbcuPLAJIL+Ccv0nN0p7Meh5ZXMhS3LY/4BzjOgNZOYp4de4Wlg3fPRFryARAXqtF9
t76lBxcsF3hxDSWFWJO3M99yT+BTS1xluqKnUoh+oBkaa2BRZWPu1Y2xoOVPY7+C6Q9XyYw0JCFu
faieWnFiKWehRR29tb5xdJYIIHN0RMGPOCvNCiqQbFcFaJNSo0t1UoTuJW0M6LclAL+6gTFZmRcU
COz5SU5spVlYZxpr1VaeUhCgSefsoqnXYfD94Nu6s55KC9Ca5zHmakF9Q7t2XGYImyjFK+/N+vi6
TklPzZrxWG5NfNmTNexz6vbiNd/34uy9o+oX0dqsXWs85ZKyThCN7xm86MqQETg/YUaMG/IzjRBd
SJK7ycbBPRGCDQHP/mNtZj3Da5v6mkpHZ9P3cdGOlTS5O/Y6Au6srutnxNr8uKGjLEu0aYanY+Im
Yzo/Wdu0yfHJ3lqib2tbgzdcvT7LEQqt6Cjhl/Ypj/HQlW0p0kSnv8FSf1z3C4O4QTvVQL2QUgc/
9Np2hzrUcCQWF6jRAL+TAtNZJy1wEeZqa4iBi1lDNhAyGnFjOdu640PJQ+pZpUzrgiFGCZ96INaD
JaS5AaPm5yavjVR96Ig2js1oow0dNMYjWRHrRKwfGNE5dL2HK6aWytxwNcuY2pYy3KUHd+mOpmVz
0kqZJGqZiu46oa9SBP3rFbxvQLcez5bSwqmZHIkalINHGjz4eD0dCCNle5WnmIVmNkuxlKVU/Ys1
xhwwMzx1oc/58jpS6a7wclr3I8zzFZ2CgN+b07isyP0izjxf1700mbrsumd1BmQj65C6V1oGRsvM
VvF5El3svqyPY4hNz9LRNb/YQrs15YbCkZDHo0Br6e6AXqbX0XSOj2+Wq+e7gwUVGMaYFynGYW2N
6Gbn+93LdTOzIj6BeUkNDSMxKdyHvMSLpou4/yxSW0dCDO/Qi7rVny4FEwNWG9b342RLhSHjVsLq
EDCSYrnQfo7A2cdjLQlr5VlyJcV6eUrwv2Fm/2fY2qd6bc6TDOC9iSeX42IiJ4VFoLeIDY5wl4Jm
UCRoUrUs9VLBW2+rh7tICbf4WD0bX8SLKilK9azHpn+2SXiBOidRe5Ql55LlYNV5fJlE6EetaaN1
lXOdZeCfof7vPU7f79SGQROOmkqw9kPIwfd5IR6pHf/jNON/iFb8AGW4V2NlLvwYXfV/sp7apWJJ
pZS7ej1Q95Ye+3rQ42N/tIKKXqT1PqUGLFi86FEJuMXsPCkabbYaGT+qTdKLqaWwAYkfGhGzClhW
0OwPjSDadbaCdapufdCtGMv6FFuvm+NUjeOkrBuEnb41036QTcIyAWjdfl2+k3+i9QCztOCw2+xg
MyR3RadPUdrVdaRsf9MIpt7GPzAU17btuJx6zDgvvd7urGXo6/J9cgU9rvXRqb9H69r369kovIAo
JsUSlKGXGeaUw/h9B/Z+cgrI/JzN4+DOj5h8ldxDxquBIRgpTMja33rs9v9Axb5Lqe/n5X1Kvr1u
jd1uuJ4/7vUSRBvX/wmmhCLOLkF4MclPn9VyqO7WM6Pu1B0Q6+0Q2DSNpWmQ8AfeQ80QUPRBNoh6
D7VBe//zjBIypY8Js5Iav9zxB6iBcNYMfgyAmZGiWgblAmaI5ypL21h56ZfJwl+FswyVz4qOkLgi
FB1e7MWwLf3Ay0tgtNR9I9KXTtvIceFKS0kkzSp3pU5pep2cw87kWDtcS5EQ2B8dmQNOGC3LRq9Z
qBNctuI5Wntc9jrE/FcAMRwgni0mRMq21TnTJ4w3FCogx19ixAAdX6sJDGge8EHBUrIBS30qveQ7
xcVJBCvSkl226P1ewl2Vjn0OTyvyfIqpq2xLauB8hS2sJH9sUhhrU5XPgFECa2Reh5kIYBDqkDCJ
yqDw6TPDtZyYtECqPs0+2H3h43np3WDgYzvfBoPBC89jiw7lOqSdlIpyyRem5E49dxU+3YLOX+su
ZLrPWhBMadI3xdmNe81oqk6racFUZUDeNEmEOZOpEmetdigtFou2dYT3Toc7rwaDM0k/eBAjHfNZ
XjqeVoGu3zzUq3KRzhd83A+d3hGfqXOt83WYJmRO3ii48LFYbrjWpvohi8mzpvI0HY2Ja/L+D4Qt
09GwbbBE9SqWAyryK1DUORW7WzCkCsnRsSxzE3uKlrkJWw/4oKaVrONWyCKkhMaslwNpYVd3HVk8
fEymklXhrlx3ymJbUtpal09aBlGksx1H/DqKPA3Q5ojG5YqgKOnlI/Chc7RblAs603CRJHhoppgv
ZzHM9FeZjW10AxSTwBqgDWQB2ytwJzyvq4puzdLLxEEQcMQCyFfxIgdKyhcXkmoQ8mU8TXRCXElK
KUgHwHvR8LnyXZyYj/DGQzqr0ILcqivHSW9D0DVncVphki9igQHZoPgoOjJeX2xSFKAv/k14BrM3
xMbmqhm9xA84XgaQSuZyEU1M3irTc4HMCYkhFK1D3Vchgv8dTO9nxMHCnfq0YpTiKuTFA7y9YuTm
tH5u3WQGiEIYCPgyVAXhxr29HEroUrFLfyWLBVBgDoR5p3FC00QHbqjEt6iJlCE2upy7hRb0L1s0
ILvDJ5yHnsUP4gbhqfjp8N3BkXN8sH8Em/1fHeQsPx6eOGJTfq3AF19YuJwnoM47ccFJV+cAVcrt
TjHFyJ8ngYqGI/G8dCY5lTxfxsD3qiQxyVBNyJVNeURu6wjMRxvP6Tv9eQmY+Twubs6k0EAzwrxH
p1Nxy1M9vTy7cwDyd4A9t6s7YUOeIaiATwqTyQlnA9BgB/WgjBanOJpQfPvdwC/IAu/rbkmQUmvi
qx/eHbDk28I+Be3f8TlneKGtRVDCyEN3Dr1jXyO9UiGi/EYKFfCCf92hkfUnzk4OD0mrwW7fcHJy
eEQqDhWTSW0xZhKe0y94XpDVwzbV1j5iIKdWE8n8xr2aqLTp8k1dPrxjY7D6/IDOOFIvacEBy+9b
CcZvLcQpLOG9iwdR5Q+Uavx2w3c2eFcs2OR0J868e3cJTH7li18yuaESHlCmhW4Go/KVU6ZtGbTj
qqA0+yA/JUtSAViUA7sni5IqI5R8o1qzkjCzP0i9uDfHNSXcM1khYWffxl6bwu6ilmKynTpSfWEC
Bj9eVnR60k4kubirZR/gRAyUQo+eIi4AF7oneTYNTBI5fmgmBAgl2SotAAVIZ/lwtP/mw5vPn9+9
OXkjdIJMKsvJ07WRl3qiF942E4rEwhv5SRuxLSg3OlwVzLeNM0zOIEMk4QwKVopO6kjDlWHm+bTc
lIy6lhibmmQ00V7EyOAx+RiVxFNDHT9eVrlkjZSDFTjjsB8tVFZQ9YbsmQ1M0fD+Q8OnaN6o6LIn
FmrgQEza0TMpsByhIQPjVbd0Bnif7/U5bds44Zwk+I2ceIYS/zXO56ZTH4jZSWy2ExZaFl1e0AUs
YHhatDg5SfBU7g+hqkEyCLch58w4F4YL+atdop5NAks28kuQ1VC5fsnte/SjsL6MY38Fx/7gzZ2s
aVkbz7RsNkml8FRY8tlvoT0y/bjltIhD+3MJgLkL/OHCyGH/A43g+zNfPP3r1tP51tOJ8/TPW08/
bj390vDGjbrb+O0xbYCsUMVhPCpdN94aeUGVV/Eskt9lcC0luK0At1Vq09jCcoDMcVRbvzWfdOrX
OnMVN8VffBBpNm1zLZeK+PbujFRtV/HtZehP88ulDHbKM72ItWT9UQvtoa5GJK6UNWayCWellSmL
C53EmIIIpdZdC4/wp1OgRV+m8+zKMlpPe4xhiZFOOuPbGUhNyINhRiYyQrIlw9Ak4dl7Ho5dIi38
6tum9qSjiUvKlK7rtjQ71zG5/cueDUuKs4t1KY+t7Mq0PRJZygGF+KajZbF/keclWlOUZ1nzPyvS
hb4OZplszVcyZNfS4SyzE4X2xzpwEVUCbV6RmoAhr1yCVk+v4wMzBKXWXmTvIGp1ccNrBjB3L0nL
Ztastk6osCKp5Rfl1CF9WlgFKYbyA7PMSoku5ErbbvvjMTC5KfEzAVCMnv716fzpJHr656cfkYdt
iv7gE9m0HIgifsZ7TE6Eek14K0DGYLOCVqxI3U0mYkgD8AUiloyAR8rwhfS10iOVIBWj5SXBi6Gh
fUG++SH+S+m7UBpPMhTHJliMWIIWaIY6kNyKvNc/fVEnajGs32Mt5iumhxq3Ud8zGargCfXNlqHO
uYW8Gb3xMAo8n4y+e5ma/SbCPNp4tEUMT89YV00osXJ4QBe3TiG+Mg9Z3M2vkQLHoCirjm8DE1YP
45+IpNtET/RBj6xvuNR2VrINhfWs8mZNJINWvFWmO3dKMiydds34TOfJ9XyedC2sxlBVvQVM2UH5
hWg8aJ+434BWs1mklHOsfhCFc183z6B0jIqSExKMTbCLm27t+GZE5uBow8xN2ziMK5Tt6ogBUqiJ
ieE/j/WqFR1pzvy2K4tjAcQXjBkymfRGlO+xkD4PhJhaFbjVc+VXwudnbZdYz2cAtENZe2bN5xJb
01gUaV6ErGxY0qzb2l85m5Zn5NuwLt8a+5COP5SKSZfzjbrtPkjZEQkqDqTHkQ4z6COQ/EFGzIRM
zZlgUbGpmmj5pJqwrq96B9jbaPcQpHsMdWibf0P8JL9j2a9k2LJ/Z8hn43uUd/WYKNJgSHRUVrxN
ede98rXK6nzZuE7QcswtkibgPpKsZVuwGykzES8rg7uDHqdl2KvmkuBrtpf6btNx6gx5hhywjAzu
DArGJjtCih4W+36PC/xhPMDqTp/f7Ti0+9ABPDgam31UrNhgpk/6JEV7ZA8nqPXL/bj9hrcuFgDO
QqGMwrUvyFinoZvF9QdB7fI6b7A8T9CoJD8tuiefc5ymCj+wF04lOW0MVgVkQB0S1VRDMo+23n4V
rT4cIDo1abuA+mSN/B4iCxMsGQ5rpo+WFrVnG9rcRd3Sx1KNsm142yKqWcG07XI8SymiUXYmP3ej
v5EcHKygutK95LeV03MAn/ElVfnC/Tbi2A1Miy5zosN+ADXFL9m+Fczi6C+bDp0yXvFZAIKeM0qA
oSWUiCcQPmXFtwV76jTgiyvvvhz+6fDTiY8j8PR4CLcvQWPCuLi6iwufwt6o8X4oBzkVp7dQ+HRw
drdNP3bO7s4c+rV7dtceDKHkzDQoics051BluTtQ4DPe1uicMhJtbeiXSNenw93dwUM61L5LBeUv
/GAocNKt6jVhtgsJQ2VxQFRgLwf9khouOX9q+KnLeVzQSMN0yyYK+YaUErLt4X2GTF9ybnrAcn7U
sFxYxgkqpW+1mYIeKw3HKK+y0+5dht/27Txq9X7JbonwN4izbJyRa8Mm/Dv5fSF4LKEJq7hhnAgb
HdbwnWcDky/ZfJeAyHSXzg5kN9qZZM6RPM6gWMOwP1hBhh3uQv5swzr2quBxcHx8dDx0bhPETJh4
WN6UASdBN0xoRzKU82WNoUieUV1SmipsuLqU8TtoIZGPVanq0ifQgn4wy8994L9lCeLlKL+Wfl/M
HRhWl8HJJbIYvg+qtJqBIiN6Pl5/KzXxO2GqnCf5HM/1u2Jn9+Xg+tXuwHo5x6Mzvyfuq+cD/4XK
oibfjfFbSYC92TQ9XxaJO/CvKA1ruGPqF/mVKbBrCjCsV2TAoK/XB3/Bf11vr5fv7tH3jzFkfrQs
bwR/Q8s39I/OSbmiYnh754vxLMcoP1nyTnFFpF1t1wkuYPKucoyU/EHW7jeN/aTRgqctfau4wGXB
FArZ+U9xgeHES0lupJ4YFsI2v3UVermO7ImcQR4KJNPpunYMZ6GodqFtNrLSW0CQJM4atTQrQzkp
6y3bxdCMTS6axSOAGKybzA0q/kK2OGRjQufqG6qEdfKxTKU5tPN/oc0ETXdD8Q7DQOnRne6nZ/rW
EE7r7JMgwWM6U/BAntE3TbOJINcEprm6pxgWWbMmJh2GtSTLbF0VldwDrfC2IdSzmwARIAT2EbxH
/7jLhOgv4gn5bHd2MQgpXwTnRQoqJ7CQgc+EDD/Q93R5E4rkSshSTRrfaZAw9vMBgetCaZ8+O9AT
XwH8Ms+qEPfn8zxxvh4Kf+c7X4zy2UR4Xudw+EcJYl74XI/tSuBcbkJgN6+8/kFImzdvTiqEAxMx
n2PYBto/KEsg2yZIewBAsv90JlOccGxHIKzB7Tx+cPzVLrSTkyTWKYWxZRxFmNCw/CAuL7Wt3CXG
DtNSmXOkMZ2PH+JqIdpIptApJ9H3MNs9YNgQPkHvbKsTmdsKaz6gB8zL94gpaKdBfQ7MEHtky+lj
Z9BOMDSPgfLlR03kEVyVWUhPkui2cwjL7HEjWLZiBVQnROhWHxj6+1DYoTdFRh5t6w9Dm489qy6m
tWmgTlRXvHH/QNFrUdeU5WzJ7qZQk4MChTeUGxbVa2xJC08FasGk8xm6Akx0EbAgYsIglBe+av4U
RALbOwU6OeOXr/r1fPeZL45qiOLzEMhZgAWe++o72fIwrpuT6AYqDzCdKRWdoq/SfeF3BG8In5YC
fQVY5qUvPpqz2YpD200yepAnQXhn1tdB22yIpmzxDwRDi9sy07hGprEz8JiBWB+1AuGnuCGGfoC/
dOMwhpTi+uEH7c/wsrOnHZuvq+b39DIp8yM1YLodUZdvl1WVZxZffYtRfsxXRR1TlpmQMJFuNlVU
rpo896f8sJchVh0q1kiOic7h7zJ0XnQMecTDfcBQG72rbiVW1/veVT13QUl2ScepzSaLWvceH3LW
zXx3z16hF0N+zHvM09hHg+SI54INysmo0+jlcsQALVG/lRjAchyOdhTQd6DxuHsoZsm0snDrhdcx
n/GouYdanZKbAEWlofBaDVteVxp3Ph/loJ2Y+np4UjrzSZCRgcKWWBbwc4wcYglfoOSPp4OET197
CEHx2KOeembXhRvGibIesG/QfgqUbs5T6/xlFoRZ+l0H4Z2uQYwtdNntxJddgzCvHoowlnTRM7dd
NTkQVPEztizVSEGn4bCo4ZGUf+9Dpd11qHTPmE4KPIweF6Ob9u5ccmI6lWLCGpoSubtH9iDENpyB
FRAZtKvzHCHGBSpPv3xZS9QfOFb+37KdXx8KkGLCEasl6reYOw9XvCZFfn+vFCnVDAp0L/uFeXdn
18fVQHTYU8U7pVVbsmcjIlvYOxQNcQyzu3H+/rf/lHKrkTYpeQ99ozQm7YtSMXKqg86WZF8j1Gjg
/WdpbIR7Vw5Wp/TSH4AU5KEu7CUe5YBEczK4zEJxrajgla8SzQD40GJwL5gGCCYq3MHtDZCykhUg
LrnWzMFFalaOQUNFGqMoJHcaDgNYYp4ANKtYB/jhJ3/dR8UyCHl+X5ktE2azJ/BjlSZXLvWs8CfE
Tnz8LlcoLthsgon8SVpkCHMId6KS01JUeHLjk1zJXJYFMjVOS38S/u7zAeb/0GPXAemow72gVzyb
L3Bx3I/pWxCTXtELa376HJRbwuvv6bWaM9urKLECtPniBacbkXA4lj92d2kYBBZojvAOhvAMRmeL
YQChQALBpTkizdNEUanFtww1eskbDP2L55r49jvEhSIBKTCEMizeSLjwmphFWatHK0Ri8e3LGPjT
DJGf1y4vUoy6xDAZ4tBGSKGGb3CZsXJHFztWF9jB9doOgIelv2MkarOLa9nF9b08QwNOYflNSZ2p
5m5QIfCv6w+v8aEFqio+j0wLZM9FP8d5gfFoofhmd/Dd7rNYd9Yobiy/tUrPX74cfb/TV0k7omt1
4t2Xr3Z669gu61q10e5uvNs7vppzu7sic0PiZvdYaLiQWZZnvcuitzeuUpe85GmFqyKGPS07B9Te
GbwYSFkuzoC/F7Td3NcO8/j729EWD1SJI2matU+cLmhIyak229ZOGlP0vYqv7o/sbR4YGOIt7UsU
YNdQZ0l9RzP9YhZXeDYMKk3iAqCO2a6an5U+FXiBLeas2Qoq6B3FryfnW+0qnTnfjAk/QFbNByHF
AefQsX3W5EvEjyyyYORGzU8hppOSKZhZPAG5CUgoM2xAslDQV3byM7IfQ8nTwZm312yhaNZnf0MO
OLACRGG8pbNh7HYQ7/HMPuNKSQKE2KxFkdMRACxvfA6vXgyuX6DLwSw3dYIRQFeEcIBY6FFEHGV8
YzEA0PRC+OwEVqf4qyAFlltUrtgJBrWTVvrA5PrzjNiEIWmpjUzSkmP+LFY2SjEN/A/v8iW82dp5
LXxrvaxFTKoIvRUu/mPnZ+NlIEfGWYiXWnDamE9rsUA7dMZrxoRrhfXlF9OM6kQeNozDIlM3a+QZ
fiNuJmpfnM8XoyprdyCL1pu3QLFHJH5f1Saxt5qxXOdAvq6KH2Nvp32MWqJlDXAt9MY465pjJDDn
LPEqNoQJs5aGrL5yPT4X8rRMUmlcW1tbH8S3SQrDLmUeo1osgwrf7uYRhxllAZJGMsuEShXJhmnk
NfIOkI2gK1U6n8zvjLG2GJcds7OWe0nLm/munWJk7RR+dsB9bU3tRW+lWeM6p03GdZqemTMFKWXj
a/BDOn/L37asVz1rbiYyTz/11JonffdUiqCObt4sAtpi0dCE2f9YYkWoNzMjljIzQG2u/NkYqXIz
Ku2RXkXYT0GQl/b5TdtmYh/iDJWFRXoD9zjaPdRNhdLN1Q91060sqtpAzqqroRKO5k9/mWmFnPuU
RtE6PSgiYANr9zt7SApKOqWQtRRxeXmTlBksxT7ym2LuaPUArVQ+rkPWY+EInE9sbzD2XL2Q6zMx
tFwEwS8Za0bsVFpm0qUE2jdIb2wixmNLlw7o9GP6PgmG+aQFep32ZQKNPwqvxbpM0Ajao6RFT8KW
jU98Y0VogB6YL0t94ITMaq39XdvWWmteO9/WQQkd5EjphVDngW0N4DKbADCRadFDPhPtfttRoi5K
tcY4nsHyuF5zd9S7RiiECgtQZffM1ir3frQZmK2IDRADfx5fp/PlnHR1FobJcwEaLMeR05eJ0Ef4
97/9X2PM4DKWTEIpGvLisp3ruTtXXlJikMFDzi4pnOd1rx9bUpZyfzXkUIkAdyEX7tFUqmLsTXSQ
omEdF7TMrGggpNtmCJCk58bRpSZqdQRSWsMRIG8k6BXBOXfndGlG09SqJzX515IDdQDICf2SIZkh
r4M/iZN5nrHkx8K/a0sT+cJtheHZi9sdiUdCK1amr1nIvY2sXrUAPXUep+Z4UBYtaTonMxlHLSh9
mEZJvoZey+rLLsNql5uj3ltte0LDdcPdwfAhWK3p/2V/31JO7B8Bw9Oea77wWwL0nhY4+0YgzeUk
Wvb3drQgZo8YV5o+baWzq28lsa7tmyNB0Tm0TvJsssXOneoAM1z6EjT8hYRlQWfifs1HeEJ4lSiM
8jmTGVT4Y1dOf9m5img6I7Tfk2hedyLLwCtMIFvkN24tYktlYXXFzx+jdwcfDk4Oop8PP707+hmA
iHM2IFjks5kNgRafu7pAURPH0R6uCjkNJaHjbpDlV3FadXyVpSOUs7UBQFv3KxwdbMry3JtI11Yx
mjPKKXQ0lw4GcY/1PUXtJZgFaYfLeuzTCrF2fYeZilt8eLd9SwXvHOc/HOeWE0GsH6hMHTy0uBVG
766to6JuO6dW8GSk981taeT+2hQemOPDzuCxvTN4/urFdy/pi6KC35rzwcNgF57ygZCe/JKsAgKj
xcwbZP/1H59vQybtOB3uvhictWFDeJVO5EGimhDdkj5sSVqdJJLxvN3nhSTSQvtS8sEWXLhVDk6+
+FV8DuDWEO357gcblnCw3JY0YGBy5Yw8kI9vsq0rpZOzsNhTKlKCg70HCXFP70anzqBpwjAtkqms
t3V62NiXBx82mGNaYcVhuDHWLwlBNvSBiI072pXrUcfbFJZMqLJhzgRu+AMrIFkHCVIeOVTtbuuZ
gzaOftxoRwPf0YESlaeFFOpG/fohlXBDhRZ3NdYQKutHMftQq8nuW0y9qV92LSHLVX1r2L9S4kAd
o0G2s9dntSTZFoUnKb918qj/6nyk3MiRwQf42cxhLRegrB9PMWHVzu7Ax+2qttU1XpmA5jjNZjlu
mzpceyDDtfGV2vIWcQF0iEGX9Ct4U5wv57CXfabnLgx8DGosZS/qi7VGpDWZm1ilzbZoyssx5gvX
SaGEZ/UZgCIZxbI7mY/Tzyg/u/ij8C+S2UJ1qYw95kS9czSHnvEbuyggocTxp6+Hwbr2t7bOl6nw
WbyCLRiV+ghGmKiujqyW1jZEedi3zFHtNW12BLOsazmnluXRcDWsRsKB9XPk8GdMz6Lqv9OZCmSO
FtIEp1rgV2et6WvFVenw4aH1vbDlZM2838xSTL4GTW5tIWPaIj2cq61tWRcGOe0iT8eUx0x2p792
rmKmZZT0mex0/8OhMmRi0o9ksYdLaR49oHtlaumfGUUKgQrLzHetNWZ9V+rAvmwXhRX6rkbry5Z2
ROX6satD/bLJH/HDRH2BoUv+9FU7MnRdF6hG2/30gwljX5YLnFB1lTejYOoZhPqCYqxMQutHleGY
OBh/3ZAwvSh92IPiX9Y3qRI66Ob0A/kjlOdLZPwKMi3ZFF2wsdJkLzHnoyhbh3VGSlsA6xH7oNHX
H9QMm6pFYGjKxK4PXdQVGcn49fmc5r7Td/oH6eaBJ4CwNXmjzxU+eQJDjCKUuaMIdugowi0nitAP
eYNZ9kA/4k3Ie/L/AFBLAwQUAAAACAAAAINdFkwBtmUQAAAFJQAACQAAAFJFQURNRS5tZKVaa3Pb
yLH9zl8xtVupWFoCtGxl65Z1b6poirIZi6Iiytrk7t4SQWBIYoXXYgakmPKPv6e7ZwDI2U3l4Q+0
SGJ6evpx+nQPv1UPaaJLdafjcq/ro7ovy+wptYPB6ekyjoqhStJoW5RGD1VUJKqW51QS5dFWJ2rP
qzdppo06pHZXNlblZZJujmmxVXanVVmn27SIMhOeng4Gv76bSo2KVFbGUTZUZaWLwJRNHWt1dZVX
eqs2dVlYpbH/pqzVD2mRlAejGqNr2VWlhdV13VRWi4p1gu3NUDVFraMkWmdaNMVHELAps4SWbpos
U+WmtwIaR1YVGmJI5LZO7VHFOx0/mVDNoGcRZ02Cs0aFmhbbLDU7ta2japdCddFiE8VkKxWXeQ6L
BVla6BffNLbMI5vG2LaK0lpF1uq8skYMnGgbwZp0jKqsLba9KZVp1iau08qmJTwSxXHZFJaPkmv4
RzVVVkYJWbHWvzRprZNwMPj2W/XnJo2flLFRbdUrZ7aTweAsVJfloeA1K/aId4jzx+Oi0JMMax+n
N2GcJyvyQM7uJLVMasv6+HujTk/vdKYjo83pqaoQEOoVdEq8bDYmxUa33PnV1lrDfxQjp6etLnV0
4MdPT0/CwRtSsoHngpg04dVeMsxDz4UIpH2qDyJZ26aC1QtTZvqdSjfkgQqGJuffHhGahcTK/RMZ
TiJrdHVV1eVak+ny1JBCQ5aWRU0Bv3eHMewd2CjdpNo4U4itcfL4CYc3aq0Rn+RtmDzLXAbkHLS0
IG7qWiOQKXARThQThbbkT20MqUCBB3llkR15kVMJQYGcSHQRY+tw8DZUk12JlESUOXuykdvIZlUR
oUjGCvkoH4ZqCV/FFgZ3YYH0htteJXoTNZk94VVia+Q+x4w8QmbmSEVia/4MxkDmSNZv0tpYXosj
Fi6oDcUxNsNhBCnCwXmIbOfVfD6Yuanx52aD3cY+JyD26PPiKwmkhzuBaUyVxmnZIN4JCPqKO1UN
P6kTHDCLLJ3+qmfPvCz3Q2UqHQOoYMWdjjK7O3ZAIJECleIdvYPlS2/X7hlEnBWYgWhoXh7gwKhe
H5WJch04X+DASZpAB0P6c4zCBC5E1OfC1oi0DhXIAuHgD6FawOUuzAzcY/q+xeqKDCFfOyztNnJ6
Ovz4pHX1AonFcUCIe3zYwVEbZEeXSwiBrcbGHm/PXo/OztTz9+eMSVGSp0VqbB1ZOn4Xw2Wdsxsl
mOF12qWq4J+I8MunjfFJ+TY8e/1dm5ocunQoShQH/+smzRJ5wucrPfaKUqTWAXsHjjhRWbp+fvP9
+Wg8niBIKjIADIkos5TKFSIBS3LD/qrhWgqwBqoMW38wyvSyTR2RYAimjdi0KdSqErW5njx664fV
UQXBtklXsOsf1QzPo3KaJ7LIBoBO8VLtjsaF+KvZaKFQscraUIU1gK0CusA8VAbWYkOYMgW0niBS
bVmRQ3VE+cBly6UhlKrqFJ616d8YDxD+8Ih2m1Pi0GlhtA38A/kQ2+oM10C9xkI9e2wzV0o6NEIh
KqhMSlmCjbmOcsUZQjfbkgCoV9NGu6hODlGtpfhcQVsy7mDwxf+tvqgfqCag4icljPsFXwVBoNwr
3nXQhA+9s3PURAR2xJqsIxhRzW/PsW3dsP9chb4QoawZqavZm2wtxkeSv4zyKtN+g0t+zCizKwnt
CPNGeZokmR4R2ThI4MthNSfZpkZqs6RbgL62XtKdphJBFQcnNp4YjaImSUuuD5RIniCxdhQRJOeS
0vMrfXLkS0uuOCNYDg6so9zhHR/ZZ0gbSk0tSUaPiK7MFXinKwEQt9eC2YSEA0I83WsJRDrmUJJN
6kfQAx5zzBHKT6OfgVm8j34GIaK4EmcuWcMgLqsWxr+osSM47DSSMv/0gG/z5tkjLRmll8hSLDtb
CskR92V7irSe+h9Dn/EvJJQdVW1Dl2OIqQggnNgi0h4HFNUfoozQkw7Vc4r5TXx1DhCYpSrVN714
Smwv4u/0RqP4xz3AlgInG86KfflEwQsZ8IQvC5Prmbiiq1BOzEXHRVyZl11IGw4t9fn+Kvgvdf+X
+6GaLB9YrT8tFzcXqtJ14NgpOPcWedOihk1zjTTIKfqcWCO4IaeYRNg6y7yZlsAl4UJRzHqDqCJl
uRSwGaI9WWsPAGQH+FL2ZTBYCjxjH/1sdcFbvKMIGar54gEv5/TyCS/jh9lQ/TB9P8frHO+vrvFy
v8S3b/iVX24/0MsUr28/3A7Vw+I93v/lCquXeFl8eAjVGFiBeGmBTbyIfIt9rXDID4sWjPsv6o+A
2sTbDRIGgx/INa6M0adfkcr24O8Gg9VqVZUHwOkO9htQtXj7WyXkN7/95vLdT3dtr/INnv6F4TII
2hz+F9b+e2s4p3uLVVCqb6byHNbphPsJ880/KfQnV0PCvDp/sUFR4m/hXf+CfpSygdBUAfp/75id
GIHu/9RaRLKCNnX/U9O0gr5e4ECCF/yDEEMEVhSPgwGoUR7Fi+XoOi2a5yE1Jp7fvF1xRHMacGMO
U9idYaKEWheqVRBsNhTuQZLWKya1VYk+l6CXWRQ4Xkx9os84QqU1mBgSHra0lBfMxFIAAuAHfC9U
02dQA66B79Rr9T8ovNzCo6Xbc0vM8HGhzvCVSOEaRMXvQr3Bh2XBdCenLqy3kMt/t/otiY4Fyoih
MukY+pBhTtUr7qYRbtuSixSPHbk+ZUDwblAQMly7dsqQHRIqI8RSOaC4rXPAi1otuSscljwbqg+f
Xy6XJxj/nfN1QWZLwm6C0q9KtbCdo6M/Ccr4Lo137BsbPQm8UxfySwNrp5GwSHZMtC9TR2A014+P
l5eAfv1kBPeI3/jK7AxJvO5ShkNgkV/UXEeFJzUvSd1q8WmFt2gahKd0rR16JZJIFtU5dKI6SjZz
xZUX394t3k8fRYTQQ/dtFRE7uBCG13KqQyReQpUjsg+JLGU5nt9eezGOBTp+5811wetYWjf8ERXG
k0/Te7d40hETT+xoyHQhfKvPP/3Wn5e308n9qiV4LV3zDBaeiAq0YVmqpZuUhkVT9lKelxvkFsqw
kBgm9Sz5883ddHw5fn89dfZFi3Pspl09GoL+CQWJavuahlZetfli8fA4ny2Xs5sPJIIYmrAt5kre
T0OUQDBgnFnCZkUN9Krj5Xl0JPG+vWbR0/nt/V9J5v/quoSjreP7q8nH6eTT49V4dj29FHuSdmS1
NqWY/5GT1SsdbkPyJcvm9qgpTMsdxM41mYxiG5TlxG0yvplMr90Os9500EUcjWCIhvhxgUV/Ygh1
Vg/Tu9nVjBbmmvgfPb3V4AvSexGSSOD9XeS6sCT82HEQdnFu0m0BsoZssx1RJFzwfJk4OtFvynN0
4Bfk28n07n48u/GKACPZ+C1/xHpvsYIAKm4N+dLVLOzrY0UdcgBK0ccb9jE+kezBEdW+pcQhibi/
g06Pd9M/f57dQdBQre6mV9O7KRR98alzLf5afprd3vKfZJS+U4DwcZ1CT4l0OA5HoRHJdK+LvhNa
1AWl2msZKVKj3g4zqLrQrAAYRGmp673gYzsYjIT3UWqska8vhyPLZm1Tm+mhahvMyNoo3pFPu4YL
yEo6yEREosiBNjM7Cw47eHwxSR0NFI0LHv+Kf/P55eXjx4/z+XL5+N9p8kf6TjkdQoulvbex2fff
/mzKgt8TUffrHNMaSRH/er7SWizHYziXpgARVMGyA1CtHcNyqvNgmzI4zhAZqqm4IpcHGlJxBNDS
ptjQtGenk178cYNgyNhd40WCwELg019gdSDosGsqJDdsTV6AO5HVlgaaao5ykhIg94oZ1Sw3KeLx
t40EemDp2o1WDOCXZ8DsS17hqIaAOBOWIadswcjcUfQWut5hkySSUVru57dmF9U8sGmQQTHN41AC
v1VzB28Ekg4BScRgMO4NBfs3EU7chuI0/Zt4h+yzQ1vUh9lXqxz/r044A4tStXcWYipUKf1MD9GW
J6E/QpQR2xFooqJPpby0rEohhQWHorm2O6pM4qy/cXEN54+NtJr/92pnbWXejUZb8I1mHSIfR7D5
7gD29zRyT50M+zOmyXffddHgxkhDN9b/p4eqQ8U0rZG7DZlZkPShG3pIl+Z7Nj9zDdUt02BSh4c3
TwUiNtiWZdL1yOj5epctnjTLaJh8YWtqn2nSCcp6KP301ivOU9yOxvLbtlntxeqQZlI8tu+F+kV3
UK8zw8jN4l5tG9gPcUJAtYQSse3MCIeRWonM1YcyVG8KOR5VUWWe0qriUNu0M9aF9OpYTPkNFVsn
ITBkfqcrbmsKenzSLxt095YdoqPx24A16qID2LbK04Nrwzyd5putad3sVOKbhp3EbGRST/jb0X2Y
pGh4wM3T+MV7dO4UrCmVcBoK4cMfPx7XNTAHSdaFZLk2wIufIZHD8mk92vFTATqdE5n1JA2NVnjo
SenPY8HuXk9I7KyvqBud7qP46C7djGCpH3e3V0AMOTEQhnBR52udMLeWct/kgRvEJB5VAQGlWv3u
ejEZX49vby/H9+Pf/fRr12w/AbaDs/BN+HrFIFxr4iCAu1TMxXX56/sf8c4GjAGFnavnIUXbxinN
x+sP1s/Ds9cy8fpR2rqwrLedXQ+HQ9h9Pmrvuka1XOuN5Mvg7dn52evRiSRwpBB9CCO1/DgO3vzh
e3dv2d6Tkc9//HAEGvvhpOeNRiYpL/ff4skw0fuRdJMjfsT4zbg5bDxndTsKkjnpTlX1+e6aL0BL
vniTmS1sTbkaiMJ0bSYuI6pQEjVT0TYisxF15XxlCPblnu9pvO1pEhY33BMQMFm5mD2iG86DA5yr
bsf3HxEUUbHV/iYWWED0y/mj1lu5L/F1wD3869eDcldEZZ/1oVFaggylVFnx/UxA360o3O3XDMBj
VtiNSf1EUa52Xnqr3ICaUnH1of/8/Xlr11/1+QWBD/eCYu72aTkSXWJ0JjU8JeyjBIB5YwXNm2ro
SqEbHDKyGZk5XHx9F+uYjbvvlgtIsh7g1OR0qyD9KFCJaUkulPE3rCOZhHqLQrqFeAFTCeem8DdC
UR9K3YcwhPcpCiMwH5vUZbPdtRZsMR92wuYgO3UKER1b6f2YomVS7GjwNfBit1+mN1YKvSDYpd7r
rKyInDLxROHZDdzARgU5qQ30N7Yd5asALtbE7oN9+yBxACOJ9gjRfHUKHBA6eUPjm7ROAuo3jv6c
7RU354arOjPuksWqsgn6FyIGPOkwdA2IDAGH0FQmxMviMwpancMSEc3BnUOYC05mZFOJS5EJ4Tye
YpM5+woCdG1ZGyKpYIwV0FvJSf23j7QnXQfLbxrcnbWD7aGiXno+VTLejVHmNd0oyeVPQvjag3/1
HtGOLKmiI4einMFRRejLy1vugk6H+Q0qzHx2334tic+NCxe33xuefYXO6MOW6UFMe1FMWNCO63uO
cjKMwwgcDH0tVXN3FnPhPlujqjPx8TCH4km4RDry715Ep+6HHnC0MY3jzxUxa4dtIuKgM+rdCLE0
erwF+sTZ+8/3s5sPIf9yhNrcaKPhl63rapAY9OMOwVjutqQS237Jlq5D2LmWiwqq9MLJ4WfSiO+w
oaspN5YuHqUJLGn4gT7OBKn8fKbNMz/Kw2M9Djb4f1BLAwQUAAAACAAAAINdWNf5l4QCAABEBAAA
BwAAAExJQ0VOU0VdUkuP2jAQvvtXjDjtStG22kMPvZnELFbzQI5ZyjEkhrgNMbJNEf++M4Hd7VZC
ijyP7zUUUkNuWzMGw1jqTldvD32Eh/YRnr8+f4NX2xkHyrTuj/FX0M4Nv22E1o3R2905Oh8YWxl/
tCFYN4IN0Btvdlc4+GaMpktg740Bt4e2b/zBJBAdNOMVTsYHXHC72NjRjgdoEPV0ZTgZe4QJbh8v
jTc43EETgmttg3jQufZ8NGNsIvHt7WACPMTewKy+b8weJ5LONAOzI1DvrQUXG3t3juBNQAMtYSRg
x3Y4d6ThrT3Yo70z0PoUSmAIeg7ogHQmcHSd3dPXTLZO591gQ59AZ8MtGywGKk7pJuTji/MQzDAw
RLCoe/L6oW6aIeknCjTeIwpUufTu+NmJDWx/9iNSmmmncxjZxPjLtJEqNL53w+AuZA1P1llyFL4z
prHV7PCmk5fbzUcXUepNAh3g9HHVeyv0zTDAztwDQ16Mt/nHjif6EPHwthng5PzE97/NJ+RfCqir
hd5wJUDWsFLVq8xEBjNe43uWwEbqZbXWgBOKl3oL1QJ4uYUfsswSED9XStQ1VIrJYpVLgTVZpvk6
k+ULzHGvrPCPLQupEVRXQIR3KClqAiuESpf45HOZS71N2ELqkjAXlQIOK660TNc5V7Baq1VVC6TP
ELaU5UIhiyhEqZ+QFWsgXvEB9ZLnOVExvkb1ivRBWq22Sr4sNSyrPBNYnAtUxue5uFGhqTTnskgg
4wV/EdNWhSiK0dhNHWyWgkrEx/GXalmVZCOtSq3wmaBLpd9XN7IWCXAlawpkoaoiYRQnblQTCO6V
4oZCUcOni+AIvde1eAeETPAcsWpaJotvw0/sL1BLAQIUAxQAAAAIAAAAg13X/yz8pDYAALCyAAAR
AAAAAAAAAAAAAACkAQAAAAB2aWRlb19yZWNvdmVyeS5weVBLAQIUAxQAAAAIAAAAg10WTAG2ZRAA
AAUlAAAJAAAAAAAAAAAAAACkAdM2AABSRUFETUUubWRQSwECFAMUAAAACAAAAINdWNf5l4QCAABE
BAAABwAAAAAAAAAAAAAApAFfRwAATElDRU5TRVBLBQYAAAAAAwADAKsAAAAISgAAAAA=
'@
    $zipPath = Join-Path $work 'app.zip'
    [IO.File]::WriteAllBytes($zipPath, [Convert]::FromBase64String($payload))
    Check-Hash $zipPath '7d84882274fd9dd9430a4faeb7219af0dfb1b4319ea93cc45b9233f2959c0302'
    Expand-Archive -LiteralPath $zipPath -DestinationPath $appDir -Force
    $python = Find-Python
    $ffDir = Find-FFmpeg
    if (-not $python -or -not $ffDir) {
        if (-not [Environment]::Is64BitOperatingSystem -or ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') -or ($env:PROCESSOR_ARCHITEW6432 -eq 'ARM64')) {
            throw 'Automatic dependency installation targets Windows 10/11 x64. On other architectures, install matching Python/Tk and FFmpeg first.'
        }
        Say 'Missing dependencies will be fetched from their official distribution sites. No media is uploaded.'
        Say 'The current-user Python installer may change Python registration; no machine-wide PATH changes are requested.'
        $answer = Read-Host 'Download and install missing dependencies? [y/N]'
        if ($answer -notmatch '^(?i:y|yes)$') { throw 'Dependency installation declined. Install Python/Tk and FFmpeg manually, then retry.' }
        # Use TLS 1.2 or a newer default already supported by Windows PowerShell.
        [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    }
    if (-not $python) {
        Say 'Python with Tk not found. Installing Python 3.14.10 for this user.'
        $installer = Join-Path $work 'python-3.14.10-amd64.exe'
        Fetch 'https://www.python.org/ftp/python/3.14.10/python-3.14.10-amd64.exe' $installer
        Check-Hash $installer '92480239264744fe0386a1bd8275786fefa126e3129e56a68e22b52c73329965'
        $argsList = @('/quiet', 'InstallAllUsers=0', ('TargetDir="' + $pythonHome + '"'), 'Include_tcltk=1', 'Include_pip=0', 'Include_test=0', 'Include_launcher=0', 'PrependPath=0', 'Shortcuts=0', 'AssociateFiles=0')
        $p = Start-Process -FilePath $installer -ArgumentList $argsList -Wait -PassThru
        if ($p.ExitCode -notin @(0,3010)) { throw ('Python installer failed: ' + $p.ExitCode) }
        $python = Find-Python
        if (-not $python) { throw 'Python/Tk installation could not be verified. Check installer logs or existing Python installations.' }
    }
    Say ('Python/Tk: ' + $python)
    if (-not $ffDir) {
        Say 'FFmpeg/FFprobe not found. Downloading verified Windows x64 Essentials build.'
        $ffZip = Join-Path $work 'ffmpeg.zip'
        $checksum = Join-Path $work 'ffmpeg.sha256'
        $url = 'https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip'
        Fetch ($url + '.sha256') $checksum
        $expected = [regex]::Match((Get-Content -LiteralPath $checksum -Raw), '(?i)\b[a-f0-9]{64}\b').Value
        Fetch $url $ffZip
        Check-Hash $ffZip $expected
        $expanded = Join-Path $work 'ff-extracted'
        Expand-Archive -LiteralPath $ffZip -DestinationPath $expanded
        $candidate = Get-ChildItem -LiteralPath $expanded -Recurse -File -Filter 'ffmpeg.exe' | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName 'ffprobe.exe') -PathType Leaf } | Select-Object -First 1
        if (-not $candidate) { throw 'FFmpeg archive did not contain the expected executables.' }
        $packageRoot = Split-Path -Parent $candidate.DirectoryName
        $newDir = Join-Path $toolsDir ('ffmpeg-' + [Guid]::NewGuid().ToString('N'))
        Move-Item -LiteralPath $packageRoot -Destination $newDir
        if (-not (Test-FFmpeg (Join-Path $newDir 'bin'))) { throw 'Downloaded FFmpeg/FFprobe did not run.' }
        # Keep a previous invalid copy intact instead of overwriting or deleting it.
        if (Test-Path -LiteralPath $ffHome) { Move-Item -LiteralPath $ffHome -Destination (Join-Path $toolsDir ('ffmpeg-backup-' + [Guid]::NewGuid().ToString('N'))) }
        Move-Item -LiteralPath $newDir -Destination $ffHome
        $ffDir = Join-Path $ffHome 'bin'
    }
    Say ('FFmpeg/FFprobe: ' + $ffDir)
    # Native C++ repair engine, pinned digest from upstream release metadata.
    $unExe = Join-Path $unHome 'untrunc.exe'
    if (-not (Test-Path -LiteralPath $unExe -PathType Leaf)) {
        $onPath = Get-Command untrunc.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($onPath) { $unExe = $onPath.Source } else { $unExe = $null }
    }
    if (-not $unExe -and [Environment]::Is64BitOperatingSystem -and ($env:PROCESSOR_ARCHITECTURE -ne 'ARM64') -and ($env:PROCESSOR_ARCHITEW6432 -ne 'ARM64')) {
        Say 'Untrunc enables reference-based MP4 moov recovery.'
        $answer = Read-Host 'Download and verify official Untrunc x64? [Y/n]'
        if ($answer -notmatch '^(?i:n|no)$') {
            try {
                [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
                $unZip = Join-Path $work 'untrunc.zip'
                Fetch 'https://github.com/anthwlock/untrunc/releases/download/latest/untrunc_x64.zip' $unZip
                Check-Hash $unZip '4d6af7944f524d868dba3600ceee02fee5398e9369acce8cf68a2b83de6fd422'
                $unExpanded = Join-Path $work 'untrunc-expanded'
                Expand-Archive -LiteralPath $unZip -DestinationPath $unExpanded
                $uc = Get-ChildItem -LiteralPath $unExpanded -Recurse -File -Filter 'untrunc.exe' | Select-Object -First 1
                if (-not $uc) { throw 'Untrunc executable not found in archive.' }
                & $uc.FullName -V 2>$null | Out-Null
                if ($LASTEXITCODE -ne 0) { throw 'Untrunc executable did not run.' }
                if (Test-Path -LiteralPath $unHome) { Move-Item -LiteralPath $unHome -Destination (Join-Path $toolsDir ('untrunc-backup-' + [Guid]::NewGuid().ToString('N'))) }
                Move-Item -LiteralPath $uc.DirectoryName -Destination $unHome
                $unExe = Join-Path $unHome 'untrunc.exe'
                Say ('Untrunc ready: ' + $unExe)
            } catch {
                $unExe = $null
                Say ('Untrunc setup failed: ' + $_.Exception.Message)
                Say 'If upstream changed the rolling release, get it from https://github.com/anthwlock/untrunc/releases and select the executable manually. Scan/remux will still work.'
            }
        }
    }
    Say 'Launching GUI. Select the source folder and click Start scan. Original media will not be changed.'
    $guiArgs = @('--gui','--ffmpeg-dir',$ffDir)
    if ($unExe) { $guiArgs += @('--untrunc',$unExe) }
    & $python -I (Join-Path $appDir 'video_recovery.py') @guiArgs
    if ($LASTEXITCODE -ne 0) { throw ('GUI exit code: ' + $LASTEXITCODE) }
    Say 'Toolkit closed normally.'
} catch {
    $exitCode = 1
    Say ('ERROR: ' + $_.Exception.Message)
    Say ('Setup log: ' + $log)
} finally {
    if ($work -and (Test-Path -LiteralPath $work)) {
        # Only remove the temporary folder created by this run, never the source/output folders.
        try { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction Stop } catch { Say ('Temporary files retained: ' + $work) }
    }
    if ($locked -and $mutex) { $mutex.ReleaseMutex() }
    if ($mutex) { $mutex.Dispose() }
}
exit $exitCode
