# S10 Windows measurements. Run through win_run.cmd to initialize MSVC.
param(
    [Parameter(Mandatory=$true)]
    [ValidateSet('a-cold','a-warm','b-bootstrap','b-install','b-extra','b','deploy-a','deploy-b','verify-a','verify-b','verify-a-build','linguist-a','linguist-b','imports-a','mapping-a','mapping-b','oss-a','oss-b','verify-oss-a','verify-oss-b')][string]$Phase,
    [int]$Jobs = 12,
    [ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$RunName = 'w2',
    [ValidatePattern('^https://')][string]$QtMirror = 'https://qt.mirror.constant.com/'
)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$source = Join-Path $project 'spikes/s10'
$cache = [IO.Path]::GetFullPath((Join-Path $project ".cache/s10/$RunName"))
[IO.Directory]::CreateDirectory($cache) | Out-Null
Set-Location -LiteralPath $project
$env:VCPKG_ROOT = Join-Path $project '.cache/vcpkg'
$env:VCPKG_DISABLE_METRICS = '1'
$env:VCPKG_MAX_CONCURRENCY = "$Jobs"
$env:CMAKE_BUILD_PARALLEL_LEVEL = "$Jobs"
$env:VCPKG_DOWNLOADS = Join-Path $cache 'windows-downloads'
$env:VCPKG_REGISTRIES_CACHE = Join-Path $cache 'windows-registries'
$binaryCache = Join-Path $cache 'windows-vcpkg-bin'
$env:VCPKG_DEFAULT_BINARY_CACHE = $binaryCache
$env:VCPKG_BINARY_SOURCES = "clear;files,$binaryCache,readwrite"
$env:X_VCPKG_ASSET_SOURCES = 'clear'
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:PIP_CACHE_DIR = Join-Path $cache 'pip-cache'
$env:PIP_DISABLE_PIP_VERSION_CHECK = '1'
foreach ($path in @($env:VCPKG_DOWNLOADS,$env:VCPKG_REGISTRIES_CACHE,$binaryCache)) {
    [IO.Directory]::CreateDirectory($path) | Out-Null
}
$utf8 = New-Object Text.UTF8Encoding($false)
function Save-Json($Path, $Value) {
    [IO.File]::WriteAllText($Path, ($Value | ConvertTo-Json -Depth 15) + "`n", $utf8)
}
function Measure-Command([string]$Tag, [string]$Executable, [string[]]$Arguments) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    # Windows PowerShell wraps native stderr in ErrorRecords. Keep CMake's full
    # diagnostics and use the actual exit code instead of stopping at stderr.
    $savedPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $Executable @Arguments *> (Join-Path $cache "$Tag.log")
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $savedPreference }
    $timer.Stop()
    $metric = [ordered]@{ exit=$code; seconds=$timer.Elapsed.TotalSeconds }
    Save-Json (Join-Path $cache "$Tag.metric.json") $metric
    Write-Output ("{0} exit={1} seconds={2:N3}" -f $Tag,$code,$timer.Elapsed.TotalSeconds)
    if ($code -ne 0) { throw "$Tag failed; see its log" }
}
function Directory-Bytes([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return 0 }
    return [long]((Get-ChildItem -LiteralPath $Path -Recurse -File | Measure-Object Length -Sum).Sum)
}
function Build-Probe([string]$Tag, [bool]$Vcpkg) {
    $build = Join-Path $cache "windows-build-$Tag"
    if (Test-Path -LiteralPath $build) { throw "Measurement directory already exists: $Tag" }
    $configure = @('-S',$source,'-B',$build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
        '-DPROBE_WITH_GL=ON','-DPROBE_WITH_LINGUIST=ON')
    if ($Vcpkg) {
        $install = Join-Path $build 'vcpkg_installed'
        $buildtrees = Join-Path $cache 'windows-buildtrees'
        $packages = Join-Path $cache 'windows-packages'
        $configure += @("-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake",
            '-DVCPKG_TARGET_TRIPLET=x64-windows','-DVCPKG_HOST_TRIPLET=x64-windows',
            '-DVCPKG_MANIFEST_FEATURES=gl;linguist;deploy',"-DVCPKG_INSTALLED_DIR=$install",
            "-DVCPKG_INSTALL_OPTIONS=--x-buildtrees-root=$buildtrees;--x-packages-root=$packages")
    } else {
        $prefix = Qt-Prefix 'b'
        if (-not (Test-Path -LiteralPath (Join-Path $prefix 'lib/cmake/Qt6/Qt6Config.cmake'))) { throw 'Install the cached variant B first' }
        $configure += "-DCMAKE_PREFIX_PATH=$prefix"
    }
    Measure-Command "$Tag.configure" 'cmake' $configure
    Measure-Command "$Tag.build" 'cmake' @('--build',$build,'--parallel',"$Jobs")
    if ($Vcpkg) {
        Save-Json (Join-Path $cache "$Tag.sizes.json") ([ordered]@{
            installed_bytes=(Directory-Bytes $install)
            binary_cache_bytes=(Directory-Bytes $binaryCache)
            downloads_bytes=(Directory-Bytes $env:VCPKG_DOWNLOADS)
        })
    }
}
function Qt-Prefix([string]$Variant) {
    if ($Variant -eq 'a') { return (Join-Path $cache 'windows-build-a-cold/vcpkg_installed/x64-windows') }
    return (Join-Path $cache 'qt-b/6.10.2/msvc2022_64')
}
function Deploy-Probe([string]$Variant, [bool]$OssOnly = $false) {
    $tag = if ($Variant -eq 'a') { 'a-cold' } else { 'b' }
    $build = Join-Path $cache "windows-build-$tag"
    $prefix = Qt-Prefix $Variant
    $tool = if ($Variant -eq 'a') { Join-Path $prefix 'tools/Qt6/bin/windeployqt.exe' } else { Join-Path $prefix 'bin/windeployqt.exe' }
    if (-not (Test-Path -LiteralPath $tool)) { throw "Variant $Variant has no windeployqt" }
    $deployModes = if ($OssOnly) { @('oss') } else { @('default','minimal') }
    foreach ($mode in $deployModes) {
        $dest = Join-Path $cache "windows-deploy-$Variant-$mode"
        if (Test-Path -LiteralPath $dest) { throw "Deployment already exists: $Variant-$mode" }
        [IO.Directory]::CreateDirectory($dest) | Out-Null
        Copy-Item -LiteralPath (Join-Path $build 'am_qt_probe.exe') -Destination $dest
        # vcpkg's app-local step copies the probe's non-Qt DLL dependencies.
        Get-ChildItem -LiteralPath $build -Filter '*.dll' -File | Copy-Item -Destination $dest
        $options = @('--release','--dir',$dest,'--include-plugins','qoffscreen')
        if ($mode -ne 'default') {
            $options += @('--no-compiler-runtime','--no-system-d3d-compiler','--no-opengl-sw','--no-translations')
        }
        if ($mode -eq 'oss') {
            # Widgets-only audit profile: optional network plugins pull in
            # QtNetwork and its MPL-2.0 public-suffix data unnecessarily.
            $options += @('--no-system-dxc-compiler','--no-network',
                '--skip-plugin-types','generic,networkinformation,tls')
            Get-ChildItem -LiteralPath $dest -Filter 'Qt6Network.dll' -File | Remove-Item
        }
        $options += (Join-Path $dest 'am_qt_probe.exe')
        Measure-Command "$Variant.deploy-$mode" $tool $options
        # Keep the verification independent of an SDK's compiled-in prefix.
        [IO.File]::WriteAllText((Join-Path $dest 'qt.conf'), "[Paths]`nPrefix=.`nPlugins=.`nTranslations=translations`n", $utf8)
        if ($mode -eq 'oss') {
            # Additional audit profile only: do not redistribute an OS forwarder.
            # Preserve the two requested windeployqt outputs without filtering.
            $icuCopy = [IO.Path]::GetFullPath((Join-Path $dest 'icuuc.dll'))
            if (Test-Path -LiteralPath $icuCopy) {
                if (-not $icuCopy.StartsWith($cache + [IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) { throw 'ICU copy is outside the run cache' }
                $systemIcu = Join-Path $env:SystemRoot 'System32/icuuc.dll'
                $copyHash = (Get-FileHash -LiteralPath $icuCopy -Algorithm SHA256).Hash
                if ($copyHash -ne (Get-FileHash -LiteralPath $systemIcu -Algorithm SHA256).Hash) { throw 'Refusing to remove a non-system ICU library' }
                Save-Json (Join-Path $cache "$Variant.oss-filter.json") ([ordered]@{ removed_file='icuuc.dll'; source_kind='Windows System32'; sha256=$copyHash.ToLowerInvariant() })
                Remove-Item -LiteralPath $icuCopy
            }
        }
        $files = @(Get-ChildItem -LiteralPath $dest -Recurse -File | ForEach-Object {
            [ordered]@{ path=$_.FullName.Substring($dest.Length+1).Replace('\','/'); bytes=$_.Length;
                sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant() }
        })
        Save-Json (Join-Path $cache "$Variant.deploy-$mode.inventory.json") ([ordered]@{
            bytes=(Directory-Bytes $dest); files=$files
        })
    }
}
function Verify-Probe([string]$Variant, [bool]$FromBuild = $false, [bool]$OssOnly = $false) {
    $deployModes = if ($FromBuild) { @('sdk') } elseif ($OssOnly) { @('oss') } else { @('default','minimal') }
    foreach ($deployMode in $deployModes) {
    $dest = if ($FromBuild) { Join-Path $cache 'windows-build-a-cold' } else { Join-Path $cache "windows-deploy-$Variant-$deployMode" }
    $exe = Join-Path $dest 'am_qt_probe.exe'
    if (-not (Test-Path -LiteralPath $exe)) { throw 'Deploy the probe before verification' }
    $env:PATH = "$env:SystemRoot/system32;$env:SystemRoot"
    foreach ($name in @('QT_PLUGIN_PATH','QT_QPA_PLATFORM_PLUGIN_PATH','QML_IMPORT_PATH','QML2_IMPORT_PATH')) {
        [Environment]::SetEnvironmentVariable($name,$null,'Process')
    }
    if ($FromBuild) {
        # This is an SDK-backed selftest, not evidence of a deployable folder.
        $env:QT_PLUGIN_PATH = Join-Path (Qt-Prefix $Variant) 'Qt6/plugins'
    }
    $env:QT_DISABLE_SHADER_DISK_CACHE = '1'
    $env:__GL_SHADER_DISK_CACHE = '0'
    $env:MESA_SHADER_CACHE_DISABLE = 'true'
    $env:QT_DEBUG_PLUGINS = '1'
    $env:QT_FORCE_STDERR_LOGGING = '1'
    Push-Location -LiteralPath $dest
    try {
    foreach ($mode in @('offscreen','windows','de')) {
        $env:QT_QPA_PLATFORM = if ($mode -eq 'windows') { 'windows' } else { 'offscreen' }
        $env:PROBE_LANG = if ($mode -eq 'de') { 'de' } else { '' }
        $testTag = "$Variant.$deployMode.selftest-$mode"
        Measure-Command $testTag $exe @('--selftest')
        $content = Get-Content -LiteralPath (Join-Path $cache "$testTag.log") -Raw
        if ($content -notmatch 'rows=250000 fetches=250' -or $content -notmatch 'selftest=ok') {
            throw "Invalid model result for $Variant-$mode"
        }
        if ($content -notmatch 'qm_loaded=1') { throw 'The translation resource was not loaded' }
        if ($mode -eq 'windows' -and $content -notmatch 'gl_initialized=1 frames=[1-9][0-9]* frame=[1-9][0-9]*x[1-9][0-9]*') {
            throw 'No rendered OpenGL framebuffer on the Windows platform'
        }
        if ($mode -eq 'de' -and $content -match 'title=Assets') { throw 'The German translation was not installed' }
    }
    } finally { Pop-Location }
    }
}
function Verify-Linguist([string]$Variant) {
    $prefix = Qt-Prefix $Variant
    $tools = if ($Variant -eq 'a') { Join-Path $prefix 'tools/Qt6/bin' } else { Join-Path $prefix 'bin' }
    $extracted = Join-Path $cache "windows-$Variant-extracted.ts"
    $qm = Join-Path $cache "windows-$Variant-de.qm"
    Measure-Command "$Variant.lupdate" (Join-Path $tools 'lupdate.exe') @((Join-Path $source 'src/main.cpp'),'-ts',$extracted)
    if ((Get-Content -LiteralPath $extracted -Raw) -notmatch '<source>Assets</source>') { throw 'lupdate did not extract Assets' }
    Measure-Command "$Variant.lrelease" (Join-Path $tools 'lrelease.exe') @((Join-Path $source 'i18n/am_qt_probe_de.ts'),'-qm',$qm)
    if ((Get-Item -LiteralPath $qm).Length -eq 0) { throw 'lrelease produced an empty file' }
}
switch ($Phase) {
    'a-cold' {
        if ((Get-ChildItem -LiteralPath $binaryCache -Force) -or
            (Get-ChildItem -LiteralPath $env:VCPKG_DOWNLOADS -Force)) {
            throw 'Cold measurement requires empty dedicated binary and download caches; nothing was deleted'
        }
        Build-Probe 'a-cold' $true
    }
    'a-warm' { foreach ($repeat in 1..3) { Build-Probe "a-warm$repeat" $true } }
    'b-bootstrap' {
        $venv = Join-Path $cache 'venv'
        if (Test-Path -LiteralPath $venv) { throw 'The variant B environment already exists' }
        Measure-Command 'b.venv' 'py' @('-3.10','-m','venv',$venv)
        $python = Join-Path $venv 'Scripts/python.exe'
        Measure-Command 'b.pip' $python @('-m','pip','install','aqtinstall==3.3.0')
        & $python -m pip freeze | Set-Content -Encoding UTF8 (Join-Path $cache 'b.pip-freeze.txt')
        if ($LASTEXITCODE -ne 0) { throw 'pip freeze failed' }
    }
    'b-install' {
        $target = Join-Path $cache 'qt-b'
        if (Test-Path -LiteralPath $target) { throw 'Variant B installation already exists' }
        $python = Join-Path $cache 'venv/Scripts/python.exe'
        $archives = Join-Path $cache 'aqt-archives'
        Push-Location -LiteralPath $cache
        try {
            Measure-Command 'b.install' $python @('-m','aqt','install-qt','windows','desktop','6.10.2','win64_msvc2022_64',
                '--archives','qtbase','qttools','--keep','--archive-dest',$archives,'-O',$target,'--base',$QtMirror)
        } finally { Pop-Location }
        Save-Json (Join-Path $cache 'b.install.sizes.json') ([ordered]@{
            installed_bytes=(Directory-Bytes $target); archives_bytes=(Directory-Bytes $archives)
        })
    }
    'b' { Build-Probe 'b' $false }
    'b-extra' {
        # The official lupdate binary imports Qt6Qml.dll; the probe does not.
        $target = Join-Path $cache 'qt-b'
        $python = Join-Path $cache 'venv/Scripts/python.exe'
        $archives = Join-Path $cache 'aqt-archives'
        Push-Location -LiteralPath $cache
        try {
            Measure-Command 'b.install-extra' $python @('-m','aqt','install-qt','windows','desktop','6.10.2','win64_msvc2022_64',
                '--archives','qtdeclarative','--keep','--archive-dest',$archives,'-O',$target,'--base',$QtMirror)
        } finally { Pop-Location }
        Save-Json (Join-Path $cache 'b.install.full-sizes.json') ([ordered]@{
            installed_bytes=(Directory-Bytes $target); archives_bytes=(Directory-Bytes $archives)
        })
    }
    'deploy-a' { Deploy-Probe 'a' }
    'deploy-b' { Deploy-Probe 'b' }
    'verify-a' { Verify-Probe 'a' }
    'verify-b' { Verify-Probe 'b' }
    'verify-a-build' { Verify-Probe 'a' $true }
    'linguist-a' { Verify-Linguist 'a' }
    'linguist-b' { Verify-Linguist 'b' }
    'imports-a' { Measure-Command 'a.imports' 'dumpbin.exe' @('/dependents',(Join-Path $cache 'windows-build-a-cold/am_qt_probe.exe')) }
    'mapping-a' { Measure-Command 'a.mapping' (Join-Path (Qt-Prefix 'a') 'tools/Qt6/bin/windeployqt.exe') @('--release','--include-plugins','qoffscreen','--dry-run','--list','mapping',(Join-Path $cache 'windows-deploy-a-default/am_qt_probe.exe')) }
    'mapping-b' { Measure-Command 'b.mapping' (Join-Path (Qt-Prefix 'b') 'bin/windeployqt.exe') @('--release','--include-plugins','qoffscreen','--dry-run','--list','mapping',(Join-Path $cache 'windows-deploy-b-default/am_qt_probe.exe')) }
    'oss-a' { Deploy-Probe 'a' $true }
    'oss-b' { Deploy-Probe 'b' $true }
    'verify-oss-a' { Verify-Probe 'a' $false $true }
    'verify-oss-b' { Verify-Probe 'b' $false $true }
}
