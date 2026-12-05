# Раскладка папки программы: сверху ZAVIRIA.exe и zaviria.ini, остальное — в runtime, data, logs, models.
# Библиотеки Qt лежат в runtime: exe находит их по манифесту частной сборки runtime\runtime.manifest
# (его надо пересоздавать при каждом изменении набора DLL — этот скрипт так и делает).
# Личное (настройки, сценарии, чаты) переносит сама программа при запуске (Layout::Migrate).
param([Parameter(Mandatory)][string]$Dir)
$ErrorActionPreference = 'Stop'
$Dir = (Resolve-Path -LiteralPath $Dir).Path
$rt = Join-Path $Dir 'runtime'
$plugins = Join-Path $rt 'plugins'
New-Item -ItemType Directory -Force $rt, $plugins | Out-Null

function Move-In([string]$name, [string]$to) {
    $src = Join-Path $Dir $name
    if (-not (Test-Path -LiteralPath $src)) { return }
    $dst = Join-Path $to $name
    if (Test-Path -LiteralPath $dst) {
        $item = Get-Item -LiteralPath $src -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { $item.Delete() }  # ссылку — только саму ссылку
        else { Remove-Item -LiteralPath $dst -Recurse -Force; Move-Item -LiteralPath $src -Destination $to }
        return
    }
    Move-Item -LiteralPath $src -Destination $to
}

# не нужны: ONNX Runtime (голос Supertonic убран), компилятор шейдеров D3D12 (у нас D3D11)
foreach ($f in 'onnxruntime.dll', 'onnxruntime_providers_shared.dll', 'dxcompiler.dll', 'dxil.dll') { Remove-Item -LiteralPath (Join-Path $Dir $f), (Join-Path $rt $f) -Force -ErrorAction SilentlyContinue }
Get-ChildItem -LiteralPath $Dir -Filter '*.dll' -File | ForEach-Object { Move-Item $_.FullName (Join-Path $rt $_.Name) -Force }
foreach ($p in 'platforms', 'imageformats', 'iconengines', 'generic', 'networkinformation', 'tls', 'styles', 'qmltooling') { Move-In $p $plugins }
foreach ($n in 'qml', 'llama.cpp', 'fonts', 'phone', 'third_party', 'cloudflared.exe', 'ZaviriaGuard.exe') { Move-In $n $rt }
Remove-Item -LiteralPath (Join-Path $Dir 'qt.conf') -Force -ErrorAction SilentlyContinue   # qt.conf вшит в exe
Remove-Item -LiteralPath (Join-Path $plugins 'qmltooling') -Recurse -Force -ErrorAction SilentlyContinue   # отладчик QML не нужен

$files = Get-ChildItem -LiteralPath $rt -Filter '*.dll' -File | Sort-Object Name | ForEach-Object { "  <file name=""$($_.Name)""/>" }
@"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity type="win32" name="runtime" version="1.0.0.0" processorArchitecture="amd64"/>
$($files -join "`r`n")
</assembly>
"@ | Set-Content -LiteralPath (Join-Path $rt 'runtime.manifest') -Encoding utf8
Write-Host "разложено: $Dir ($($files.Count) DLL в runtime)"
