# Технический выбор и лицензии

Проверено 8 декабря 2026 года по официальным страницам проектов.

| Компонент | Проверенная актуальность | Лицензия | Роль |
|---|---|---|---|
| Qt 6.12 LTS (актуальное исправление: 6.12.1 на странице релизов) | Ветка 6.12 указана как LTS; минимальная заявленная совместимость каркаса — Qt 6.8 | GPLv3 доступна; условия конкретных модулей нужно проверять отдельно | Кроссплатформенный UI и XML |
| libzip 1.12.1 | Последний релиз на странице новостей libzip | BSD-3-Clause | Чтение ZIP контейнера EPUB |
| CMake 4.3.4 | Релиз от 26 июня 2026 на официальном форуме CMake | BSD-3-Clause | Сборка |
| C++20 | Стандарт языка | Без отдельной библиотечной лицензии | Язык проекта |

Qt и GPLv3 совместимы, потому что Qt предлагает GPLv3-распространение. BSD-3-Clause совместима с GPLv3 при сохранении уведомлений и соблюдении условий лицензии. Проект пока не использует встроенную копию libzip: зависимость должна устанавливаться отдельно.

## Ограничения выбора

- Не включать Qt WebEngine в MVP: он увеличивает размер/сложность поставки и требует отдельной проверки состава лицензий Chromium и лицензирования Qt WebEngine.
- Для публикации бинарных сборок нужно включать соответствующие тексты лицензий и уведомления зависимостей.
- Минимальные версии в CMake — пороги API, а не утверждение, что это последние версии.
- Совместимость с GPL-3.0 не заменяет юридический аудит сборки и комплекта поставки.

## Первичные источники

- [Qt 6.12 release notes](https://doc.qt.io/qt-6/qt-releases.html)
- [Qt licensing, Qt 6.10 documentation](https://doc.qt.io/qt-6.10/licensing.html)
- [Qt GPL obligations](https://www.qt.io/development/open-source-lgpl-obligations)
- [libzip release news](https://libzip.org/news/)
- [libzip GitHub repository and LICENSE](https://github.com/nih-at/libzip)
- [CMake announcements](https://discourse.cmake.org/c/announcements/8)
- [GNU GPLv3 compatibility FAQ](https://www.gnu.org/licenses/gpl-faq.html#WhatDoesCompatMean)

