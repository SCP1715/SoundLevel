$ErrorActionPreference = 'Stop'

$candidatePaths = @()
if ($env:MAKENSIS) {
    $candidatePaths += $env:MAKENSIS
}
$command = Get-Command makensis.exe -ErrorAction SilentlyContinue
if ($command) {
    $candidatePaths += $command.Source
}
foreach ($programFiles in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
    if ($programFiles) {
        $candidatePaths += (Join-Path $programFiles 'NSIS\makensis.exe')
    }
}

$makensis = $candidatePaths |
    Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } |
    Select-Object -First 1
if (-not $makensis) {
    throw 'Не найден makensis.exe. Установите NSIS 3.x или задайте переменную MAKENSIS.'
}

$licensePage = Join-Path $PSScriptRoot 'LicensePage.rtf'
if (-not (Test-Path -LiteralPath $licensePage -PathType Leaf)) {
    throw "Не найдена RTF-страница лицензий: $licensePage"
}
$dist = Join-Path (Split-Path -Parent $PSScriptRoot) 'dist'
foreach ($fileName in @(
    'SoundLevel.exe',
    'VoicemeeterSetup_v2130.zip',
    'Install-Voicemeeter.ps1',
    'Remove-Legacy-Apo.ps1',
    'Legacy-Uninstall-SoundLevel.ps1',
    'SpeexDSP-COPYING',
    'THIRD_PARTY_NOTICES.md',
    'README.md',
    'LICENSE'
)) {
    if (-not (Test-Path -LiteralPath (Join-Path $dist $fileName) -PathType Leaf)) {
        throw "Сначала соберите комплект Build-Package.ps1; нет файла: $fileName"
    }
}

Push-Location $PSScriptRoot
try {
    & $makensis '/INPUTCHARSET' 'UTF8' '/V2' 'SoundLevel.nsi'
    if ($LASTEXITCODE -ne 0) {
        throw "makensis.exe завершился с кодом $LASTEXITCODE."
    }
} finally {
    Pop-Location
}

$setup = Join-Path $dist 'SoundLevel-Setup.exe'
if (-not (Test-Path -LiteralPath $setup -PathType Leaf)) {
    throw "NSIS не создал установщик: $setup"
}
Write-Host ("Установщик создан: {0} ({1:N0} байт)" -f $setup, (Get-Item -LiteralPath $setup).Length)
