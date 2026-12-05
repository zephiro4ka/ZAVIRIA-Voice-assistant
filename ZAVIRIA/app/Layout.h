#pragma once
// Порядок в папке программы: сверху только ZAVIRIA.exe и zaviria.ini, личное — в data, журналы — в logs,
// библиотеки — в runtime. Migrate переносит файлы прошлых версий; зовётся первым делом при запуске.

namespace Layout {
    void Migrate();
    void FixIniSections();   // старое имя главного раздела настроек → [app]
}
