[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$LegacyUninstallerPath
)

$ErrorActionPreference = 'Stop'
$exitCode = 0
$backupPath = Join-Path $env:ProgramData 'SoundLevelInstall\apo-install-backup.json'
$logPath = Join-Path $env:TEMP 'SoundLevel-legacy-apo-removal.log'

function Test-LegacyApoRegistered {
    $microphoneClsid = '{6CC93D58-6837-47D7-A513-4D8C352290B1}'
    $speakersClsid = '{B01409B4-34FA-4E73-8226-C338A23E4D6F}'
    $registry = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
        [Microsoft.Win32.RegistryHive]::LocalMachine,
        [Microsoft.Win32.RegistryView]::Registry64)
    try {
        foreach ($clsid in @($microphoneClsid, $speakersClsid)) {
            $serverKey = $registry.OpenSubKey(
                "Software\Classes\CLSID\$clsid\InprocServer32")
            if ($serverKey) {
                try {
                    $serverPath = [string]$serverKey.GetValue('', '')
                } finally {
                    $serverKey.Dispose()
                }
                if ($serverPath.Trim('"').EndsWith(
                    'SoundLevelAPO.dll',
                    [System.StringComparison]::OrdinalIgnoreCase)) {
                    return $true
                }
            }

            $engineKey = $registry.OpenSubKey(
                "Software\Classes\AudioProcessingObjects\$clsid")
            if ($engineKey) {
                try {
                    $friendlyName = [string]$engineKey.GetValue('FriendlyName', '')
                } finally {
                    $engineKey.Dispose()
                }
                if ($friendlyName.StartsWith(
                    'SoundLevel ',
                    [System.StringComparison]::OrdinalIgnoreCase)) {
                    return $true
                }
            }
        }
        return $false
    } finally {
        $registry.Dispose()
    }
}

try {
    if (Get-Process -Name 'SoundLevel' -ErrorAction SilentlyContinue) {
        throw 'Закройте SoundLevel перед установкой новой версии.'
    }

    $apoRegistered = Test-LegacyApoRegistered
    if (-not (Test-Path -LiteralPath $backupPath -PathType Leaf)) {
        if ($apoRegistered) {
            throw 'Старый APO SoundLevel зарегистрирован, но его резервная копия отсутствует; безопасный откат невозможен.'
        }
        Write-Host 'Предыдущая установка APO SoundLevel не найдена.'
    } elseif (-not (Test-Path -LiteralPath $LegacyUninstallerPath -PathType Leaf)) {
        if ($apoRegistered) {
            throw 'Не найден сценарий безопасного отката зарегистрированного APO.'
        }
        Write-Host 'Регистрация старого APO отсутствует; очистка пропущена.'
    } else {
        try {
            & $LegacyUninstallerPath
        } catch {
            if (Test-LegacyApoRegistered) {
                throw
            }
            Write-Warning 'Старые ссылки APO уже удалены; оставшиеся заблокированные файлы не мешают установке.'
        }

        if (Test-LegacyApoRegistered) {
            throw 'После отката в Windows осталась регистрация старого APO SoundLevel.'
        }
    }
} catch {
    $message = $_.ToString()
    [Console]::Error.WriteLine($message)
    try {
        [System.IO.File]::WriteAllText(
            $logPath,
            $message,
            (New-Object System.Text.UTF8Encoding($true)))
    } catch {
    }
    $exitCode = 1
}
exit $exitCode