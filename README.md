# YandexWidget — виджет Яндекс Музыки для панели задач Windows 11

Нативный виджет в стиле макета: широкая полупрозрачная «пилюля», закреплённая справа от кнопок панели задач (перед областью уведомлений). Показывает обложку, название и исполнителя текущего трека, фиолетовый эквалайзер, бренд «Яндекс Музыка» и кнопки управления. Свёртывается в компактный и мини-режим по шеврону.

Написан на C++20 / Win32 / Direct2D / DirectWrite / WIC с использованием C++/WinRT и `GlobalSystemMediaTransportControlsSessionManager` (GSMTC). Внешних библиотек и рантаймов не требует.

## Возможности

- **Три режима**: Expanded (по умолчанию 660 DIP, настраивается 580–900), Compact (372 DIP) и Mini (118 DIP; остаются обложка, play/pause и шеврон). Переключение — по шеврону на виджете, из меню в трее/по правому клику или через `layout` в настройках. Ширина, прозрачность блоков и поворот шеврона анимируются плавно.
- **Управление воспроизведением**: предыдущий трек, play/pause, следующий трек — через GSMTC-сессию Яндекс Музыки (`TrySkipPreviousAsync` / `TryTogglePlayPauseAsync` / `TrySkipNextAsync`). Клик по обложке, тексту, эквалайзеру или бренду открывает/активирует окно Яндекс Музыки. Если трека нет, кнопка play запускает Яндекс Музыку.
- **Метаданные и обложка**: название, исполнитель, статус воспроизведения, доступность prev/next и обложка (WIC → 32bpp PBGRA, центр-кроп, скруглённая маска, crossfade при смене трека). При кратковременном пропадании метаданных (смена трека) виджет удерживает последний трек до 3,5 с.
- **Эквалайзер**: 26 капсульных столбиков с градиентом, фиксированным профилем и «дыханием»; энергия зависит от состояния (играет / пауза / нет трека).
- **Idle-состояние** (нет активной сессии): обложка-заглушка с жёлтой «Я», текст «Ничего не играет» / «Запустите Яндекс Музыку», приглушённый эквалайзер, неактивные prev/next. Поведение регулируется `showWhenIdle`.
- **Темы**: `dark` (по умолчанию, как в макете), `light` и `auto` (следует системной `SystemUsesLightTheme`). Цвета акцента и бренда настраиваются.
- **Привязка к панели задач**: виджет центрируется по высоте панели задач и прижимается к левому краю области уведомлений. Позиция области уведомлений и последней кнопки приложений определяется через UI Automation (с fallback на `TrayNotifyWnd`). Если Expanded не помещается между кнопками и треем, виджет временно выбирает Compact → Mini; если не помещается и Mini — скрывается. Учитываются DPI, смена разрешения, автозагрузка панели задач и перезапуск `explorer.exe`.
- **Автоскрытие**: при `ABS_AUTOHIDE`, полноэкранных приложениях/презентациях (`QUNS_BUSY`, `QUNS_RUNNING_D3D_FULL_SCREEN`, `QUNS_PRESENTATION_MODE`, отключается `autoHideOnFullscreen`), вертикальной панели задач или отсутствии панели задач.
- **Поверх других окон**: окно `WS_POPUP | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE`, не забирает фокус (`WM_MOUSEACTIVATE → MA_NOACTIVATE`); при появлении окна поверх виджета (но не меню/диалога) поднимается обратно.
- **Иконка в трее** и контекстное меню (правый клик по виджету открывает то же меню): «Режим» (Развёрнутый / Компактный / Мини), «Открыть Яндекс Музыку», «Открыть настройки» (запускает `notepad.exe` с файлом настроек), «Автозагрузка» (переключает `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\YandexWidget`), «Скрыть/Показать виджет», «Выход».
- **Настройки в JSON** с горячим перечитыванием: изменение файла применяется в течение ~1 с. При первом запуске файл создаётся со значениями по умолчанию.
- **Single instance**: повторный запуск завершается сразу (named mutex `Local\YandexWidget_AnotherVersion_SingleInstance`).

## Сборка

Требования:

- Windows 11 x64;
- Visual Studio 2026 (или 2022) с компонентом «C++» и Windows SDK 10.0.26100 (нужны заголовки C++/WinRT из `<SDK>\Include\<версия>\cppwinrt` — CMake находит их автоматически по `WindowsSdkDir`);
- CMake 3.24+ (идёт в составе Visual Studio).

### Ninja (рекомендуется)

Из командной строки Visual Studio (`x64 Native Tools Command Prompt for VS 2026`) или через `VsDevCmd.bat`:

```bat
call "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Готовый файл: `build\bin\Release\YandexWidget.exe` (рядом автоматически появляется папка `assets` с демо-обложками и иконками).

### Пресеты CMake

```powershell
cmake --preset ninja-release
cmake --build --preset ninja-release
# или Visual Studio-генератор:
cmake --preset vs2026-x64
cmake --build --preset vs2026-x64-release
```

Во втором случае exe окажется в `build-vs\bin\Release\YandexWidget.exe`.

## Запуск

Просто запустите `YandexWidget.exe`. При первом запуске создаётся `%APPDATA%\YandexWidget\settings.json`.

Отладочные ключи командной строки:

| Ключ | Назначение |
| --- | --- |
| `--demo` | Демо-режим без GSMTC: три локальные обложки из `assets\demo_cover_*.png`, треки «Midnight City / M83», «Instant Crush / Daft Punk», «Nightcall / Kavinsky», работают play/pause и prev/next. |
| `--idle` | Предпросмотр idle-состояния (без подключения к GSMTC): «Ничего не играет» / «Запустите Яндекс Музыку». |
| `--settings <путь>` | Использовать другой файл настроек (например, для экспериментов). |
| `--log [путь]` | Включить логирование в файл (`OutputDebugString` дублируется всегда). Без пути пишет в `%LOCALAPPDATA%\YandexWidget\widget.log`. Также можно задать переменную окружения `YANDEXWIDGET_LOG` (путь или `1`). |

Пример: `YandexWidget.exe --demo --settings C:\Temp\yw\settings.json --log C:\Temp\yw\widget.log`.

## Настройки

Файл: `%APPDATA%\YandexWidget\settings.json`. Формат — JSON-объект; неизвестные ключи игнорируются, отсутствующие берут значения по умолчанию, выход за диапазон обрезается. Файл перечитывается на лету (опрос mtime раз в секунду).

```json
{
  "accentColor": "#8B6CF6",
  "animationSpeed": 1,
  "animations": true,
  "autoHideOnFullscreen": true,
  "brandColor": "#FFDB4D",
  "expandedWidth": 660,
  "layout": "expanded",
  "offsetFromTray": 8,
  "panelOpacity": 0.94,
  "rememberLayout": true,
  "showBrand": true,
  "showWaveform": true,
  "showWhenIdle": true,
  "theme": "dark",
  "trayIcon": true,
  "verticalMargin": 2
}
```

| Ключ | Тип | По умолчанию | Описание |
| --- | --- | --- | --- |
| `theme` | string | `"dark"` | `dark`, `light` или `auto` (по системной теме `SystemUsesLightTheme`). |
| `accentColor` | string | `"#8B6CF6"` | Цвет эквалайзера (`#RRGGBB`); верхние столбики светлее. |
| `brandColor` | string | `"#FFDB4D"` | Цвет бренда «Яндекс Музыка». |
| `panelOpacity` | number | `0.94` | Непрозрачность панели, 0.50–1.00. |
| `expandedWidth` | int | `660` | Ширина развёрнутого режима в DIP, 580–900. |
| `showWaveform` | bool | `true` | Показывать эквалайзер в Expanded. |
| `showBrand` | bool | `true` | Показывать бренд «Яндекс Музыка» в Expanded. |
| `layout` | string | `"expanded"` | Предпочитаемый режим: `expanded`, `compact`, `mini`. |
| `rememberLayout` | bool | `true` | Сохранять режим, выбранный шевроном или через меню, в поле `layout`. При `false` выбор действует до перезапуска, после чего снова используется `layout` из файла. |
| `animations` | bool | `true` | Плавные анимации (ширина, hover/press, crossfade, эквалайзер). При `false` всё мгновенно. |
| `animationSpeed` | number | `1.0` | Множитель скорости анимаций, 0.25–3.0. |
| `offsetFromTray` | int | `8` | Отступ правого края виджета от области уведомлений, DIP (0–64). |
| `verticalMargin` | int | `2` | Вертикальный отступ от краёв панели задач, DIP (0–8); высота виджета = высота панели задач − 2 × margin. |
| `autoHideOnFullscreen` | bool | `true` | Скрывать виджет в полноэкранных приложениях, презентациях и режиме «Не беспокоить». |
| `showWhenIdle` | bool | `true` | Показывать виджет, когда нет активного трека. |
| `trayIcon` | bool | `true` | Показывать иконку в области уведомлений. |

## Структура проекта

```
src/
  main.cpp          wWinMain
  App.h/.cpp        окно, цикл сообщений, рендер в layered window, ввод, режимы, трей, меню, настройки
  Renderer.h/.cpp   Direct2D/DirectWrite/WIC-рендерер: панель, обложка, эквалайзер, бренд, кнопки, иконки, текст
  MediaService.*    MTA-поток GSMTC: сессия Яндекс Музыки, метаданные, обложка, команды
  Taskbar.h/.cpp    геометрия панели задач и occupancy (UI Automation), тема, лаунчер Яндекс Музыки, автозагрузка
  Layout.h/.cpp     раскладка элементов для Expanded/Compact/Mini и интерполяция по modeMix
  Animation.*       Tween/Spring/ButtonAnimation/эквалайзер
  Theme.h/.cpp      палитры dark/light, разбор цветов
  Settings.*        загрузка/сохранение/валидация JSON-настроек
  Json.*            минимальный JSON-парсер и сериализатор
  Log.*, Util.*     логирование и вспомогательные функции
assets/             app.ico, app_icon.png, demo_cover_1..3.png
app.rc, app.manifest  иконка, версия, манифест (PerMonitorV2, supportedOS, longPathAware)
CMakeLists.txt, CMakePresets.json
```

## Как это работает

- **Рендеринг**: WIC-битмап-таргет (32bpp PBGRA) → `ID2D1RenderTarget`; пиксели копируются в 32-битный DIB и выводятся через `UpdateLayeredWindow(ULW_ALPHA)`. Так получается попиксельная прозрачность (скруглённые углы, мягкие тени/подсветка), а окно не участвует в Alt+Tab и не забирает фокус.
- **Анимации**: собственный таймер 15 мс включается только пока есть активная анимация (или эквалайзер «дышит» при воспроизведении) и останавливается, когда всё успокоилось. Обновление экрана идёт только по мере необходимости.
- **Медиа**: отдельный MTA-поток с C++/WinRT опрашивает `GlobalSystemMediaTransportControlsSessionManager` (≈380 мс при активном треке, ≈900 мс в idle, плюс немедленный опрос после команды). Сессия выбирается по `SourceAppUserModelId`, содержащему `yandex` и `music` (эталон — `ru.yandex.desktop.music`). Снимки передаются в UI-поток через `PostMessage` (владение `std::unique_ptr`). Обложка читается из `MediaProperties.Thumbnail()` (ограничение 12 МБ) и декодируется на UI-потоке.
- **Область уведомлений**: фоновый поток с UI Automation находит кнопки панели задач, берёт `AutomationId == "SystemTrayIcon"` как трей (минимальный `left`) и остальные кнопки как приложения (максимальный `right`); при неудаче используется `TrayNotifyWnd`.
- **Запуск Яндекс Музыки**: если процесс уже запущен (имя содержит `Yandex`+`Music` или `Яндекс`+`Музыка`, исключая `widget`), находится и активируется его главное окно; иначе запускается самый крупный `.exe` из `%LOCALAPPDATA%\Programs\YandexMusic` (кроме `Uninstall*`), а в крайнем случае — `explorer.exe shell:AppsFolder\ru.yandex.desktop.music`.

## Примечания

- Название сервиса и логотип адаптированы под Яндекс Музыку (жёлтый `#FFDB4D`), макет и композиция повторяют приложенный референс.
- Для сборки не требуются NuGet-пакеты: используются только заголовки C++/WinRT из Windows SDK.
- Папка `YandexWidget_AnotherVersion\` и файл `YandexWidget_AnotherVersion.slnx` в корне — старый boilerplate-проект Visual Studio, к текущей сборке отношения не имеют.
