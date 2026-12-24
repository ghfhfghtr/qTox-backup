param(
    [switch]$Clean = $true
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = "E:\qtox_build"
$deployDir = Join-Path $root "deploy\bin"
$installerName = "Win-qtox-v2610.29-64.exe"
$installerPath = Join-Path (Join-Path $root "platform\windows") $installerName
$desktopPath = [Environment]::GetFolderPath("Desktop")
$MINGW = "C:\msys64\ucrt64\bin"
$PYTHON_BIN = "C:\msys64\ucrt64\bin"
$NSIS = "C:\Program Files (x86)\NSIS"
$toxcoreInstall = "E:\婧愮爜\qTox-master\c-toxcore\_install"

# Step 1: Clean
if ($Clean) {
    Write-Host "=== Clean old files ===" -ForegroundColor Cyan
    Remove-Item -Recurse -Force $buildDir -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $deployDir -ErrorAction SilentlyContinue
    Remove-Item -Force $installerPath -ErrorAction SilentlyContinue
}

# Step 2: CMake Configure
Write-Host "=== CMake configure ===" -ForegroundColor Cyan
$env:PATH = "$MINGW;$PYTHON_BIN;$env:PATH"
$mingwFwd = $MINGW -replace "\\", "/"
$env:PKG_CONFIG_PATH = "$toxcoreInstall/lib/pkgconfig"
& "$PYTHON_BIN\cmake.exe" -B "$buildDir" -S "$root" -G Ninja "-DCMAKE_BUILD_TYPE=Release" "-DCMAKE_C_COMPILER=$mingwFwd/gcc.exe" "-DCMAKE_CXX_COMPILER=$mingwFwd/g++.exe" "-DCMAKE_RC_COMPILER=$mingwFwd/windres.exe" "-DPKG_CONFIG_EXECUTABLE=C:/msys64/ucrt64/bin/pkg-config.exe" "-DENABLE_STATUS_NOTE=OFF" "-DSPELL_CHECK=OFF" "-DUPDATE_CHECK=OFF" "-DGIT_DESCRIBE=v2610.29" "-DGIT_DESCRIBE_EXACT=v2610.29" "-DCMAKE_PREFIX_PATH=C:/msys64/ucrt64;$toxcoreInstall"
if (-not $?) { throw "CMake configure failed" }

# Step 3: Build
Write-Host "=== Build ===" -ForegroundColor Cyan
& "$PYTHON_BIN\ninja.exe" -j 2 -C $buildDir
if (-not $?) { throw "Build failed" }

# Step 4: Deploy
Write-Host "=== Deploy ===" -ForegroundColor Cyan
New-Item -ItemType Directory -Path $deployDir -Force | Out-Null
Copy-Item (Join-Path $buildDir "qtox.exe") $deployDir

& "C:\msys64\ucrt64\bin\windeployqt6.exe" (Join-Path $deployDir "qtox.exe")
if (-not $?) { throw "windeployqt6 failed" }

# Step 4b: Qt 标准控件中文语言包
# windeployqt6 不会带 translations 目录，缺了它右键菜单里
# 复制/粘贴/撤销等标准项会是英文。NSIS 整目录拷贝 deploy\bin，
# 所以放到 deploy\bin\translations 下就会被自动打进安装包。
Write-Host "=== Copy Qt translations ===" -ForegroundColor Cyan
$qtTransDir = Join-Path $deployDir "translations"
New-Item -ItemType Directory -Path $qtTransDir -Force | Out-Null
$qtZh = Join-Path $root "tools\qt-translations\qtbase_zh_CN.qm"
if (Test-Path $qtZh) {
    Copy-Item $qtZh $qtTransDir -Force
    Write-Host "   qtbase_zh_CN.qm included" -ForegroundColor Green
} else {
    throw "qtbase_zh_CN.qm missing at tools\qt-translations"
}

# qt.conf 把 Translations 指向随包分发的 translations\。
# 不写它时 Qt 会去 Qt 安装目录找，而用户机器上没有 Qt。
$qtConf = @('[Paths]', 'Prefix=.', 'Translations=translations', 'Plugins=.') -join [Environment]::NewLine
Set-Content -Path (Join-Path $deployDir "qt.conf") -Value $qtConf -Encoding ASCII
Write-Host "   qt.conf written" -ForegroundColor Green

# Step 5: Copy missing DLLs (FFmpeg, toxcore, etc.)
Write-Host "=== Copy DLLs ===" -ForegroundColor Cyan

# libtoxcore.dll is required at runtime: qtox.exe really imports it.
# CMake links a prebuilt import library, so the DLL lives under C:\toxcore,
# not in the build tree or in MinGW. Search all usual places.
$coreCandidates = @()
$coreCandidates += @(Get-ChildItem $buildDir -Filter 'libtoxcore*.dll' -ErrorAction SilentlyContinue)
$coreCandidates += @(Get-ChildItem 'C:\toxcore\bin\libtoxcore*.dll' -ErrorAction SilentlyContinue)
$coreCandidates += @(Get-ChildItem 'C:\toxcore\windows\bin\libtoxcore*.dll' -ErrorAction SilentlyContinue)

$coreDll = $coreCandidates | Select-Object -First 1
if ($coreDll) {
    Copy-Item $coreDll.FullName $deployDir -Force
    Write-Host ('   libtoxcore.dll <- ' + $coreDll.FullName)
} else {
    throw 'libtoxcore.dll not found in build tree or C:\toxcore'
}

$cacheDir = Join-Path $root "runtime-cache"
if (Test-Path $cacheDir) {
    Get-ChildItem $cacheDir -Filter "*.dll" | ForEach-Object {
        Copy-Item $_.FullName $deployDir -Force
    }
    Write-Host "   Restored from runtime-cache" -ForegroundColor Green
} else {
    Get-ChildItem "$MINGW\*.dll" | ForEach-Object {
        Copy-Item $_.FullName $deployDir -Force
    }
    New-Item -ItemType Directory -Path $cacheDir -Force | Out-Null
    Get-ChildItem $deployDir -Filter "*.dll" | ForEach-Object {
        Copy-Item $_.FullName $cacheDir -Force
    }
    Write-Host "   Copied from MinGW and cached to runtime-cache" -ForegroundColor Yellow
}

# Step 5b: Overwrite toxcore.dll with freshly built one
$toxcoreDll = Join-Path $toxcoreInstall "bin\libtoxcore.dll"
if (Test-Path $toxcoreDll) {
    Copy-Item $toxcoreDll $deployDir -Force
    Copy-Item $toxcoreDll (Join-Path $cacheDir "libtoxcore.dll") -Force
    Write-Host "   Overwritten with libtoxcore.dll ($((Get-Item $toxcoreDll).Length) bytes)" -ForegroundColor Green
} else {
    Write-Host "   Warning: libtoxcore.dll not found, using cached version" -ForegroundColor Yellow
}

Write-Host "   Total $((Get-ChildItem $deployDir -Filter *.dll).Count) DLLs" -ForegroundColor Green

# Step 5b2: CRITICAL - Copy vulkan-1.dll (Qt6Gui needs it; missing = crash on startup)
Write-Host "=== Check vulkan-1.dll ===" -ForegroundColor Cyan
$vulkanDll = Join-Path $deployDir "vulkan-1.dll"
if (-not (Test-Path $vulkanDll)) {
    $sysVulkan = "C:\Windows\System32\vulkan-1.dll"
    if (Test-Path $sysVulkan) {
        Copy-Item $sysVulkan $deployDir -Force
        Write-Host "   vulkan-1.dll -> deploy\bin (from System32)" -ForegroundColor Green
    } else {
        Write-Host "   ERROR: vulkan-1.dll NOT FOUND in System32! Users will crash on startup!" -ForegroundColor Red
        throw "vulkan-1.dll missing - cannot build installer"
    }
} else {
    Write-Host "   vulkan-1.dll already present" -ForegroundColor Green
}

# Step 5c: Deploy auto-update tools (updater.exe + bspatch.exe) into deploy\bin
Write-Host "=== Deploy updater tools ===" -ForegroundColor Cyan
$winToolsDir = Join-Path $root "tools\win-tools"
if (Test-Path (Join-Path $winToolsDir "updater.exe")) {
    Copy-Item (Join-Path $winToolsDir "updater.exe") $deployDir -Force
    Write-Host "   updater.exe -> deploy\bin" -ForegroundColor Green
} else {
    Write-Host "   WARNING: updater.exe missing, run tools\build_win_tools.ps1 first" -ForegroundColor Yellow
}
if (Test-Path (Join-Path $winToolsDir "bspatch.exe")) {
    Copy-Item (Join-Path $winToolsDir "bspatch.exe") $deployDir -Force
    Write-Host "   bspatch.exe -> deploy\bin" -ForegroundColor Green
} else {
    Write-Host "   WARNING: bspatch.exe missing, run tools\build_win_tools.ps1 first" -ForegroundColor Yellow
}

# 从 CMakeLists.txt 的 project(... VERSION x.y.z) 取版本号。
#
# 不用正则：实测在此环境下 -match 对该行返回 False，
# 而同样字符串的 .Contains('VERSION') 为 True —— 正则匹配不可靠。
# project() 参数分行书写，故在 project( 之后的 5 行内找含 VERSION 的行，
# 再按空白切分取第一段形如 x.y.z 的字段。
$appVer = $null
$cmLines = Get-Content (Join-Path $root "CMakeLists.txt")
for ($i = 0; $i -lt $cmLines.Count -and -not $appVer; $i++) {
    if ($cmLines[$i].Contains("project")) {
        for ($j = $i; $j -lt [Math]::Min($i + 5, $cmLines.Count); $j++) {
            $ln = $cmLines[$j]
            if ($ln.Contains("VERSION")) {
                foreach ($tok in ($ln -split '\s+')) {
                    $t = $tok.Trim()
                    if ($t -match '^[0-9]+\.[0-9]+\.[0-9]+$') {
                        $appVer = $t
                        break
                    }
                }
            }
            if ($appVer) { break }
        }
    }
}
if (-not $appVer) { $appVer = "2610.29" }
Set-Content -Path (Join-Path $deployDir "updater.ver") -Value $appVer -Encoding ASCII -NoNewline
Write-Host "   updater.ver -> $appVer" -ForegroundColor Green

# Step 6: NSIS installer
Write-Host "=== NSIS package ===" -ForegroundColor Cyan
$env:PATH = "$MINGW;$env:PATH;$NSIS"
& "$NSIS\makensis.exe" (Join-Path $root "platform\windows\installer.nsi")
if (-not $?) { throw "NSIS package failed" }

# Step 7: Copy to desktop
Write-Host "=== Copy to desktop ===" -ForegroundColor Cyan
Copy-Item $installerPath $desktopPath -Force

Write-Host "`nDone! Installer: $desktopPath\$installerName" -ForegroundColor Green
$size = [math]::Round((Get-Item "$desktopPath\$installerName").Length / 1MB, 1)
Write-Host "   Size: $size MB"
