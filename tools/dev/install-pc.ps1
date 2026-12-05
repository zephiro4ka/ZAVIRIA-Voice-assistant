# Собрать ZAVIRIA (интерфейс на Qt Quick, CMake + Ninja) и, по ключу -Install, поставить в установленную копию.
# Запуск: pwsh -File tools\dev\install-pc.ps1            — только собрать (exe и библиотеки Qt — в %LOCALAPPDATA%\ZaviriaBuild\qt\bin)
#         pwsh -File tools\dev\install-pc.ps1 -Install   — собрать, закрыть установленную ZAVIRIA, заменить файлы, запустить
# Qt-версию в установленную копию ставить только по слову владельца.
# Сборка идёт через ASCII-ссылку %LOCALAPPDATA%\ZaviriaBuild\src → папка проекта: инструменты Qt (qmlimportscanner)
# не понимают кириллицу в пути.
param([switch]$Install, [switch]$Clean)
$root = Split-Path (Split-Path $PSScriptRoot)
$work = "$env:LOCALAPPDATA\ZaviriaBuild"
$src = "$work\src"
$build = "$work\qt"
$bin = "$build\bin"
$app = "$env:LOCALAPPDATA\ZAVIRIA"
$envCmd = "$root\tools\dev\qt-env.cmd"

New-Item -ItemType Directory -Force $work | Out-Null
if (-not (Test-Path $src)) { New-Item -ItemType Junction -Path $src -Target $root | Out-Null }
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }

if (-not (Test-Path "$build\build.ninja")) {
    $out = cmd /c "`"$envCmd`" cmake -S `"$src\ZAVIRIA`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=Release" 2>&1
    if ($LASTEXITCODE -ne 0) { $out | Select-Object -Last 20; 'НАСТРОЙКА CMAKE НЕ ПРОШЛА'; exit 1 }
}
$out = cmd /c "`"$envCmd`" cmake --build `"$build`"" 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Select-String ' error |error:|LNK' | Select-Object -First 15 | ForEach-Object { $_.Line }
    'СБОРКА НЕ ПРОШЛА — установленная ZAVIRIA не тронута'
    exit 1
}
$out = cmd /c "`"$envCmd`" windeployqt --release --qmldir `"$src\ZAVIRIA\qml`" --no-translations --no-system-d3d-compiler --no-opengl-sw `"$bin\ZAVIRIA.exe`"" 2>&1
if ($LASTEXITCODE -ne 0) { $out | Select-Object -Last 10; 'WINDEPLOYQT НЕ ПРОШЁЛ'; exit 1 }
Remove-Item "$bin\vc_redist.x64.exe" -Force -ErrorAction SilentlyContinue
'сборка: ок — ' + $bin
if (-not $Install) { exit 0 }

# сначала просим программу дописать настройки (иначе изменения последней секунды пропадут), потом закрываем
Add-Type -Namespace Zav -Name Win -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern uint RegisterWindowMessageW(string name);
[DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr r);
'@ -ErrorAction SilentlyContinue
$main = [Zav.Win]::FindWindowW('ZaviriaWindow', $null)
if ($main -ne [IntPtr]::Zero) { $r = [IntPtr]::Zero; [void][Zav.Win]::SendMessageTimeoutW($main, [Zav.Win]::RegisterWindowMessageW('ZAVIRIA.SaveNow'), [IntPtr]::Zero, [IntPtr]::Zero, 2, 3000, [ref]$r) }
Get-Process ZAVIRIA -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$app*" } | Stop-Process -Force
Start-Sleep 2

# всё из папки сборки, кроме личных файлов (настройки, сценарии, пульт, журнал, чаты) — их в сборке нет, но на всякий случай
$skip = @('zaviria.ini', 'scenarios.json', 'pult.json', 'pie.json', 'zaviria.log')
try {
    Get-ChildItem $bin | Where-Object { $skip -notcontains $_.Name -and $_.Name -ne 'chats' } |
        Copy-Item -Destination $app -Recurse -Force -ErrorAction Stop
}
catch { 'НЕ ЗАМЕНИЛА файлы — занято (зависшая копия?): ' + $_.Exception.Message; exit 2 }
if ((Get-Item "$app\ZAVIRIA.exe").Length -ne (Get-Item "$bin\ZAVIRIA.exe").Length) { 'НЕ ЗАМЕНИЛА ZAVIRIA.exe — размер не совпал'; exit 2 }
# страж глубокого управления процессами (собирается старым проектом guard\ZaviriaGuard.vcxproj)
Copy-Item "$root\ZAVIRIA\x64\Release\ZaviriaGuard.exe" "$app\ZaviriaGuard.exe" -Force -ErrorAction SilentlyContinue
$p = Start-Process "$app\ZAVIRIA.exe" -WorkingDirectory $app -PassThru
Start-Sleep 6
'установлено, ZAVIRIA запущена: ' + (-not $p.HasExited)
