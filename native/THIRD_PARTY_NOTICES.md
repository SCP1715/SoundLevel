# Сторонние компоненты SoundLevel

## SpeexDSP

SoundLevel использует библиотеку SpeexDSP для подавления шума и преобразования
частоты дискретизации. SpeexDSP распространяется по лицензии BSD-3-Clause.
Полный текст лицензии находится в third_party/speexdsp/COPYING и поставляется
в дистрибутиве как SpeexDSP-COPYING.

## Voicemeeter Banana и Voicemeeter Remote API

Установщик включает исходный ZIP-пакет Voicemeeter Banana 2.1.3.0 от VB-Audio
без изменения его содержимого. SoundLevel использует Voicemeeter Remote API
для временной настройки маршрутов виртуальных входов; код и DLL VB-Audio в
приложение не включены.

VB-Audio разрешает распространять оригинальный пакет Voicemeeter Standard
или Banana вместе с приложением либо включать его в установщик при сохранении
модели donationware. Пользователь должен видеть, что Voicemeeter создан
VB-Audio, и иметь возможность поддержать разработчика пожертвованием или
покупкой лицензии, если программа оказалась полезной. SoundLevel указывает
происхождение Voicemeeter и его модель donationware в README, установщике и
окне «О программе». В установщике запускается отдельный официальный мастер
VB-Audio.

Для распространения в компаниях, учреждениях и других организациях, где
пользователи не могут самостоятельно поддержать VB-Audio, могут требоваться
лицензии в соответствии с условиями VB-Audio. Перед таким развертыванием
проверьте актуальные требования.

Официальные страницы:

- Voicemeeter Banana: <https://vb-audio.com/Voicemeeter/banana.htm>
- Условия лицензирования и распространения: <https://vb-audio.com/Services/licensing.htm>
- Voicemeeter Remote API: <https://www.voicemeeter.com/>