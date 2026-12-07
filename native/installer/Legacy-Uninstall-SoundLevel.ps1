#requires -RunAsAdministrator
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
if (Get-Process -Name 'SoundLevel' -ErrorAction SilentlyContinue) {
    throw 'Сначала закройте SoundLevel, затем запустите удаление повторно.'
}
$microphoneClsid = '{6CC93D58-6837-47D7-A513-4D8C352290B1}'
$speakersClsid = '{B01409B4-34FA-4E73-8226-C338A23E4D6F}'
$associationProperty = '{D04E05A6-594B-4FB6-A80D-01AF5EED7D1D},0'
$efxModesProperty = '{D3993A3F-99C2-4402-B5EC-A92A0367664B},7'
$anyNode = '{00000000-0000-0000-0000-000000000000}'
$supportedModes = @(
    '{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}',
    '{4780004E-7133-41D8-8C74-660DADD2C0EE}',
    '{B26FEB0D-EC94-477C-9494-D1AB8E753F6E}',
    '{98951333-B9CD-48B1-A0A3-FF40682D73F7}'
)
$efxSupportedModes = @($supportedModes[0])

$backupRoot = Join-Path $env:ProgramData 'SoundLevelInstall'
$backupPath = Join-Path $backupRoot 'apo-install-backup.json'
if (-not (Test-Path -LiteralPath $backupPath)) {
    throw 'Файл резервной копии не найден: откатить нечего.'
}
$backup = Get-Content -LiteralPath $backupPath -Raw -Encoding UTF8 | ConvertFrom-Json
$registry = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
    [Microsoft.Win32.RegistryHive]::LocalMachine,
    [Microsoft.Win32.RegistryView]::Registry64)

function Test-RegistryValueEqual {
    param([object]$Current, [object]$Expected)
    if ($Current -is [array] -and $Expected -is [array]) {
        return [string]::Join("`n", $Current) -ceq [string]::Join("`n", $Expected)
    }
    return [string]$Current -ceq [string]$Expected
}

function Get-ExpectedInstalledValue {
    param($Entry, [string]$Name)

    if ($Name -eq [string]$Entry.slotProperty) {
        return [string]$Entry.clsid
    }
    if ($Name -eq [string]$Entry.modesProperty) {
        if ($Entry.PSObject.Properties.Name -contains 'installedModes') {
            return ,@($Entry.installedModes)
        }
        if ([string]$Entry.modesProperty -eq $efxModesProperty) {
            return ,$efxSupportedModes
        }
        return ,$supportedModes
    }
    if ($Name -eq $associationProperty) {
        return $anyNode
    }
    return $null
}

function Test-EndpointNeedsRestore {
    param($Entry, [Microsoft.Win32.RegistryKey]$Key)

    $currentClsid = [string]$Key.GetValue([string]$Entry.slotProperty, '')
    foreach ($snapshot in @($Entry.values)) {
        $name = [string]$snapshot.name
        if ($name -eq [string]$Entry.slotProperty -and
            $currentClsid -ne [string]$Entry.clsid) {
            continue
        }

        $expected = Get-ExpectedInstalledValue -Entry $Entry -Name $name
        $current = $Key.GetValue($name, $null)
        $original = if ($snapshot.present) { $snapshot.value } else { $null }
        if ((Test-RegistryValueEqual -Current $current -Expected $expected) -and
            -not (Test-RegistryValueEqual -Current $current -Expected $original)) {
            return $true
        }
    }
    return $false
}

function Open-EndpointForRestore {
    param($Entry)

    try {
        return $registry.OpenSubKey([string]$Entry.fxPath, $true)
    } catch {
        $openException = $_.Exception
        # PowerShell обычно оборачивает отказ доступа при вызове .NET-метода.
        while ($openException -and
            $openException -isnot [System.UnauthorizedAccessException] -and
            $openException -isnot [System.Security.SecurityException]) {
            $openException = $openException.InnerException
        }
        if (-not $openException) {
            throw
        }

        $readKey = $registry.OpenSubKey([string]$Entry.fxPath, $false)
        if (-not $readKey) {
            return $null
        }
        try {
            if (Test-EndpointNeedsRestore -Entry $Entry -Key $readKey) {
                throw "Нет доступа на запись к настройкам аудиоустройства $($Entry.flow)\$($Entry.endpointId), где ещё нужно восстановить APO."
            }
            Write-Host "Параметры APO уже восстановлены или изменены; пропускаю доступное только для чтения устройство: $($Entry.flow)\$($Entry.endpointId)"
            return $null
        } finally {
            $readKey.Dispose()
        }
    }
}

foreach ($entry in @($backup.endpoints)) {
    $fxKey = Open-EndpointForRestore -Entry $entry
    if (-not $fxKey) {
        continue
    }

    try {
        $currentClsid = [string]$fxKey.GetValue([string]$entry.slotProperty, '')
        foreach ($snapshot in @($entry.values)) {
            $name = [string]$snapshot.name
            if ($name -eq [string]$entry.slotProperty -and
                $currentClsid -ne [string]$entry.clsid) {
                Write-Host "Свойство устройства изменено после установки; оставляю его без изменений: $($entry.flow)\$($entry.endpointId)"
                continue
            }

            $expected = Get-ExpectedInstalledValue -Entry $entry -Name $name
            $current = $fxKey.GetValue($name, $null)
            if (-not (Test-RegistryValueEqual -Current $current -Expected $expected)) {
                Write-Host "Значение изменено после установки; пропускаю откат: $name"
                continue
            }

            $original = if ($snapshot.present) { $snapshot.value } else { $null }
            if (Test-RegistryValueEqual -Current $current -Expected $original) {
                continue
            }
            if ($snapshot.present) {
                $kind = [Enum]::Parse([Microsoft.Win32.RegistryValueKind], [string]$snapshot.kind)
                $fxKey.SetValue($name, $snapshot.value, $kind)
            } else {
                $fxKey.DeleteValue($name, $false)
            }
        }
    } finally {
        $fxKey.Dispose()
    }
}

$installRoot = [string]$backup.installRoot
$dllPath = Join-Path $installRoot 'SoundLevelAPO.dll'
foreach ($clsid in @($microphoneClsid, $speakersClsid)) {
    $serverPath = "Software\Classes\CLSID\$clsid\InprocServer32"
    $serverKey = $registry.OpenSubKey($serverPath)
    $registeredPath = if ($serverKey) { [string]$serverKey.GetValue('') } else { '' }
    if ($serverKey) { $serverKey.Dispose() }
    if ($registeredPath -eq $dllPath) {
        $registry.DeleteSubKeyTree("Software\Classes\CLSID\$clsid", $false)
    }
    $enginePath = "Software\Classes\AudioEngine\AudioProcessingObjects\$clsid"
    $engineKey = $registry.OpenSubKey($enginePath)
    $friendlyName = if ($engineKey) { [string]$engineKey.GetValue('FriendlyName', '') } else { '' }
    if ($engineKey) { $engineKey.Dispose() }
    if ($friendlyName.StartsWith('SoundLevel ')) {
        $registry.DeleteSubKeyTree($enginePath, $false)
    }
}
$registry.Dispose()

foreach ($fileName in @(
    'SoundLevel.exe',
    'SoundLevelAPO.dll',
    'Uninstall-SoundLevel.ps1',
    'COPYING'
)) {
    $path = Join-Path $installRoot $fileName
    if (Test-Path -LiteralPath $path) {
        Remove-Item -LiteralPath $path -Force
    }
}

Write-Host 'APO SoundLevel удалён; сохранённые значения аудиоустройств восстановлены, если их не меняли после установки.'
Write-Host "Резервная копия оставлена для проверки: $backupPath"
Write-Host 'Перезапустите аудиоприложения или Windows.'
