<#
  IPC v1 test gate - build 13 IpcV1Tests and run via ctest with evidence captured.
  Windows x64 / MSVC 2022 / Qt 6.9.3. ASCII-only script (PowerShell 5.1 BOM safe).
  Usage: powershell -ExecutionPolicy Bypass -File .\测试门禁.ps1 -EvidenceDir <dir>
#>
param(
  [string]$QtDir = "D:\Program Files\Qt\6.9.3\msvc2022_64",
  [string]$TestBuildDir = "build-tests-gate",
  [string]$EvidenceDir = ""
)
$ErrorActionPreference = "Stop"
function Info($m) { Write-Host "[gate] $m" -ForegroundColor Cyan }
function Fail($m) { Write-Host "[FAIL] $m" -ForegroundColor Red; exit 1 }

if ([string]::IsNullOrWhiteSpace($EvidenceDir)) { Fail "EvidenceDir is required" }
New-Item -ItemType Directory -Force -Path $EvidenceDir | Out-Null

$devShellDll = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
if (Test-Path $devShellDll) {
  Import-Module $devShellDll
  foreach ($v in @('https_proxy','http_proxy','no_proxy')) { Remove-Item "env:$v" -ErrorAction SilentlyContinue }
  $vsInstance = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -property instanceId | Select-Object -First 1
  Enter-VsDevShell -VsInstanceId $vsInstance -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
}
if (-not (Test-Path "$QtDir\bin\windeployqt.exe")) { Fail "Qt path invalid: $QtDir" }
Set-Location $PSScriptRoot

$cfgLog = Join-Path $EvidenceDir "cmake_configure.log"
$bldLog = Join-Path $EvidenceDir "cmake_build.log"
$ctestLog = Join-Path $EvidenceDir "ctest_ipcv1.log"
$resultFile = Join-Path $EvidenceDir "gate_result.txt"

$gen = "Visual Studio 17 2022"
Info "Configure: BUILD_TESTS=ON, SKIP_BUILD_TESTS=ON, gen=$gen"

# Probe OpenSSL root (same logic as 构建.ps1): src/lib/net requires OpenSSL REQUIRED.
$sslDll = Get-ChildItem "D:\Program Files\Qt" -Recurse -Filter "libcrypto-3-x64.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
$sslRoot = ""
if ($sslDll) {
  $parent = Split-Path $sslDll.DirectoryName -Parent
  if ((Test-Path (Join-Path $parent "include\openssl\ssl.h")) -and (Test-Path (Join-Path $parent "lib\libcrypto.lib"))) {
    $sslRoot = $parent
  }
}
if ([string]::IsNullOrWhiteSpace($sslRoot)) { Fail "OpenSSL root not found (src/lib/net requires OpenSSL 3.0)" }
Info "OpenSSL: $sslRoot"

$cfgArgs = @("-S", ".", "-B", $TestBuildDir, "-G", $gen, "-A", "x64",
  "-DCMAKE_PREFIX_PATH=$($QtDir -replace '\\','/')",
  "-DOPENSSL_ROOT_DIR=$($sslRoot -replace '\\','/')",
  "-DBUILD_TESTS=ON", "-DSKIP_BUILD_TESTS=ON")
& cmake @cfgArgs 2>&1 | Out-File -FilePath $cfgLog -Encoding utf8
if ($LASTEXITCODE -ne 0) {
  Get-Content $cfgLog -Tail 25
  Fail "CMake configure failed (see $cfgLog)"
}

Info "Build IpcV1Tests target"
& cmake --build $TestBuildDir --config Release --target IpcV1Tests 2>&1 | Out-File -FilePath $bldLog -Encoding utf8
if ($LASTEXITCODE -ne 0) {
  Get-Content $bldLog -Tail 25
  Fail "Build failed (see $bldLog)"
}

Info "Run ctest -R IpcV1Tests"
# Test exe needs Qt/OpenSSL DLLs at runtime (0xc0000135 = DLL not found otherwise).
$env:PATH = "$QtDir\bin;$sslRoot\bin;$env:PATH"
& ctest --test-dir "$TestBuildDir/src/unittests" -R IpcV1Tests -C Release --output-on-failure 2>&1 | Out-File -FilePath $ctestLog -Encoding utf8
$code = $LASTEXITCODE
"CTEST_EXIT_CODE=$code" | Out-File -FilePath $resultFile -Encoding ascii
Get-Content $ctestLog -Tail 30
if ($code -ne 0) { Fail "IpcV1Tests FAILED (exit=$code, see $ctestLog)" }
Info "PASS: IpcV1Tests passed. Evidence in $EvidenceDir"
exit 0
