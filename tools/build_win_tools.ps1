param(
    [string]$MingwBin = "C:\msys64\ucrt64\bin",
    [string]$OutputDirectory = ""
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$taskSource = Split-Path $root -Parent
if ($taskSource -eq 'D:\tox\qTox-master\qTox-master') { $taskWorkspace='stable' }
elseif ($taskSource -eq 'D:\tox\qTox-development') { $taskWorkspace='development' }
else { throw 'Unknown source workspace' }
$taskAllowed = 'C:\qtox_Build\'+$taskWorkspace+'\'
if (-not $OutputDirectory) { $OutputDirectory = $taskAllowed+'staging\win-tools' }
$winTools = [IO.Path]::GetFullPath($OutputDirectory)
if (-not $winTools.StartsWith($taskAllowed,[StringComparison]::OrdinalIgnoreCase)) { throw 'Update helpers must stay inside this workspace build directory' }
$srcDir = Join-Path $root "win-tools/bsdiff-src"
New-Item -ItemType Directory -Path $winTools -Force | Out-Null

$env:PATH = "$MingwBin;$env:PATH"
$gcc = Join-Path $MingwBin "gcc.exe"
if (-not (Test-Path $gcc)) { throw "gcc not found at $gcc" }

Write-Host "=== win-tools 编译 (bsdiff/bspatch/updater) ===" -ForegroundColor Cyan

# err.h shim 放在 MinGW include 目录, 让 #include <err.h> 可解析 (bsdiff 是 BSD 代码)


# 静态链接避免 DLL 部署依赖; -D_FILE_OFFSET_BITS=64 处理大文件; O_BINARY 修复已内置源码
Write-Host "  bsdiff.exe ..."
& $gcc -I $srcDir -O2 -static -D_FILE_OFFSET_BITS=64 -o (Join-Path $winTools "bsdiff.exe") (Join-Path $srcDir "bsdiff.c") -lbz2
if (-not (Test-Path (Join-Path $winTools "bsdiff.exe"))) { throw "bsdiff.exe build failed" }

Write-Host "  bspatch.exe ..."
& $gcc -I $srcDir -O2 -static -D_FILE_OFFSET_BITS=64 -o (Join-Path $winTools "bspatch.exe") (Join-Path $srcDir "bspatch.c") -lbz2
if (-not (Test-Path (Join-Path $winTools "bspatch.exe"))) { throw "bspatch.exe build failed" }

Write-Host "  updater.exe ..."
  $updaterDir = Join-Path (Split-Path $root -Parent) "src\updater"
  $updaterC   = Join-Path $updaterDir "updater.c"
  # 进度窗口单独成组件（updateprogress.c），实现安装阶段的可见反馈
  $progressC  = Join-Path $updaterDir "updateprogress.c"
  # comctl32 提供进度条控件；gdi32 提供窗口绘制所需的基础 GDI 对象
  $resource = Join-Path $winTools "updater-resource.o"
  & (Join-Path $MingwBin "windres.exe") -I $updaterDir (Join-Path $updaterDir "updater.rc") $resource
  if ($LASTEXITCODE -ne 0) { throw "updater resources build failed" }
  & $gcc -O2 -static -mwindows -o (Join-Path $winTools "updater.exe") $updaterC $progressC $resource -lpsapi -lshlwapi -lcomctl32 -lgdi32 -ladvapi32
# 必须同时看退出码。仅靠 Test-Path 会把残留的旧 updater.exe 误判成编译成功，
# 于是链接失败被静默吞掉，下次打包照旧带着旧程序发布。
if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $winTools "updater.exe"))) {
  throw "updater.exe build failed (exit=$LASTEXITCODE)"
}

Get-ChildItem -LiteralPath $winTools -Filter "*.exe" | ForEach-Object {
    Write-Host "  $($_.Name)  $($_.Length) B" -ForegroundColor Green
}
Write-Host "完成: $winTools" -ForegroundColor Green
