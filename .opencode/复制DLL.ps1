# qTox 绿色版 DLL 一键复制脚本
# 根据 DLL依赖清单.md 复制运行所需的 133 个根目录 DLL + 12 个 Qt 插件
#
# 用法示例:
#   powershell -ExecutionPolicy Bypass -File deploy\复制DLL.ps1 -Source "C:\msys64\ucrt64\bin" -Dest "D:\qtox绿色版"
#
# 参数:
#   -Source  DLL 来源目录(默认 C:\msys64\ucrt64\bin)。Qt 插件从 <Source>\..\share\qt6\plugins 或 <Source> 同级 plugins 查找
#   -Dest    目标 bin 目录(将把 DLL 复制到此)

param(
    [string]$Source = "C:\msys64\ucrt64\bin",
    [Parameter(Mandatory = $true)][string]$Dest,
    [string]$ToxcoreDir = "C:\toxcore\bin"   # libtoxcore.dll 来源(不在 msys2 bin 内)
)

$ErrorActionPreference = "Stop"

# ── 根目录必需 DLL(133) ──
$rootDlls = @(
    "avcodec-62.dll","avdevice-62.dll","avfilter-11.dll","avformat-62.dll","avutil-60.dll",
    "ggml.dll","ggml-base.dll","libaom.dll","libass-9.dll","libb2-1.dll","libbluray-3.dll",
    "libbrotlicommon.dll","libbrotlidec.dll","libbrotlienc.dll","libbz2-1.dll","libcaca-0.dll",
    "libcairo-2.dll","libcairo-gobject-2.dll","libcrypto-3-x64.dll","libdatrie-1.dll","libdav1d-7.dll",
    "libdbus-1-3.dll","libdeflate.dll","libdouble-conversion.dll","libdovi.dll","libexif-12.dll",
    "libexpat-1.dll","libffi-8.dll","libfontconfig-1.dll","libfreetype-6.dll","libfribidi-0.dll",
    "libgcc_s_seh-1.dll","libgdk_pixbuf-2.0-0.dll","libgio-2.0-0.dll","libglib-2.0-0.dll","libgme.dll",
    "libgmodule-2.0-0.dll","libgmp-10.dll","libgnutls-30.dll","libgobject-2.0-0.dll","libgomp-1.dll",
    "libgraphite2.dll","libgsm.dll","libharfbuzz-0.dll","libhogweed-7.dll","libhwy.dll","libiconv-2.dll",
    "libicudt78.dll","libicuin78.dll","libicuuc78.dll","libidn2-0.dll","libintl-8.dll","libjbig-0.dll",
    "libjpeg-8.dll","libjxl.dll","libjxl_cms.dll","libjxl_threads.dll","liblc3-1.dll","liblcms2-2.dll",
    "libLerc.dll","liblzma-5.dll","libmd4c.dll","libmodplug-1.dll","libmp3lame-0.dll","libnettle-9.dll",
    "libogg-0.dll","libopenal-1.dll","libopencore-amrnb-0.dll","libopencore-amrwb-0.dll","libopenjp2-7.dll",
    "libopus-0.dll","libp11-kit-0.dll","libpango-1.0-0.dll","libpangocairo-1.0-0.dll","libpangoft2-1.0-0.dll",
    "libpangowin32-1.0-0.dll","libpcre2-16-0.dll","libpcre2-8-0.dll","libpixman-1-0.dll","libplacebo-360.dll",
    "libpng16-16.dll","libqrencode.dll","librav1e.dll","librsvg-2-2.dll","librtmp-1.dll","libshaderc_shared.dll",
    "libsharpyuv-0.dll","libsodium-26.dll","libsoxr.dll","libspeex-1.dll","libspirv-cross-c-shared.dll",
    "libsqlcipher-0.dll","libsrt.dll","libssh.dll","libstdc++-6.dll","libSvtAv1Enc-4.dll","libtasn1-6.dll",
    "libthai-0.dll","libtheoradec-2.dll","libtheoraenc-2.dll","libtiff-6.dll","libtoxcore.dll",
    "libunibreak-7.dll","libunistring-5.dll","libva.dll","libva_win32.dll","libvidstab.dll","libvorbis-0.dll",
    "libvorbisenc-2.dll","libvpl-2.dll","libvpx-1.dll","libwebp-7.dll","libwebpmux-3.dll","libwhisper-1.dll",
    "libwinpthread-1.dll","libx264-165.dll","libx265-216.dll","libxml2-16.dll","libzimg-2.dll","libzstd.dll",
    "libzvbi-0.dll","Qt6Core.dll","Qt6DBus.dll","Qt6Gui.dll","Qt6Network.dll","Qt6Svg.dll","Qt6Widgets.dll",
    "Qt6Xml.dll","swresample-6.dll","swscale-9.dll","vulkan-1.dll","xvidcore.dll","zlib1.dll"
)

# ── Qt 插件(子目录 => 文件) ──
$plugins = @{
    "platforms"          = @("qwindows.dll")
    "imageformats"       = @("qgif.dll","qico.dll","qjpeg.dll","qsvg.dll")
    "iconengines"        = @("qsvgicon.dll")
    "styles"             = @("qmodernwindowsstyle.dll")
    "tls"                = @("qcertonlybackend.dll","qschannelbackend.dll")
    "generic"            = @("qtuiotouchplugin.dll")
    "networkinformation" = @("qnetworklistmanager.dll","qglib.dll")
}

if (-not (Test-Path -LiteralPath $Source)) { throw "来源目录不存在: $Source" }
if (-not (Test-Path -LiteralPath $Dest))  { New-Item -ItemType Directory -Path $Dest -Force | Out-Null }

# Qt 插件来源目录探测
$pluginRoot = $null
$candidates = @(
    (Join-Path (Split-Path $Source -Parent) "share\qt6\plugins"),
    (Join-Path $Source "..\lib\qt6\plugins"),
    (Join-Path $Source "..\share\qt6\plugins")
)
foreach ($c in $candidates) { if (Test-Path -LiteralPath $c) { $pluginRoot = (Resolve-Path $c).Path; break } }

$okRoot = 0; $missRoot = @()
foreach ($d in $rootDlls) {
    $s = Join-Path $Source $d
    if (Test-Path -LiteralPath $s) { Copy-Item -LiteralPath $s -Destination (Join-Path $Dest $d) -Force; $okRoot++ }
    else { $missRoot += $d }
}
Write-Output "根目录 DLL: 复制 $okRoot / $($rootDlls.Count)"
if ($missRoot.Count) { Write-Output ("  [缺失] " + ($missRoot -join ", ")) }

$okPlug = 0; $missPlug = @()
foreach ($sub in $plugins.Keys) {
    $destSub = Join-Path $Dest $sub
    if (-not (Test-Path -LiteralPath $destSub)) { New-Item -ItemType Directory -Path $destSub -Force | Out-Null }
    foreach ($f in $plugins[$sub]) {
        $found = $null
        if ($pluginRoot) { $p = Join-Path $pluginRoot "$sub\$f"; if (Test-Path -LiteralPath $p) { $found = $p } }
        if (-not $found) { $p2 = Join-Path $Source "$sub\$f"; if (Test-Path -LiteralPath $p2) { $found = $p2 } }
        if ($found) { Copy-Item -LiteralPath $found -Destination (Join-Path $destSub $f) -Force; $okPlug++ }
        else { $missPlug += "$sub\$f" }
    }
}
Write-Output "Qt 插件: 复制 $okPlug / 13"
if ($missPlug.Count) { Write-Output ("  [缺失] " + ($missPlug -join ", ")) }

# ── UCRT 运行时 (老 Windows 无系统 UCRT, 需自携带) ──
# ucrt64 工具链编译的程序依赖 api-ms-win-crt-*.dll + ucrtbase.dll,
# 在新 Win10/11 由 System32 提供, 但 Win7/8.1/精简版缺。从 Windows SDK
# Redist (需已安装 "Windows SDK" 含 UCRT Redistributable) 补齐。
$ucrtRedist = "C:\Program Files (x86)\Windows Kits\10\Redist\10.0.26100.0\ucrt\DLLs\x64"
$okUcrt = 0; $missUcrt = @()
foreach ($u in (Get-ChildItem -LiteralPath $ucrtRedist -Filter "api-ms-win-crt-*.dll" -ErrorAction SilentlyContinue)) {
    Copy-Item -LiteralPath $u.FullName -Destination (Join-Path $Dest $u.Name) -Force; $okUcrt++
}
if (Test-Path -LiteralPath (Join-Path $ucrtRedist "ucrtbase.dll")) {
    Copy-Item -LiteralPath (Join-Path $ucrtRedist "ucrtbase.dll") -Destination (Join-Path $Dest "ucrtbase.dll") -Force; $okUcrt++
}
Write-Output "UCRT 运行时: 复制 $okUcrt ($ucrtRedist)"
if ($okUcrt -eq 0) { Write-Output "  [警告] 未找到 UCRT Redist, 若部署到 Win7/8.1 会缺 api-ms-win-crt DLL" }

Write-Output ""
Write-Output "完成。请另外确保携带: qtox.exe / qtox.ini / themes / smileys / img / audio / translations / resources"
