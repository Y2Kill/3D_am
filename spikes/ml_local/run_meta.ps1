# Runs test A for each model: unload all, load one, run meta.py, record VRAM.
param([string[]]$Models = @("nvidia/nemotron-3-nano-4b", "qwen/qwen3.5-9b", "gemma-3-12b-it"))
$lms = if ($env:LMS_EXE) { $env:LMS_EXE } else { "lms" }
$py = if ($env:S8_PYTHON) { $env:S8_PYTHON } else { "python" }
$env:PYTHONIOENCODING = "utf-8"
Set-Location $PSScriptRoot
foreach ($m in $Models) {
    & $lms unload --all 2>&1 | Out-Null
    $t0 = Get-Date
    & $lms load $m --context-length 4096 -y 2>&1 | Out-Null
    $load = [int]((Get-Date) - $t0).TotalSeconds
    $vram = (nvidia-smi --query-gpu=memory.used --format=csv,noheader).Trim()
    "=== $m  load=${load}s  vram=$vram"
    & $py meta.py $m 2>&1 | Select-Object -Last 4
}
