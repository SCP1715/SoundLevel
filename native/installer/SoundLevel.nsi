!include "MUI2.nsh"
!include "x64.nsh"

!define APP_NAME "SoundLevel"
!define APP_VERSION "1.0.1"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundLevel"

Name "${APP_NAME}"
OutFile "..\dist\SoundLevel-Setup.exe"
InstallDir "$PROGRAMFILES64\SoundLevel"
RequestExecutionLevel admin
SetCompressor /SOLID zlib
ShowInstDetails show
ShowUninstDetails show

VIProductVersion "1.0.1.0"
VIAddVersionKey "ProductName" "SoundLevel"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "FileDescription" "Установка SoundLevel"
VIAddVersionKey "LegalCopyright" "SoundLevel project contributors"

!define MUI_ICON "..\resources\soundlevel.ico"
!define MUI_UNICON "..\resources\soundlevel.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_NOREBOOTSUPPORT
!define MUI_FINISHPAGE_TEXT "Voicemeeter Banana установится как виртуальный аудиодрайвер. После завершения мастера VB-Audio перезагрузите Windows вручную, чтобы включить устройства. SoundLevel не перезагружает компьютер."
!insertmacro MUI_PAGE_WELCOME
!define MUI_LICENSEPAGE_TEXT_TOP "Перед установкой ознакомьтесь с лицензиями сторонних компонентов:"
!define MUI_LICENSEPAGE_TEXT_BOTTOM "Условия Voicemeeter принимаются отдельно в официальном установщике VB-Audio."
!insertmacro MUI_PAGE_LICENSE "LicensePage.rtf"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Russian"

Var PowerShellPath

Function .onInit
    SetRegView 64
    ${IfNot} ${RunningX64}
        MessageBox MB_ICONSTOP "SoundLevel требует 64-разрядную Windows."
        Abort
    ${EndIf}
    StrCpy $PowerShellPath "$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
    IfFileExists "$PowerShellPath" powerShellReady
    StrCpy $PowerShellPath "$WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe"
    IfFileExists "$PowerShellPath" powerShellReady
        MessageBox MB_ICONSTOP "Не найдена Windows PowerShell 5.1."
        Abort
powerShellReady:
FunctionEnd

Section "SoundLevel и Voicemeeter Banana" SEC_MAIN
    SectionIn RO
    SetRegView 64
    SetShellVarContext all
    InitPluginsDir
    SetOutPath "$PLUGINSDIR\SoundLevelPayload"
    File "..\dist\SoundLevel.exe"
    File "..\dist\VoicemeeterSetup_v2130.zip"
    File "..\dist\Install-Voicemeeter.ps1"
    File "..\dist\Remove-Legacy-Apo.ps1"
    File "..\dist\Legacy-Uninstall-SoundLevel.ps1"
    File "..\dist\SpeexDSP-COPYING"
    File "..\dist\THIRD_PARTY_NOTICES.md"
    File "..\dist\README.md"
    File "..\dist\LICENSE"

    DetailPrint "Запуск официального установщика Voicemeeter Banana..."
    ExecWait '"$PowerShellPath" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "$PLUGINSDIR\SoundLevelPayload\Install-Voicemeeter.ps1" -ArchivePath "$PLUGINSDIR\SoundLevelPayload\VoicemeeterSetup_v2130.zip"' $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "Установщик Voicemeeter Banana вернул код $0, а файлы Banana не найдены. Проверьте установку. SoundLevel остановлен."
        Abort
    ${EndIf}

    DetailPrint "Откат старого APO SoundLevel (если он устанавливался)..."
    ExecWait '"$PowerShellPath" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "$PLUGINSDIR\SoundLevelPayload\Remove-Legacy-Apo.ps1" -LegacyUninstallerPath "$PLUGINSDIR\SoundLevelPayload\Legacy-Uninstall-SoundLevel.ps1"' $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "Не удалось безопасно отключить старую обработку SoundLevel (код $0). Если программа ещё запущена, выберите «Выход» в её меню трея. Подробности: $TEMP\SoundLevel-legacy-apo-removal.log."
        Abort
    ${EndIf}

    SetOutPath "$INSTDIR"
    File "..\dist\SoundLevel.exe"
    File "..\dist\README.md"
    File "..\dist\LICENSE"
    File "..\dist\THIRD_PARTY_NOTICES.md"
    File "..\dist\SpeexDSP-COPYING"
    Delete "$INSTDIR\SoundLevelAPO.dll"
    Delete "$INSTDIR\Install-SoundLevel.ps1"
    Delete "$INSTDIR\Uninstall-SoundLevel.ps1"
    WriteUninstaller "$INSTDIR\uninstall.exe"

    CreateDirectory "$SMPROGRAMS\SoundLevel"
    CreateShortcut "$SMPROGRAMS\SoundLevel\SoundLevel.lnk" "$INSTDIR\SoundLevel.exe"
    CreateShortcut "$SMPROGRAMS\SoundLevel\Удалить SoundLevel.lnk" "$INSTDIR\uninstall.exe"
    WriteRegStr HKLM "Software\SoundLevel" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "SoundLevel"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "SoundLevel"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\SoundLevel.exe"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" "$\"$INSTDIR\uninstall.exe$\""
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section /o "Создать ярлык SoundLevel на рабочем столе" SEC_DESKTOP
    SetShellVarContext all
    CreateShortcut "$DESKTOP\SoundLevel.lnk" "$INSTDIR\SoundLevel.exe"
SectionEnd

Section "Uninstall"
    SetRegView 64
    SetShellVarContext all
    Delete "$DESKTOP\SoundLevel.lnk"
    Delete "$SMPROGRAMS\SoundLevel\SoundLevel.lnk"
    Delete "$SMPROGRAMS\SoundLevel\Удалить SoundLevel.lnk"
    RMDir "$SMPROGRAMS\SoundLevel"
    DeleteRegKey HKLM "${UNINSTALL_KEY}"
    DeleteRegKey HKLM "Software\SoundLevel"
    Delete "$INSTDIR\SoundLevel.exe"
    Delete "$INSTDIR\SoundLevelAPO.dll"
    Delete "$INSTDIR\Install-SoundLevel.ps1"
    Delete "$INSTDIR\Uninstall-SoundLevel.ps1"
    Delete "$INSTDIR\README.md"
    Delete "$INSTDIR\LICENSE"
    Delete "$INSTDIR\THIRD_PARTY_NOTICES.md"
    Delete "$INSTDIR\SpeexDSP-COPYING"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
