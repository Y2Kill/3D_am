# Test B2 runs: model, args. Unload all, load one, run vision.py.
$lms = if ($env:LMS_EXE) { $env:LMS_EXE } else { "lms" }
$py = if ($env:S8_PYTHON) { $env:S8_PYTHON } else { "python" }
$env:PYTHONIOENCODING = "utf-8"
Set-Location $PSScriptRoot
$runs = @(
    @("qwen_qwen3.5-4b", @()),
    @("qwen_qwen3.5-4b", @("--with-text", "--gold-only")),
    @("qwen/qwen3.5-9b", @("--gold-only")),
    @("gemma-3-12b-it", @("--gold-only"))
)
$loaded = ""
foreach ($r in $runs) {
    $m = $r[0]
    if ($m -ne $loaded) {
        & $lms unload --all 2>&1 | Out-Null
        & $lms load $m --context-length 8192 -y 2>&1 | Out-Null
        $loaded = $m
    }
    "=== $m $($r[1] -join ' ')  vram=$((nvidia-smi --query-gpu=memory.used --format=csv,noheader).Trim())"
    & $py vision.py $m @($r[1]) 2>&1 | Select-Object -Last 3
}
& $lms unload --all 2>&1 | Out-Null
