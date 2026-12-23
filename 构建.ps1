<#
  七谷智能 SevenValleys —— 一键构建脚本（Windows x64 / MSVC + Qt 6.9.3）
  用法（在源码根目录或本脚本所在目录执行均可）：
      .\构建.ps1
      .\构建.ps1 -Clean            # 先删 build 再全量编译
      .\构建.ps1 -QtDir "D:\Qt\6.9.3\msvc2022_64"

  产出：
      dist\SevenValleys-1.27.75.<YYYYMMDD>-V3.57-win64-portable.zip
  说明：只出 ZIP 便携版；MSI 需要 WiX，本脚本默认跳过（用 ZIP 解压即用即可）。
        内部版本号 tweak 段按 UTC 构建日期戳（YYYYMMDD）自动生成：同一天一致、跨天不同。
        默认不传 -BuildDate 时由 CMake string(TIMESTAMP ... UTC) 按当日计算；
        QA 复现两次构建时传 -BuildDate YYYYMMDD，同时透传给 CMake 与发布门禁。
#>
param(
  [string]$QtDir = "D:\Program Files\Qt\6.9.3\msvc2022_64",
  [string]$SourceDir = "",
  [string]$BuildDir = "build",
  [string]$DistDir = "dist",
  [string]$BuildDate = "",
  [switch]$UpdateTest,
  [switch]$Clean
)

$ErrorActionPreference = "Stop"

# 初始化 MSVC x64 编译环境（cmake/cl/nmake 进 PATH）
$devShellDll = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
if (Test-Path $devShellDll) {
  Import-Module $devShellDll
  # DevShell 对环境变量大小写敏感：清掉小写代理变量，避免与 HTTPS_PROXY 等重复键冲突
  foreach ($v in @('https_proxy','http_proxy','no_proxy')) { Remove-Item "env:$v" -ErrorAction SilentlyContinue }
  $vsInstance = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -property instanceId | Select-Object -First 1
  Enter-VsDevShell -VsInstanceId $vsInstance -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
} else {
  Write-Warning "未找到 DevShell 模块，假设已在 VS Developer 环境中运行"
}

function Info($m) { Write-Host "[七谷] $m" -ForegroundColor Cyan }
function Fail($m) { Write-Host "[失败] $m" -ForegroundColor Red; exit 1 }

# 源码目录：优先参数，其次脚本同级目录里找 CMakeLists.txt
Set-Location $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($SourceDir)) {
  if (Test-Path "$PSScriptRoot\CMakeLists.txt") { $SourceDir = $PSScriptRoot }
  elseif (Test-Path "$PSScriptRoot\SevenValleys-Source\CMakeLists.txt") { $SourceDir = "$PSScriptRoot\SevenValleys-Source" }
  elseif (Test-Path "$PSScriptRoot\deskflow\CMakeLists.txt") { $SourceDir = "$PSScriptRoot\deskflow" }
  elseif (Test-Path ".\CMakeLists.txt") { $SourceDir = (Get-Location).Path }
  else { Fail "没找到源码目录（CMakeLists.txt）。请用 -SourceDir 指定源码根目录" }
}
Info "源码目录: $SourceDir"

# 1. 前置检查
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
  Fail "没找到 cmake。装 VS 生成工具时已自带 CMake，请在『x64 Native Tools 命令提示符』里运行本脚本，或安装 CMake 后重试"
}
if (-not (Test-Path "$QtDir\bin\windeployqt.exe")) { Fail "Qt 路径不对：$QtDir（应包含 bin\windeployqt.exe）" }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { Fail "没找到 VS 生成工具（vswhere.exe 不存在），请先跑 .\环境安装.ps1 -InstallVS" }

# 2. 探测 VS 生成器（与 CI 一致：取 cmake 默认标记 * 的那个）
$lines = cmake --help | Select-String -Pattern "Visual Studio \d+ \d{4}"
$star = $lines | Where-Object { $_.Line -match "^\s*\*" } | Select-Object -First 1
if (-not $star) { $star = $lines | Select-Object -First 1 }
if (-not $star) { Fail "未找到任何 Visual Studio 生成器（VS 可能没装 C++ 工作负荷）" }
$gen = [regex]::Match($star.Line, "Visual Studio \d+ \d{4}").Value
Info "生成器: $gen"

# 3. OpenSSL 根目录（含 include/ 与 lib/；CMake find_package(OpenSSL) 需要 OPENSSL_ROOT_DIR）
$sslDll = Get-ChildItem "D:\Program Files\Qt" -Recurse -Filter "libcrypto-3-x64.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
$sslRoot = ""
if ($sslDll) {
  $p = $sslDll.DirectoryName           # .../bin
  $parent = Split-Path $p -Parent      # .../Win_x64
  if ((Test-Path (Join-Path $parent "include\openssl\ssl.h")) -and (Test-Path (Join-Path $parent "lib\libcrypto.lib"))) {
    $sslRoot = $parent
  }
}
Info "OpenSSL: $(if($sslRoot){$sslRoot}else{'未找到完整 include/lib，跳过 TLS 依赖'})"

Push-Location $SourceDir
try {
  if ($Clean -and (Test-Path $BuildDir)) { Info "清理 $BuildDir"; Remove-Item $BuildDir -Recurse -Force }

  # 4. 配置
  Info "配置工程（首次约 1-3 分钟）"
  $cfg = @("-S", ".", "-B", $BuildDir, "-G", $gen, "-A", "x64",
           "-DCMAKE_PREFIX_PATH=$($QtDir -replace '\\','/')",
           "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTS=OFF")
  if ($sslRoot) { $cfg += "-DOPENSSL_ROOT_DIR=$($sslRoot -replace '\\','/')" }
  # 固定构建日期戳（QA 复现两次构建）：覆盖 CMake 的 string(TIMESTAMP ... UTC) 当日值
  if (-not [string]::IsNullOrWhiteSpace($BuildDate)) {
    $cfg += "-DSV_BUILD_DATE=$BuildDate"
    Info "构建日期戳（CMake 覆盖）: $BuildDate"
  }
  if ($UpdateTest) {
    $cfg += "-DSV_UPDATE_TEST=ON"
    Info "测试基线版：内置升级检查地址（SV_UPDATE_TEST=ON）"
  }
  # 合并 staging 目录（OpenSSL DLL + VC CRT DLL）：CMake 的 GET_RUNTIME_DEPENDENCIES
  # 只从 OPENSSL_EXE_DIR 指定的目录找 DLL，把 VC 运行库也放进去才能解析 VCRUNTIME140_1.dll
  $runtimeStage = "D:\svbuild\runtime-deps"
  if (Test-Path (Join-Path $runtimeStage "VCRUNTIME140_1.dll")) {
    $cfg += "-DOPENSSL_EXE_DIR=$($runtimeStage -replace '\\','/')"
  }
  & cmake @cfg
  if ($LASTEXITCODE -ne 0) { Fail "CMake 配置失败（看上面第一条 error）" }

  # 5. 编译
  Info "编译（首次约 5-15 分钟，之后增量 1-3 分钟）"
  & cmake --build $BuildDir --config Release --parallel
  if ($LASTEXITCODE -ne 0) { Fail "编译失败（看上面 error C.... 行）" }

  # 6. 打包 ZIP
  Info "打包 ZIP 便携版"
  # cpack 的 GET_RUNTIME_DEPENDENCIES 需要 VC 运行库在 PATH 中才能解析 VCRUNTIME140_1.dll 等
  $vcRedist = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC" -Directory -ErrorAction SilentlyContinue |
              Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName "x64\Microsoft.VC143.CRT" } |
              Where-Object { Test-Path (Join-Path $_ "VCRUNTIME140_1.dll") } | Select-Object -First 1
  if ($vcRedist) { $env:PATH = "$vcRedist;$env:PATH"; Info "VC Redist 已加入 PATH: $vcRedist" }
  else { Write-Warning "未找到 VCRUNTIME140_1.dll，cpack 可能报依赖解析失败" }
  if (Test-Path $DistDir) { Remove-Item $DistDir -Recurse -Force -ErrorAction SilentlyContinue }
  & cpack --config "$BuildDir/CPackConfig.cmake" -C Release -G ZIP -B $DistDir
  if ($LASTEXITCODE -ne 0) { Fail "CPack 打包失败" }

  $zip = Get-ChildItem $DistDir -Filter "*.zip" | Select-Object -First 1
  if (-not $zip) { Fail "dist 下没有生成 zip" }
  $ver = ($zip.BaseName -replace '^deskflow-','' -replace '-win-x64-portable$','')
  $brand = "V" + ($ver -split '\.')[0] + "." + ($ver -split '\.')[1] + "-V3.57"
  $out = Join-Path $DistDir "SevenValleys-$ver-win64-portable.zip"
  Copy-Item $zip.FullName $out -Force

  # 6.5 发布门禁（任务 #36）：条目名/内容/正向断言 + MSI 源码级反向断言。
  #     位置：cpack 产出 ZIP 之后、任何发布同步之前；门禁失败即中止，禁止发布该包。
  $gateScript = Join-Path $PSScriptRoot "tools\check_release_package.py"
  if (-not (Test-Path $gateScript)) { Fail "发布门禁脚本缺失：$gateScript" }
  $pyArgs = @()
  $pyCmd = Get-Command python -ErrorAction SilentlyContinue
  if ($pyCmd) {
    $pyExe = $pyCmd.Source
  } else {
    $pyCmd = Get-Command py -ErrorAction SilentlyContinue
    if (-not $pyCmd) { Fail "未找到 Python 3，无法运行发布门禁（请安装 Python 3 或加入 PATH）" }
    $pyExe = $pyCmd.Source
    $pyArgs = @('-3')
  }
  $outAbs = (Resolve-Path $out).Path
  Info "运行发布门禁：$outAbs"
  # 固定日期戳时透传期望版本，确保门禁断言与 CMake 构建出的头一致。
  $gateArgs = @()
  if (-not [string]::IsNullOrWhiteSpace($BuildDate)) {
    $gateArgs = @("--version", "1.27.75.$BuildDate")
    Info "门禁期望版本：$($gateArgs[1])"
  }
  # 自定义 BuildDir 时，显式指向该目录下的生成头，避免门禁误读默认 build/ 的旧版本头。
  $gateHeader = Join-Path $BuildDir "src\lib\common\VersionInfo.h"
  if (Test-Path $gateHeader) {
    $gateHeaderAbs = (Resolve-Path $gateHeader).Path
    $gateArgs += @("--version-header", $gateHeaderAbs)
    Info "门禁版本头文件：$gateHeaderAbs"
  }
  & $pyExe @pyArgs $gateScript $outAbs @gateArgs
  if ($LASTEXITCODE -ne 0) { Fail "发布门禁未通过（exit=$LASTEXITCODE），已中止，禁止发布该包" }
  Info "发布门禁通过"

  Info "完成：$out （$([math]::Round((Get-Item $out).Length/1MB,1)) MB）"
  Info "解压后双击 SevenValleys.exe 即可运行；核心 SevenValleys-core.exe 必须同目录。"
  Info "下一步请按《验收清单》逐条点，别只看能不能启动。"
}
finally { Pop-Location }
