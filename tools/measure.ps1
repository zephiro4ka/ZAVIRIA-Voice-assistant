# Замер для «минимальных требований» на сайте (Windows): память и процессор ZAVIRIA вместе с её помощниками,
# видеопамять, место на диске. Запуск: powershell -ExecutionPolicy Bypass -File tools\measure.ps1 [-Seconds 120]
# Пока идёт замер — пользуйся программой как обычно (музыка, разговор с Ави), чтобы попали и пики.
param([int]$Seconds = 120)
$ErrorActionPreference = 'Stop'
$main = Get-Process -Name ZAVIRIA -ErrorAction SilentlyContinue | Sort-Object StartTime | Select-Object -First 1
if (-not $main) { Write-Error 'ZAVIRIA не запущена'; exit 1 }
$dir = Split-Path $main.Path
$cores = [Environment]::ProcessorCount

function Tree([int]$id) {
    $all = Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId
    $ids = @($id); $i = 0
    while ($i -lt $ids.Count) { $ids += @($all | Where-Object { $_.ParentProcessId -eq $ids[$i] } | ForEach-Object { [int]$_.ProcessId }); $i++ }
    $ids
}
function Sample {
    $ps = Tree $main.Id | ForEach-Object { Get-Process -Id $_ -ErrorAction SilentlyContinue }
    [pscustomobject]@{ Ws = ($ps | Measure-Object WorkingSet64 -Sum).Sum; Own = (Get-Process -Id $main.Id).WorkingSet64
                       Cpu = ($ps | ForEach-Object { $_.TotalProcessorTime.TotalMilliseconds } | Measure-Object -Sum).Sum; Ids = $ps.Id }
}
function Vram($ids) {
    try {
        $c = Get-Counter '\GPU Process Memory(*)\Dedicated Usage' -ErrorAction Stop
        ($c.CounterSamples | Where-Object { $p = [regex]::Match($_.InstanceName, 'pid_(\d+)').Groups[1].Value; $ids -contains [int]$p } |
            Measure-Object CookedValue -Sum).Sum / 1MB
    } catch { 0 }
}

Write-Host "Замер $Seconds с, процесс $($main.Id) ($($main.Path))…"
$prev = Sample; $t0 = Get-Date
$sumW = 0.0; $maxW = 0.0; $sumO = 0.0; $maxO = 0.0; $sumC = 0.0; $maxC = 0.0; $maxV = 0.0; $n = 0 # дробные: на гигабайтах Int32 переполняется
for ($i = 0; $i -lt $Seconds; $i++) {
    Start-Sleep -Seconds 1
    if (-not (Get-Process -Id $main.Id -ErrorAction SilentlyContinue)) { Write-Warning 'Программа закрылась — замер прерван'; break }
    $s = Sample; $t = Get-Date
    $c = ($s.Cpu - $prev.Cpu) / (($t - $t0).TotalMilliseconds * $cores) * 100
    $prev = $s; $t0 = $t
    $v = Vram $s.Ids
    $sumW += $s.Ws; $maxW = [Math]::Max($maxW, $s.Ws); $sumO += $s.Own; $maxO = [Math]::Max($maxO, $s.Own)
    $sumC += [Math]::Max(0, $c); $maxC = [Math]::Max($maxC, $c); $maxV = [Math]::Max($maxV, $v); $n++
}
if ($n -eq 0) { exit 1 }
$disk = (Get-ChildItem $dir -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum / 1MB
$models = (Get-ChildItem (Join-Path $dir 'models') -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum / 1MB
$os = Get-CimInstance Win32_OperatingSystem; $cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name
$gpu = (Get-CimInstance Win32_VideoController | Select-Object -ExpandProperty Name) -join ', '
@"

## Замер ZAVIRIA на Windows ($(Get-Date -Format yyyy-MM-dd))
Система: $($os.Caption) $($os.Version)
Процессор: $cpu ($cores потоков)
ОЗУ всего: $([int]($os.TotalVisibleMemorySize / 1024)) МБ; видеокарта: $gpu

| Что | В среднем | Пик |
|---|---|---|
| Память: сама программа | $([int]($sumO / $n / 1MB)) МБ | $([int]($maxO / 1MB)) МБ |
| Память: вместе с нейросетью и голосом | $([int]($sumW / $n / 1MB)) МБ | $([int]($maxW / 1MB)) МБ |
| Процессор (от всего) | $('{0:N2}' -f ($sumC / $n))% | $('{0:N2}' -f $maxC)% |
| Видеопамять | — | $([int]$maxV) МБ |
| Место на диске (с моделями) | $([int]$disk) МБ | модели: $([int]$models) МБ |
"@
