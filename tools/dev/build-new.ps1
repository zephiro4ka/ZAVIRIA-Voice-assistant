# Сборка Qt-версии и установка в «C:\ZAVIRIA\Новая версия».
# Если программа открыта — закрывается обычным выходом (ZAVIRIA.exe --quit, как «Выход» в трее), старый exe не хранится.
# Установленную копию %LOCALAPPDATA%\ZAVIRIA не трогает.
param([switch]$NoBuild, [switch]$NoStart)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$build = Join-Path $env:LOCALAPPDATA 'ZaviriaBuild\qt'
$bin = Join-Path $build 'bin'
$dest = 'C:\ZAVIRIA\Новая версия'

if (-not $NoBuild) {
    # ninja иногда не видит правку шейдера — пересобираем .qsb всегда, он один и быстрый
    Remove-Item (Join-Path $build '.qsb') -Recurse -Force -ErrorAction SilentlyContinue
    & cmd /c "`"$root\tools\dev\qt-env.cmd`" cmake --build `"$build`""
    if ($LASTEXITCODE -ne 0) { throw "сборка не удалась ($LASTEXITCODE)" }
}

$exe = Join-Path $dest 'ZAVIRIA.exe'
function Get-Running { Get-Process -Name ZAVIRIA -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } }

$wasRunning = [bool](Get-Running)
if ($wasRunning) {
    Write-Host 'ZAVIRIA открыта — закрываю обычным выходом'
    Start-Process -FilePath $exe -ArgumentList '--quit' -Wait
    $deadline = (Get-Date).AddSeconds(15)
    while ((Get-Running) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 250 }
}

# занятый exe (старая сборка не знает --quit или зависла) нельзя перезаписать, но можно переименовать
$stale = $null
if (Get-Running) {
    $stale = Join-Path $dest ('ZAVIRIA.stuck-' + (Get-Date -Format 'HHmmss') + '.exe')
    Rename-Item -LiteralPath $exe -NewName (Split-Path -Leaf $stale)
    Write-Warning 'старая копия не закрылась — exe переименован, она уйдёт после выхода или перезагрузки'
}

Copy-Item -LiteralPath (Join-Path $bin 'ZAVIRIA.exe') -Destination $exe -Force
# всё остальное из сборки (DLL, плагины, qml, шрифты), кроме тестовых данных и уже разложенного runtime
$skip = 'ZAVIRIA.exe', 'zaviria.ini', 'data', 'logs', 'runtime', 'qt.conf'
Get-ChildItem -LiteralPath $bin -Force | Where-Object { $skip -notcontains $_.Name -and $_.Name -notmatch '^nd\d*$' } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $dest -Recurse -Force }
& (Join-Path $PSScriptRoot 'layout.ps1') -Dir $dest
# прошлые копии больше не нужны (его решение 03.12); занятые пропускаем
Get-ChildItem -LiteralPath $dest -Filter 'ZAVIRIA.*.exe' | Where-Object { $_.FullName -ne $stale } |
    ForEach-Object { try { Remove-Item -LiteralPath $_.FullName -Force } catch {} }

Write-Host "установлено: $exe"
if ($wasRunning -and -not $NoStart -and -not $stale) { Start-Process -FilePath $exe; Write-Host 'запущена заново' }
