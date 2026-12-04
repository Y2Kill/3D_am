# Unattended S8 run: GPU re-measure on a quiet machine, hybrid, holdout gold, CPU-only variants.
# env: LMS_EXE, S8_PYTHON. Every step is independent: a failure is logged and the run goes on.
# usage: powershell -File run_night.ps1 [-DelayMinutes 150] [-Limit 4]   (-Limit = smoke test)
param([int]$DelayMinutes = 0, [int]$Limit = 0)

$ErrorActionPreference = "Continue"
$lms = if ($env:LMS_EXE) { $env:LMS_EXE } else { "lms" }
$py = if ($env:S8_PYTHON) { $env:S8_PYTHON } else { "python" }
Set-Location $PSScriptRoot
$env:PYTHONIOENCODING = "utf-8"
$env:HF_HUB_OFFLINE = "1"
if ($Limit -gt 0) { $env:S8_LIMIT = "$Limit" } else { Remove-Item Env:S8_LIMIT -ErrorAction SilentlyContinue }
$stamp = Get-Date -Format "yyyyMMdd_HHmm"
$root = Join-Path $PSScriptRoot ("_out\night_" + $stamp + $(if ($Limit) { "_smoke" } else { "" }))
New-Item -ItemType Directory -Force $root | Out-Null
$log = Join-Path $root "run.log"

# Keep the machine awake only while this process runs (no persistent power setting is changed).
Add-Type -Namespace S8 -Name Power -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint f);'

# Log writes to host and file, never to the pipeline (functions return pipeline output).
function Log($m) { $l = "{0:HH:mm:ss} {1}" -f (Get-Date), $m; Add-Content -Path $log -Value $l -Encoding utf8; Write-Host $l }

function Log-Load {
    # CPU load from process CPU-time deltas over 2 s (perf counters are localized/unavailable here).
    try {
        $a = @{}; Get-Process | ForEach-Object { if ($_.CPU) { $a[$_.Id] = $_.CPU } }
        Start-Sleep 2
        $d = Get-Process | Where-Object { $_.CPU -and $a.ContainsKey($_.Id) } |
            Select-Object Name, @{n = "d"; e = { $_.CPU - $a[$_.Id] } }
        $cores = [Environment]::ProcessorCount
        $cpu = [int](100 * ($d | Measure-Object d -Sum).Sum / (2 * $cores))
        $top = ($d | Sort-Object d -Descending | Select-Object -First 3 | ForEach-Object { "{0}:{1:N0}%" -f $_.Name, (100 * $_.d / (2 * $cores)) }) -join " "
        $free = [math]::Round((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 1MB, 1)
        Log "  background: cpu=$cpu% top=[$top] free_ram=${free}GB vram=$((nvidia-smi --query-gpu=memory.used --format=csv,noheader).Trim())"
    } catch { Log "  background: n/a ($_)" }
}

function Load-Model($key, $ctx, $gpu) {
    & $lms unload --all 2>&1 | Out-Null
    Start-Sleep 3
    $a = @("load", $key, "-y")
    if ($ctx) { $a += @("--context-length", "$ctx") }
    if ($gpu) { $a += @("--gpu", $gpu) }
    $t0 = Get-Date
    & $lms @a 2>&1 | Out-Null
    $ok = $LASTEXITCODE -eq 0
    Log ("  load {0} gpu={1} ok={2} {3:N0}s vram={4}" -f $key, $(if ($gpu) { $gpu } else { "auto" }), $ok, ((Get-Date) - $t0).TotalSeconds, (nvidia-smi --query-gpu=memory.used --format=csv,noheader).Trim())
    return $ok
}

function Step($name, $outDir, $gold, [scriptblock]$body) {
    $env:S8_OUT = $outDir
    $env:S8_GOLD = $gold
    New-Item -ItemType Directory -Force $outDir | Out-Null
    Log "=== $name (out=$(Split-Path $outDir -Leaf), gold=$gold)"
    Log-Load
    $smiLog = Join-Path $outDir ("vram_" + ($name -replace '[^\w.-]', '_') + ".csv")
    # nvidia-smi -f buffers and loses data when stopped; sample from a job instead.
    $smi = Start-Job { param($f) while ($true) { nvidia-smi --query-gpu=memory.used --format=csv,noheader,nounits | Add-Content $f; Start-Sleep 1 } } -ArgumentList $smiLog
    $t0 = Get-Date
    $stepOut = Join-Path $outDir ("out_" + ($name -replace '[^\w.-]', '_') + ".txt")
    try { & $body 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath $stepOut | Select-Object -Last 3 | ForEach-Object { Log "  $_" } }
    catch { Log "  FAILED: $_" }
    Stop-Job $smi; Remove-Job $smi
    $peak = (Get-Content $smiLog -ErrorAction SilentlyContinue | ForEach-Object { [int]$_ } | Measure-Object -Maximum).Maximum
    Log ("  done in {0:N0}s, vram_peak={1} MiB" -f ((Get-Date) - $t0).TotalSeconds, $peak)
}

if ($DelayMinutes -gt 0) { Log "waiting $DelayMinutes min"; Start-Sleep -Seconds ($DelayMinutes * 60) }
[S8.Power]::SetThreadExecutionState([uint32]"0x80000001") | Out-Null  # ES_CONTINUOUS | ES_SYSTEM_REQUIRED
Log "start; limit=$Limit; sevenzip=$(if ($env:SEVENZIP) { 'set' } else { 'PATH' })"
& $lms server start 2>&1 | Out-Null

$gpu = Join-Path $root "gpu"
$cpu = Join-Path $root "cpu"
$text4b = "qwen/qwen3-4b-2507"
$metaModels = @($text4b, "nvidia/nemotron-3-nano-4b", "qwen/qwen3.5-9b", "gemma-3-12b-it")

# ---- GPU (default LM Studio placement, as in the day runs), all 80 labelled assets ----
Step "rules" $gpu "all" { & $py rules.py; & $py report.py }
Step "siglip_gpu" $gpu "all" { $env:S8_DEVICE = "cuda"; & $py siglip_tags.py }
foreach ($m in $metaModels) {
    Step "meta_gpu $m" $gpu "all" { if (Load-Model $m 4096 $null) { & $py meta.py $m; & $py nlq.py $m } }
}
Step "vision_gpu qwen3.5-4b+text" $gpu "all" {
    if (Load-Model "qwen_qwen3.5-4b" 8192 $null) { & $py vision.py "qwen_qwen3.5-4b" --with-text --gold-only; & $py ocr.py "qwen_qwen3.5-4b"; & $py mismatch.py judge "qwen_qwen3.5-4b" }
}
Step "ocr_gpu qwen3.5-9b (dev 40)" $gpu "dev" {
    if (Load-Model "qwen/qwen3.5-9b" 8192 $null) { & $py ocr.py "qwen/qwen3.5-9b" }
}
foreach ($e in @("text-embedding-nomic-embed-text-v2-moe", "text-embedding-qwen3-embedding-8b")) {
    Step "search_gpu $e" $gpu "all" {
        if (Load-Model $e $null $null) {
            & $py search.py $e
            & $py search.py $e (Join-Path $gpu "vision_qwen_qwen3.5-4b_text.jsonl")
        }
    }
}
foreach ($m in $metaModels) {
    Step "hybrid_gpu $m" $gpu "all" {
        & $py hybrid.py (Join-Path $gpu ("meta_" + ($m -replace '/', '_') + ".jsonl")) --kind (Join-Path $gpu "siglip.jsonl") --kind (Join-Path $gpu "vision_qwen_qwen3.5-4b_text.jsonl")
    }
}

Step "siglip_search_gpu" $gpu "all" {
    & $lms unload --all 2>&1 | Out-Null
    $env:S8_DEVICE = "cuda"
    & $py siglip_search.py
    foreach ($m in $metaModels) { & $py siglip_search.py (Join-Path $gpu ("nlq_" + ($m -replace '/', '_') + ".jsonl")) }
}
Step "mismatch_gpu (archive images, thumbnails to _data/review)" $gpu "all" {
    & $lms unload --all 2>&1 | Out-Null
    $env:S8_DEVICE = "cuda"
    & $py mismatch.py embed
    & $py mismatch.py score (Join-Path $gpu "ocr_qwen_qwen3.5-4b.jsonl")
    & $py mismatch_report.py
}

# ---- CPU only (--gpu off): what works without a graphics card ----
Step "siglip_cpu" $cpu "all" { $env:S8_DEVICE = "cpu"; & $py siglip_tags.py }
Step "meta_cpu qwen3-4b" $cpu "all" { if (Load-Model $text4b 4096 "off") { & $py meta.py $text4b; & $py nlq.py $text4b } }
Step "siglip_search_cpu" $cpu "all" {
    & $lms unload --all 2>&1 | Out-Null
    $env:S8_DEVICE = "cpu"
    & $py siglip_search.py (Join-Path $cpu "nlq_qwen_qwen3-4b-2507.jsonl")
}
Step "search_cpu nomic" $cpu "all" {
    if (Load-Model "text-embedding-nomic-embed-text-v2-moe" $null "off") { & $py search.py "text-embedding-nomic-embed-text-v2-moe" }
}
Step "hybrid_cpu qwen3-4b" $cpu "all" {
    & $py hybrid.py (Join-Path $cpu "meta_qwen_qwen3-4b-2507.jsonl") --kind (Join-Path $cpu "siglip.jsonl")
}
Step "vision_cpu qwen3.5-4b+text (dev 40)" $cpu "dev" {
    if (Load-Model "qwen_qwen3.5-4b" 8192 "off") { & $py vision.py "qwen_qwen3.5-4b" --with-text --gold-only }
}
Step "meta_cpu qwen3.5-9b (dev 40)" $cpu "dev" { if (Load-Model "qwen/qwen3.5-9b" 4096 "off") { & $py meta.py "qwen/qwen3.5-9b" } }
Step "search_cpu qwen3-embedding-8b" $cpu "all" {
    if (Load-Model "text-embedding-qwen3-embedding-8b" $null "off") { & $py search.py "text-embedding-qwen3-embedding-8b" }
}

# ---- summaries ----
foreach ($d in @($gpu, $cpu)) {
    $env:S8_OUT = $d; $env:S8_GOLD = "all"
    & $py report.py 2>&1 | Out-File -Encoding utf8 (Join-Path $d "report.txt")
}
& $lms unload --all 2>&1 | Out-Null
[S8.Power]::SetThreadExecutionState([uint32]"0x80000000") | Out-Null
Log "finished"
