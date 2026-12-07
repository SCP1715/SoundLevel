# SoundLevel

SoundLevel — компактный аудиомаршрутизатор для Windows x64. Он передаёт микрофон и звук воспроизведения через виртуальные устройства Voicemeeter Banana, позволяя отдельно менять усиление и включать шумоподавление.

## Возможности

- Независимая регулировка микрофона и колонок/наушников от 0 до 200%. Значение 100% оставляет уровень без усиления.
- Шумоподавление SpeexDSP отдельно для микрофона и воспроизводимого звука.
- Список физических аудиоустройств обновляется автоматически, когда Windows обнаруживает подключение или отключение устройства.
- Тёмная тема включена по умолчанию.
- Кнопка закрытия прячет окно в системный трей. В меню трея можно открыть окно, включить запуск вместе с Windows или полностью завершить программу.
- При запуске вместе с Windows приложение стартует свёрнутым в трей.

## Как настроить звук

1. Установите SoundLevel и Voicemeeter Banana. Для установки виртуальных аудиоустройств потребуется перезагрузить Windows.
2. Запустите SoundLevel и выберите физический микрофон и физический выход, через который будете слушать звук.
3. В приложении звонка выберите Voicemeeter AUX Output как микрофон, а Voicemeeter Input как устройство воспроизведения.
4. Включите нужные флажки шумоподавления.

Для проверки только воспроизведения направьте звук тестового приложения в Voicemeeter Input. В SoundLevel выберите нужные колонки или HDMI-выход.

При обычном закрытии окно скрывается, а обработка звука продолжает работать. Чтобы полностью завершить программу и восстановить маршруты Voicemeeter, выберите «Выход» в меню значка SoundLevel в трее.

## Установка

Готовый установщик SoundLevel-Setup.exe доступен в [GitHub Releases](https://github.com/SCP1715/SoundLevel/releases/latest). Запустите его от имени администратора и завершите отдельный официальный мастер установки Voicemeeter Banana. Установщик SoundLevel не перезагружает компьютер; после установки аудиодрайвера перезагрузите Windows вручную.

Установщик создаёт ярлык в меню «Пуск». Ярлык на рабочем столе можно включить на странице компонентов установщика. Запуск вместе с Windows по умолчанию выключен; его можно включить через контекстное меню значка в трее.

## Сборка из исходников

Для сборки нужны CMake 3.20 или новее, Ninja, MinGW-w64 x64 и Windows PowerShell 5.1. Для создания установщика дополнительно нужен NSIS 3.x.

Из корня репозитория выполните:

~~~powershell
cmake -S native -B native/build-ninja -G Ninja -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
cmake --build native/build-ninja --config Release
powershell.exe -NoProfile -ExecutionPolicy Bypass -File native/installer/Build-Package.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File native/installer/Build-Setup.ps1
~~~

Если NSIS установлен не в стандартный каталог, перед последней командой задайте путь к makensis.exe в переменной MAKENSIS.

Build-Package.ps1 проверяет SHA-256 исходного архива Voicemeeter Banana в native/third_party/voicemeeter/VoicemeeterSetup_v2130.zip и собирает комплект в native/dist. Build-Setup.ps1 создаёт native/dist/SoundLevel-Setup.exe.

## Лицензия

Исходный код SoundLevel распространяется по GNU General Public License версии 3, без автоматического перехода на последующие версии (GPL-3.0-only). Полный текст находится в файле [LICENSE](LICENSE).

SpeexDSP распространяется отдельно по BSD-3-Clause. Voicemeeter Banana — отдельное приложение VB-Audio с моделью donationware и собственными условиями. Описание компонентов и лицензий: [THIRD_PARTY_NOTICES.md](native/THIRD_PARTY_NOTICES.md).