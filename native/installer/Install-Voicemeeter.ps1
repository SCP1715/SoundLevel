[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ArchivePath
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$exitCode = 0
$expectedHash = 'EE8B1F6CD4728233C8AE52897128C9AF02367C091B88F55A1996D424E04D3965'
$temporaryRoot = Join-Path $env:TEMP ("SoundLevel-Voicemeeter-{0}" -f $PID)

function Test-VoicemeeterBananaInstalled {
    $programFilesX86 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    if (-not $programFilesX86) {
        return $false
    }

    $installDirectory = Join-Path $programFilesX86 'VB\Voicemeeter'
    $apiDll = Join-Path $installDirectory 'VoicemeeterRemote64.dll'
    if (-not (Test-Path -LiteralPath $apiDll -PathType Leaf)) {
        return $false
    }

    foreach ($executable in @('voicemeeterpro.exe', 'voicemeeterpro_x64.exe')) {
        if (Test-Path -LiteralPath (Join-Path $installDirectory $executable) -PathType Leaf) {
            return $true
        }
    }
    return $false
}

try {
    if (Test-VoicemeeterBananaInstalled) {
        Write-Host 'Voicemeeter Banana уже установлена; повторный запуск пропущен.'
    } else {
        if (-not (Test-Path -LiteralPath $ArchivePath -PathType Leaf)) {
            throw 'Архив Voicemeeter Banana не найден.'
        }

        $actualHash = (Get-FileHash -LiteralPath $ArchivePath -Algorithm SHA256).Hash
        if ($actualHash -ne $expectedHash) {
            throw 'Контрольная сумма архива Voicemeeter Banana не совпала.'
        }

        New-Item -ItemType Directory -Path $temporaryRoot -Force | Out-Null
        Expand-Archive -LiteralPath $ArchivePath -DestinationPath $temporaryRoot -Force
        $setupPath = Join-Path $temporaryRoot 'voicemeeterprosetup.exe'
        if (-not (Test-Path -LiteralPath $setupPath -PathType Leaf)) {
            throw 'В архиве отсутствует исходный установщик VB-Audio.'
        }

        Write-Host 'Запускается официальный установщик Voicemeeter Banana.'
        Write-Host 'Завершите его мастер; Windows может попросить перезагрузку.'
        $process = Start-Process -FilePath $setupPath -Wait -PassThru
        $bananaInstalled = Test-VoicemeeterBananaInstalled
        if (-not $bananaInstalled) {
            if ($process.ExitCode -eq 0) {
                $exitCode = 1
            } else {
                $exitCode = $process.ExitCode
            }
        } elseif ($process.ExitCode -ne 0) {
            Write-Host ("VB-Audio вернул код {0}, но Banana и Remote API установлены; продолжаю." -f $process.ExitCode)
        }
    }
} catch {
    [Console]::Error.WriteLine($_.ToString())
    $exitCode = 1
} finally {
    if (Test-Path -LiteralPath $temporaryRoot) {
        Remove-Item -LiteralPath $temporaryRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
}
exit $exitCode