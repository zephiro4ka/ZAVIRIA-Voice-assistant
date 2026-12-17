# Собирает готовую к скачиванию папку dist\ZAVIRIA (и архив dist\ZAVIRIA.zip) — без личных данных.
#   powershell -ExecutionPolicy Bypass -File tools\make-release.ps1               — только программа (~120 МБ)
#   powershell -ExecutionPolicy Bypass -File tools\make-release.ps1 -WithModels   — вместе с распознаванием речи (~0,6 ГБ)
#   -Installer — ещё и установщик dist\ZAVIRIA-Setup-<версия>.exe (нужен Inno Setup)
param([switch]$WithModels, [switch]$NoBuild, [switch]$Installer)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$project = Join-Path $root 'ZAVIRIA'
$build = Join-Path $root 'build'
$dist = Join-Path $root 'dist\ZAVIRIA'
$qtEnv = Join-Path $root 'tools\dev\qt-env.cmd'
$version = [regex]::Match((Get-Content (Join-Path $project 'app\Updater.h') -Raw), 'kVersion = "([^"]+)"').Groups[1].Value
if (-not $version) { throw 'Не нашла версию в app\Updater.h' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild -property installationPath | Select-Object -First 1
$msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'Не нашла MSBuild — установи Visual Studio с «Разработкой классических приложений на C++»' }

if (-not $NoBuild) {
    if (-not (Test-Path (Join-Path $build 'build.ninja'))) {
        & cmd /c "`"$qtEnv`" cmake -S `"$project`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=Release"
        if ($LASTEXITCODE -ne 0) { throw 'Настройка CMake не прошла' }
    }
    & cmd /c "`"$qtEnv`" cmake --build `"$build`""
    if ($LASTEXITCODE -ne 0) { throw 'Сборка не удалась' }
    & $msbuild (Join-Path $project 'guard\ZaviriaGuard.vcxproj') /p:Configuration=Release /p:Platform=x64 /m /v:m /nologo
    if ($LASTEXITCODE -ne 0) { throw 'Страж ZaviriaGuard не собрался' }
}

if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

# сама программа и её библиотеки — личное (zaviria.ini, scenarios.json, журналы) НЕ копируем
Copy-Item (Join-Path $build 'bin\ZAVIRIA.exe') $dist
& cmd /c "`"$qtEnv`" windeployqt --release --qmldir `"$project\qml`" --no-translations --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime `"$dist\ZAVIRIA.exe`""
if ($LASTEXITCODE -ne 0) { throw 'windeployqt не прошёл' }
Copy-Item (Join-Path $project 'x64\Release\ZaviriaGuard.exe') $dist # страж глубокого управления процессами
Copy-Item (Join-Path $project 'third_party\llama.cpp') (Join-Path $dist 'llama.cpp') -Recurse
if (-not (Test-Path (Join-Path $dist 'llama.cpp\llama-server.exe'))) { throw 'Нет third_party\llama.cpp\llama-server.exe — в git его нет, положи рядом с VERSION.txt' }
Copy-Item (Join-Path $project 'fonts') (Join-Path $dist 'fonts') -Recurse

# библиотеки Visual C++ и загрузчик Vulkan: на чистом Windows их может не быть, а без них программа не запустится
$crt = Get-ChildItem (Join-Path $vs 'VC\Redist\MSVC\*\x64') -Directory | Where-Object { $_.Parent.Name -match '^\d+\.\d+' } | Sort-Object { [version]$_.Parent.Name } | Select-Object -Last 1
$crtFiles = Get-ChildItem (Join-Path $crt.FullName 'Microsoft.VC*.CRT\*.dll'), (Join-Path $crt.FullName 'Microsoft.VC*.OpenMP\vcomp140.dll')
foreach ($need in 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll', 'vcomp140.dll') { if ($crtFiles.Name -notcontains $need) { throw "Нет $need в $($crt.FullName)" } }
$crtFiles | Copy-Item -Destination $dist
foreach ($f in 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') { Copy-Item (Join-Path $dist $f) (Join-Path $dist 'llama.cpp') }
Copy-Item "$env:SystemRoot\System32\vulkan-1.dll" $dist

foreach ($server in 'espeech', 'chatterbox') {
    New-Item -ItemType Directory -Force (Join-Path $dist "third_party\$server") | Out-Null
    Copy-Item (Join-Path $project "third_party\$server\*.py") (Join-Path $dist "third_party\$server")
}
Copy-Item (Join-Path $root 'README.md'), (Join-Path $root 'LICENSE') $dist
# приложение для телефона — рядом с программой: бот пришлёт его по /apk, телефон обновится с ПК сам
$phone = Join-Path $project 'x64\Release\phone'
if (Test-Path (Join-Path $phone 'zaviria.apk')) { Copy-Item $phone (Join-Path $dist 'phone') -Recurse } else { Write-Warning 'Нет phone\zaviria.apk — сначала tools\dev\install-phone.ps1 -NoInstall' }

& (Join-Path $PSScriptRoot 'dev\layout.ps1') -Dir $dist

if ($WithModels) {
    New-Item -ItemType Directory -Force (Join-Path $dist 'models') | Out-Null
    Copy-Item (Join-Path $root 'models\ggml-small.bin') (Join-Path $dist 'models')
}

# на всякий случай: в папке не должно быть личного
$leaks = Get-ChildItem $dist -Recurse -Include 'zaviria.ini', 'scenarios.json', 'pult.json', 'pie.json', '*.log', 'devprobe.txt', 'tg-avatar.jpg'
if ($leaks) { $leaks | Remove-Item -Force; Write-Host "убрала личные файлы: $($leaks.Name -join ', ')" }

$zip = Join-Path $root 'dist\ZAVIRIA.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $dist -DestinationPath $zip
Write-Host "Готово: $zip ($([math]::Round((Get-Item $zip).Length / 1MB)) МБ)"

if ($Installer) {
    $iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $iscc) { throw 'Нужен Inno Setup: winget install JRSoftware.InnoSetup' }
    & $iscc /Q "/DAppVer=$version" (Join-Path $PSScriptRoot 'installer.iss')
    if ($LASTEXITCODE -ne 0) { throw 'Установщик не собрался' }
    # Красивое окно установщика: внутрь него вшивается собранный выше ZAVIRIA-Engine.exe
    & $msbuild (Join-Path $PSScriptRoot 'setup-ui\SetupUi.vcxproj') /t:Rebuild /p:Configuration=Release /p:Platform=x64 /m /v:m /nologo
    if ($LASTEXITCODE -ne 0) { throw 'Окно установщика не собралось' }
    $setup = Join-Path $root "dist\ZAVIRIA-Setup-$version.exe"
    Copy-Item (Join-Path $root 'dist\setup-build\ZAVIRIA-Setup.exe') $setup -Force
    Write-Host "Готово: $setup ($([math]::Round((Get-Item $setup).Length / 1MB)) МБ)"
}
