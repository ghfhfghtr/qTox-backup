# qTox 绿色版 DLL 依赖清单

> 本清单通过 `objdump -p` 递归解析 `qtox.exe` 及所有 Qt 插件的真实依赖树生成，
> 已剔除 Windows 系统自带 DLL（KERNEL32/USER32/api-ms-win-* 等）。
> 按此清单复制即为**可运行的最小文件集**。

## 生成/校验方式
- 工具：`C:\msys64\ucrt64\bin\objdump.exe -p`
- 起点：`qtox.exe` + `platforms/imageformats/iconengines/styles/tls/generic/networkinformation` 各插件 DLL
- 递归解析导入表，仅保留 `deploy\bin` 内实际存在的 DLL

## 重要说明（为什么文件数比 136 多）
- 本机 MSYS2/UCRT64 的 **ffmpeg 是全功能版**，`avcodec-62.dll` / `avformat-62.dll` 硬链接了
  大量可选编解码器（whisper/ggml/vulkan/shaderc/libplacebo/dav1d/aom/x264/x265 等）。
- 这些库**看似与 qTox 无关，但被 avcodec 硬依赖**，删除会导致 avcodec 加载失败、qTox 无法启动，
  因此**必须保留**。
- 若要真正减到 ~136 个，需改用精简版 ffmpeg 重新编译（风险较高，暂不建议）。
- 当前清单（根目录 133 + 插件 13 = 共 146 个）是这套 ffmpeg 下**能安全运行的最小集**。

## 已确认「不需要」并可安全删除的类别（共 128 个）
以下与 qTox 运行无关，不在导入链上，可删：
- Python：`libpython3*`、`libPyImath*`
- Tcl/Tk：`tcl86.dll`、`tk86.dll`
- 独立 ggml-cpu-* 变体、ggml-blas/opencl/vulkan/rpc、glslang、SPIRV-Tools、libparakeet
- OpenEXR / OpenBLAS / libhwy_contrib/test / libmysofa
- 网络流媒体附加：libcurl / libssh2 / librhash / nghttp2/3 / ngtcp2* / libuv / libcares / libpsl
- 开发/调试类 Qt 模块：Qt6Designer(Components) / Qt6Help / Qt6Test / Qt6UiTools
- **未使用的 Qt 模块**：Qt6Concurrent / Qt6OpenGL(Widgets) / Qt6PrintSupport / Qt6Sql / Qt6SvgWidgets
  （qtox.exe 仅链接 Core/DBus/Gui/Network/Svg/Widgets/Xml）
- `SDL2.dll`（音频走 OpenAL，非 SDL）
- `libsqlite3-0.dll`（qTox 用 libsqlcipher-0.dll 加密数据库，非普通 sqlite）
- ncurses/readline/termcap 系、libpcre2-32/posix、libmpdec/mpfr/mpc、libtiffxx、libturbojpeg 等

## TLS 说明
- TLS 使用 Windows 原生 schannel（bcrypt/crypt32/ncrypt/Secur32，系统自带）+ certonly 后端。
- 无需 openssl 后端插件；`libcrypto-3-x64.dll` 已因 sqlcipher 等依赖而保留。

---

## 一、根目录必需 DLL（133 个）
放在 `deploy\bin\` 根目录：

```
avcodec-62.dll
avdevice-62.dll
avfilter-11.dll
avformat-62.dll
avutil-60.dll
ggml.dll
ggml-base.dll
libaom.dll
libass-9.dll
libb2-1.dll
libbluray-3.dll
libbrotlicommon.dll
libbrotlidec.dll
libbrotlienc.dll
libbz2-1.dll
libcaca-0.dll
libcairo-2.dll
libcairo-gobject-2.dll
libcrypto-3-x64.dll
libdatrie-1.dll
libdav1d-7.dll
libdbus-1-3.dll
libdeflate.dll
libdouble-conversion.dll
libdovi.dll
libexif-12.dll
libexpat-1.dll
libffi-8.dll
libfontconfig-1.dll
libfreetype-6.dll
libfribidi-0.dll
libgcc_s_seh-1.dll
libgdk_pixbuf-2.0-0.dll
libgio-2.0-0.dll
libglib-2.0-0.dll
libgme.dll
libgmodule-2.0-0.dll
libgmp-10.dll
libgnutls-30.dll
libgobject-2.0-0.dll
libgomp-1.dll
libgraphite2.dll
libgsm.dll
libharfbuzz-0.dll
libhogweed-7.dll
libhwy.dll
libiconv-2.dll
libicudt78.dll
libicuin78.dll
libicuuc78.dll
libidn2-0.dll
libintl-8.dll
libjbig-0.dll
libjpeg-8.dll
libjxl.dll
libjxl_cms.dll
libjxl_threads.dll
liblc3-1.dll
liblcms2-2.dll
libLerc.dll
liblzma-5.dll
libmd4c.dll
libmodplug-1.dll
libmp3lame-0.dll
libnettle-9.dll
libogg-0.dll
libopenal-1.dll
libopencore-amrnb-0.dll
libopencore-amrwb-0.dll
libopenjp2-7.dll
libopus-0.dll
libp11-kit-0.dll
libpango-1.0-0.dll
libpangocairo-1.0-0.dll
libpangoft2-1.0-0.dll
libpangowin32-1.0-0.dll
libpcre2-16-0.dll
libpcre2-8-0.dll
libpixman-1-0.dll
libplacebo-360.dll
libpng16-16.dll
libqrencode.dll
librav1e.dll
librsvg-2-2.dll
librtmp-1.dll
libshaderc_shared.dll
libsharpyuv-0.dll
libsodium-26.dll
libsoxr.dll
libspeex-1.dll
libspirv-cross-c-shared.dll
libsqlcipher-0.dll
libsrt.dll
libssh.dll
libstdc++-6.dll
libSvtAv1Enc-4.dll
libtasn1-6.dll
libthai-0.dll
libtheoradec-2.dll
libtheoraenc-2.dll
libtiff-6.dll
libtoxcore.dll
libunibreak-7.dll
libunistring-5.dll
libva.dll
libva_win32.dll
libvidstab.dll
libvorbis-0.dll
libvorbisenc-2.dll
libvpl-2.dll
libvpx-1.dll
libwebp-7.dll
libwebpmux-3.dll
libwhisper-1.dll
libwinpthread-1.dll
libx264-165.dll
libx265-216.dll
libxml2-16.dll
libzimg-2.dll
libzstd.dll
libzvbi-0.dll
Qt6Core.dll
Qt6DBus.dll
Qt6Gui.dll
Qt6Network.dll
Qt6Svg.dll
Qt6Widgets.dll
Qt6Xml.dll
swresample-6.dll
swscale-9.dll
vulkan-1.dll
xvidcore.dll
zlib1.dll
```

## 二、Qt 插件 DLL（13 个，必须保留在对应子目录）
qTox 启动时按目录加载，缺 `platforms\qwindows.dll` 直接无法启动：

```
platforms\qwindows.dll
imageformats\qgif.dll
imageformats\qico.dll
imageformats\qjpeg.dll
imageformats\qsvg.dll
iconengines\qsvgicon.dll
styles\qmodernwindowsstyle.dll
tls\qcertonlybackend.dll
tls\qschannelbackend.dll
generic\qtuiotouchplugin.dll
networkinformation\qnetworklistmanager.dll
networkinformation\qglib.dll
```

> 注：`imageformats` 里的图片格式插件可按需保留（qgif/qico/qjpeg/qsvg 建议全留）。

## 三、非 DLL 资源目录（必须一并携带）
```
qtox.exe
qtox.ini              (便携模式 makeToxPortable=true)
themes\               (界面主题、图标 svg)
smileys\              (表情)
img\                  (图片资源)
audio\                (提示音)
translations\         (界面语言 qm，可选)
resources\
```

---

## 一键部署脚本
见同目录 `复制DLL.ps1`，用法：
```powershell
powershell -ExecutionPolicy Bypass -File deploy\复制DLL.ps1 -Source "C:\msys64\ucrt64\bin" -Dest "D:\qtox绿色版"
```
