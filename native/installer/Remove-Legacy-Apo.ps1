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

function Stop-SoundLevel {
    $running = @(Get-Process -Name 'SoundLevel' -ErrorAction SilentlyContinue)
    if ($running.Count -eq 0) {
        return
    }

    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class SoundLevelInstallerInterop {
    [DllImport("user32.dll", EntryPoint = "FindWindowW", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);

    [DllImport("user32.dll", EntryPoint = "SendMessageTimeoutW", SetLastError = true)]
    public static extern int SendMessageTimeout(
        IntPtr window, uint message, IntPtr wParam, IntPtr lParam,
        uint flags, uint timeout, out IntPtr result);
}
'@

    Write-Host 'Завершаю SoundLevel перед откатом старого аудиофильтра.'
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline) {
        $running = @(Get-Process -Name 'SoundLevel' -ErrorAction SilentlyContinue)
        if ($running.Count -eq 0) {
            return
        }

        $window = [SoundLevelInstallerInterop]::FindWindow('SoundLevelWindow', $null)
        if ($window -eq [IntPtr]::Zero) {
            throw 'SoundLevel запущен, но его окно не найдено. Выберите «Выход» в меню значка программы в трее и повторите установку.'
        }

        $messageResult = [IntPtr]::Zero
        $querySent = [SoundLevelInstallerInterop]::SendMessageTimeout(
            $window, 0x0011, [IntPtr]::Zero, [IntPtr]1, 0x0002, 3000,
            [ref]$messageResult)
        if ($querySent -eq 0 -or $messageResult -eq [IntPtr]::Zero) {
            throw 'SoundLevel не подтвердил завершение. Выберите «Выход» в меню значка программы в трее и повторите установку.'
        }

        $messageResult = [IntPtr]::Zero
        $endSent = [SoundLevelInstallerInterop]::SendMessageTimeout(
            $window, 0x0016, [IntPtr]1, [IntPtr]1, 0x0002, 15000,
            [ref]$messageResult)
        if ($endSent -eq 0) {
            throw 'Не удалось передать SoundLevel команду завершения. Выберите «Выход» в меню значка программы в трее и повторите установку.'
        }
    }

    throw 'SoundLevel не завершился за отведённое время. Выберите «Выход» в меню значка программы в трее и повторите установку.'
}

try {
    Stop-SoundLevel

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
