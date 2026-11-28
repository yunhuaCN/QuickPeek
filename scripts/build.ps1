# QuickPeek 构建脚本。
# 兼容 Windows PowerShell 5.1 与 PowerShell 7（pwsh），不使用 ??、三元运算符
# 或 ?. 等仅新版支持的语法。
#
# 用法示例：
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset debug
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset release -Clean -NoTests
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -VsInstallPath "D:\Microsoft Visual Studio\2022\Community"

[CmdletBinding()]
param(
    [ValidateSet('debug', 'release', 'release-pgo')]
    [string]$Preset = 'debug',

    # 删除 build\<preset> 目录并以 --fresh 重新配置
    [switch]$Clean,

    # 关闭测试构建与 ctest
    [switch]$NoTests,

    # 强制开启测试（默认即开启；与 -NoTests 互斥时以 -NoTests 为准）
    [switch]$Tests,

    # 并行任务数，0 表示不向 --parallel 传数值
    [int]$Jobs = 0,

    # 覆盖 Visual Studio 安装路径（vswhere 找不到自定义安装时使用）
    [string]$VsInstallPath = ''
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot ("build\" + $Preset)

function Write-ErrorAndExit {
    param([string]$Message)
    Write-Host ""
    Write-Host ("ERROR: " + $Message) -ForegroundColor Red
    Write-Host "构建中止。请检查上方诊断信息。" -ForegroundColor Red
    exit 1
}

# ---------------------------------------------------------------------------
# 1. 定位 Visual Studio 安装路径。
#    探测顺序：-VsInstallPath 参数 -> vswhere.exe -> 常见默认安装路径。
# ---------------------------------------------------------------------------

function Get-VsWherePath {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $found = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($LASTEXITCODE -eq 0 -and $found) {
            return ($found | Select-Object -First 1)
        }
    }
    return $null
}

$vsPath = $null

if ($VsInstallPath -ne '' -and (Test-Path $VsInstallPath)) {
    $vsPath = $VsInstallPath
}
else {
    $vsPath = Get-VsWherePath
}

if (-not $vsPath) {
    $candidates = @(
        'C:\Program Files\Microsoft Visual Studio\2022\Community',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise',
        'C:\Program Files (x86)\Microsoft Visual Studio\2019\Community',
        'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional',
        'C:\Program Files (x86)\Microsoft Visual Studio\2019\Enterprise'
    )
    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) {
            $vsPath = $candidate
            break
        }
    }
}

if (-not $vsPath) {
    Write-ErrorAndExit "未找到带 VC Tools x86/x64 的 Visual Studio 安装。请用 -VsInstallPath 指定 VS 安装目录。"
}

Write-Host ("Visual Studio: " + $vsPath)

# ---------------------------------------------------------------------------
# 2. 初始化 MSVC 开发环境。
#    优先 DevShell 模块；模块缺失时回退到 vcvars64.bat 并把环境变量导入
#    当前进程。
# ---------------------------------------------------------------------------

$devShellDll = Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
$vcvarsBat = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'

$envInitialized = $false

if (Test-Path $devShellDll) {
    try {
        Import-Module $devShellDll -ErrorAction Stop
        Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64' | Out-Null
        $envInitialized = $true
    }
    catch {
        Write-Host "DevShell 初始化失败，回退到 vcvars64.bat：" $_.Exception.Message
        $envInitialized = $false
    }
}

if (-not $envInitialized) {
    if (-not (Test-Path $vcvarsBat)) {
        Write-ErrorAndExit "未找到 vcvars64.bat：$vcvarsBat"
    }
    $setOutput = & cmd /c "`"$vcvarsBat`" >nul 2>&1 & set"
    foreach ($line in $setOutput) {
        $eq = $line.IndexOf('=')
        if ($eq -gt 0) {
            $name = $line.Substring(0, $eq)
            $value = $line.Substring($eq + 1)
            Set-Item -Path ("Env:" + $name) -Value $value
        }
    }
    $envInitialized = $true
}

$cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmakeCmd) {
    Write-ErrorAndExit 'cmake 不在 PATH 中。请安装 CMake 3.28+ 并加入 PATH，或检查 VS 开发环境初始化。'
}
Write-Host ("cmake: " + $cmakeCmd.Source)

# ---------------------------------------------------------------------------
# 3. 清理（可选）
# ---------------------------------------------------------------------------

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host ("清理构建目录：" + $buildDir)
    Remove-Item -Recurse -Force $buildDir
}

# ---------------------------------------------------------------------------
# 4. 配置
# ---------------------------------------------------------------------------

$configureArgs = @('--preset', $Preset)
if ($Clean) {
    $configureArgs += '--fresh'
}
if ($NoTests) {
    $configureArgs += '-DQPK_BUILD_TESTS=OFF'
}

Write-Host ""
Write-Host ("==> cmake " + ($configureArgs -join ' '))
& cmake @configureArgs
if ($LASTEXITCODE -ne 0) {
    Write-ErrorAndExit "CMake 配置失败（退出码 $LASTEXITCODE）。"
}

# ---------------------------------------------------------------------------
# 5. 构建
# ---------------------------------------------------------------------------

$buildArgs = @('--build', $buildDir, '--parallel')
if ($Jobs -gt 0) {
    $buildArgs += [string]$Jobs
}

Write-Host ""
Write-Host ("==> cmake " + ($buildArgs -join ' '))
& cmake @buildArgs
if ($LASTEXITCODE -ne 0) {
    Write-ErrorAndExit "构建失败（退出码 $LASTEXITCODE）。"
}

# ---------------------------------------------------------------------------
# 6. 测试（可选）
# ---------------------------------------------------------------------------

$runTests = -not $NoTests
if ($Tests) {
    $runTests = $true
}

if ($runTests) {
    if ($Preset -eq 'release-pgo') {
        Write-Host ""
        Write-Host "release-pgo 预设未注册 ctest 预设，跳过测试。"
    }
    else {
        Write-Host ""
        Write-Host "==> ctest --preset $Preset --output-on-failure"
        & ctest --preset $Preset --output-on-failure
        if ($LASTEXITCODE -ne 0) {
            Write-ErrorAndExit "测试失败（退出码 $LASTEXITCODE）。"
        }
    }
}

# ---------------------------------------------------------------------------
# 7. 产物汇总
# ---------------------------------------------------------------------------

Write-Host ""
Write-Host "==> 构建完成：$Preset"
$coreExe = Join-Path $buildDir 'src\core\QuickPeek.Core.exe'
$hostExe = Join-Path $buildDir 'src\host\QuickPeek.Host.exe'
$testExe = Join-Path $buildDir 'tests\qpk_tests.exe'

foreach ($artifact in @($coreExe, $hostExe, $testExe)) {
    if (Test-Path $artifact) {
        $item = Get-Item $artifact
        Write-Host ("  " + $item.FullName + "  (" + $item.Length + " bytes)")
    }
}
