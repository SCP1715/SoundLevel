$ErrorActionPreference = 'Stop'

$nativeRoot = Split-Path -Parent $PSScriptRoot
$repositoryRoot = Split-Path -Parent $nativeRoot
$buildRoot = Join-Path $nativeRoot 'build-ninja'
$packageRoot = Join-Path $nativeRoot 'dist'
$voiceMeeterArchive = Join-Path $nativeRoot 'third_party\voicemeeter\VoicemeeterSetup_v2130.zip'
$expectedVoiceMeeterHash = 'EE8B1F6CD4728233C8AE52897128C9AF02367C091B88F55A1996D424E04D3965'
$requiredFiles = @(
    (Join-Path $buildRoot 'SoundLevel.exe'),
    (Join-Path $nativeRoot 'third_party\speexdsp\COPYING'),
    $voiceMeeterArchive,
    (Join-Path $PSScriptRoot 'Install-Voicemeeter.ps1'),
    (Join-Path $PSScriptRoot 'Remove-Legacy-Apo.ps1'),
    (Join-Path $PSScriptRoot 'Legacy-Uninstall-SoundLevel.ps1'),
    (Join-Path $nativeRoot 'THIRD_PARTY_NOTICES.md'),
    (Join-Path $repositoryRoot 'LICENSE')
)

foreach ($path in $requiredFiles) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Файл для комплекта не найден: $path"
    }
}

$actualVoiceMeeterHash = (Get-FileHash -LiteralPath $voiceMeeterArchive -Algorithm SHA256).Hash
if ($actualVoiceMeeterHash -ne $expectedVoiceMeeterHash) {
    throw 'Архив Voicemeeter Banana отличается от проверенного оригинала VB-Audio.'
}

New-Item -ItemType Directory -Path $packageRoot -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $buildRoot 'SoundLevel.exe') `
    -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $nativeRoot 'third_party\speexdsp\COPYING') `
    -Destination (Join-Path $packageRoot 'SpeexDSP-COPYING') -Force
Copy-Item -LiteralPath $voiceMeeterArchive -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Install-Voicemeeter.ps1') `
    -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Remove-Legacy-Apo.ps1') `
    -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Legacy-Uninstall-SoundLevel.ps1') `
    -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $nativeRoot 'THIRD_PARTY_NOTICES.md') -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $nativeRoot 'README.md') -Destination $packageRoot -Force
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'LICENSE') -Destination $packageRoot -Force
Write-Host "Комплект установлен в $packageRoot"
