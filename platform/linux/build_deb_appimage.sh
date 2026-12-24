#!/bin/bash
# build_deb_appimage.sh - qTox Debian (deb) + AppImage 打包
#
# 自包含方案: Qt 全部依赖 + 插件依赖 + xcb/X11 库全部打进包内, 只用目标机的 glibc,
# 一份包通吃 Debian 12 / 13 及各发行版。
#
# 用法:
#   bash platform/linux/build_deb_appimage.sh              # 组装 AppDir + 打 deb + 打 AppImage
#   bash platform/linux/build_deb_appimage.sh --deb        # 只打 deb
#   bash platform/linux/build_deb_appimage.sh --appimage   # 只打 AppImage
#   SKIP_APPBUNDLE=1 bash ... --deb                        # 不重组 AppDir, 直接重打 deb
#
# 环境变量:
#   SRC             源码目录 (默认: 本脚本 ../..)
#   BUILD           qtox ELF 构建目录 (默认: $HOME/qtox_build)
#   VER             版本号 (默认: 从 CMakeLists.txt 抓)
#   APPDIR          AppDir 路径 (默认: $HOME/AppDir)
#   APPIMAGETOOL    appimagetool 路径 (默认: /tmp/appimagetool)
#   SKIP_APPBUNDLE=1 跳过 AppDir 组装, 复用已有 $APPDIR

set -euo pipefail

# 坑3: WSL 下 Windows 的 HOME 会污染 $HOME, 脚本里所有 $HOME 路径会全错
export HOME="${HOME:-/root}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="${SRC:-$(cd "$SCRIPT_DIR/../.." && pwd)}"
BUILD="${BUILD:-$HOME/qtox_build}"
APPDIR="${APPDIR:-$HOME/AppDir}"
APPDIR_DEB="${APPDIR}.deb"
APPIMAGETOOL="${APPIMAGETOOL:-/tmp/appimagetool}"
SKIP_APPBUNDLE="${SKIP_APPBUNDLE:-0}"
OUTPUT_DIR="${OUTPUT_DIR:-$HOME}"
mkdir -p "$OUTPUT_DIR"

DO_DEB=1
DO_APPIMAGE=1
case "${1:-}" in
    --deb)      DO_APPIMAGE=0 ;;
    --appimage) DO_DEB=0 ;;
    "")         ;;
    *) echo "未知参数: $1 (可用: --deb / --appimage)"; exit 1 ;;
esac

# 版本号: 与 CMakeLists.txt / installer.nsi / Windows 脚本保持一致, 不手写
if [ -z "${VER:-}" ]; then
    VER="$(grep -m1 -E '^[[:space:]]*VERSION[[:space:]]+[0-9]' "$SRC/CMakeLists.txt" \
          | grep -oE '[0-9]+(\.[0-9]+)+' | head -1 || true)"
fi
[ -n "$VER" ] || { echo "错误: 抓不到版本号, 请用 VER=xxx.yy 指定"; exit 1; }

echo "=== qTox 打包 ==="
echo "源码:   $SRC"
echo "构建:   $BUILD"
echo "版本:   $VER"
echo "AppDir: $APPDIR"

# ---------------------------------------------------------------- 工具函数

# 从 ldd 输出里抽出所有绝对路径依赖 (同时覆盖 "=> /path" 和裸 "/path" 两种形态)
collect_libs() {
    ldd "$1" 2>/dev/null | awk '{
        for (i = 1; i <= NF; i++) {
            if ($i == "=>" && $(i + 1) ~ /^\//) print $(i + 1);
            else if ($i ~ /^\//) print $i;
        }
    }' | sort -u
}

# 拷库到 AppDir/usr/lib, 按 basename 去重 (已存在直接跳过)
copy_lib() {
    local so="$1"
    local base
    base="$(basename "$so")"
    [ -e "$APPDIR/usr/lib/$base" ] && return 0
    cp -L "$so" "$APPDIR/usr/lib/$base" 2>/dev/null || return 0
    chmod 0755 "$APPDIR/usr/lib/$base" 2>/dev/null || true
    return 0
}

# ------------------------------------------------------- 1. 组装 AppDir

assemble_appdir() {
    if [ "$SKIP_APPBUNDLE" = "1" ] && [ -d "$APPDIR" ]; then
        echo ">>> SKIP_APPBUNDLE=1, 复用已有 AppDir"
        return 0
    fi
    if [ ! -x "$BUILD/qtox" ]; then
        echo "错误: 找不到 $BUILD/qtox (ELF)。先编译: cmake -G Ninja && ninja -j2"
        exit 1
    fi

    echo ">>> [1/7] 创建 AppDir 骨架"
    rm -rf "$APPDIR"
    mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/plugins" \
             "$APPDIR/usr/share" "$APPDIR/usr/lib/qtox/app"

    echo ">>> [2/7] 拷主程序 (真实 ELF) + updater.sh"
    cp "$BUILD/qtox" "$APPDIR/usr/bin/qtox"
    chmod 0755 "$APPDIR/usr/bin/qtox"
    # 限定 Qt 插件根目录，避免目标机的不同 Qt 版本插件混入搜索路径。
    cat > "$APPDIR/usr/bin/qt.conf" <<'QTCONF'
[Paths]
Prefix=..
Plugins=plugins
Libraries=lib
QTCONF

    # 注意: 这里**不能**剥 RUNPATH。CMake 用 -DCMAKE_PREFIX_PATH=/opt/toxcore 构建,
    # RUNPATH=/opt/toxcore/lib 正是第 [4/7] 步 ldd 能定位到随包库的唯一线索。
    # 先剥再收集 → ldd 报 "libtoxcore.so.2 => not found" → 该库被静默漏掉。
    # 剥除动作放在 [6/7] 依赖收集之后(见下)。
    # updater.sh 必须和运行中的 qtox 同目录:
    #   客户端用 QFileInfo(applicationFilePath()).absolutePath() 定位它
    #   AppImage -> /tmp/.mount_*/usr/bin/updater.sh
    #   deb     -> ~/.local/share/qtox/app/updater.sh (由 wrapper 从种子刷新)
    install -m 0755 "$SRC/src/updater/updater.sh" "$APPDIR/usr/bin/updater.sh"
    install -m 0755 "$SRC/src/updater/updater.sh" "$APPDIR/usr/lib/qtox/app/updater.sh"
    # AppImage 自包含: bspatch 必须与 updater.sh 同目录(usr/bin/), 因为 updater.sh
    # 的查找顺序是 $(dirname $0)/bspatch -> /usr/bin/bspatch -> /usr/local/bin/bspatch。
    # 缺了它 AppImage 用户应用不了增量更新(会报 "bspatch 未找到")。
    # deb 侧则相反, 见铁律 #14: bspatch 放种子目录, 绝不能进 /usr/bin。
    if command -v bspatch > /dev/null 2>&1; then
        cp -L "$(command -v bspatch)" "$APPDIR/usr/bin/bspatch"
    else
        echo "    警告: 找不到 bspatch, AppImage 增量更新不可用 (apt install bsdiff)"
        : > "$APPDIR/usr/bin/bspatch"
    fi
    chmod 0755 "$APPDIR/usr/bin/bspatch"

    echo ">>> [3/7] 拷 Qt 插件 (含 sqldrivers/sqlcipher 与 platforms/libqxcb)"
    local QT_PLUGINS=""
    if command -v qtpaths6 > /dev/null 2>&1; then
        QT_PLUGINS="$(qtpaths6 --query QT_INSTALL_PLUGINS 2>/dev/null || true)"
    fi
    if [ -z "$QT_PLUGINS" ] || [ ! -d "$QT_PLUGINS" ]; then
        for cand in /usr/lib/x86_64-linux-gnu/qt6/plugins /usr/lib/qt6/plugins \
                    /usr/lib/x86_64-linux-gnu/qt6 /usr/lib/qt6; do
            [ -d "$cand/platforms" ] && { QT_PLUGINS="$cand"; break; }
        done
    fi
    if [ -z "$QT_PLUGINS" ]; then
        echo "错误: 找不到 Qt6 插件目录, 请装 qt6-base-dev 等 dev 包"
        exit 1
    fi
    echo "    插件源: $QT_PLUGINS"
    cp -r "$QT_PLUGINS/." "$APPDIR/usr/plugins/"

    # Qt6 基础插件通常仅带 IBus/Compose。双包隔离宿主 Qt 插件，缺少
    # Fcitx5 时会令使用 Fcitx 的用户无法输入中文，因此必须随包携带。
    local FCITX_PLUGIN=""
    FCITX_PLUGIN="$(find /usr/lib /lib -path '*/platforminputcontexts/libfcitx5platforminputcontextplugin.so' \
        -type f -print -quit 2>/dev/null || true)"
    if [ -z "$FCITX_PLUGIN" ]; then
        echo "错误: 缺少 Fcitx5 Qt6 输入法插件；请安装 fcitx5-frontend-qt6 后重新打包。"
        exit 1
    fi
    mkdir -p "$APPDIR/usr/plugins/platforminputcontexts"
    cp -L "$FCITX_PLUGIN" "$APPDIR/usr/plugins/platforminputcontexts/"
    echo "    已加入 Fcitx5 Qt6 输入法插件: $FCITX_PLUGIN"

    # 坑1: 递归收集依赖, 范围必须覆盖 usr/lib + usr/plugins + usr/bin
    # 漏掉 usr/plugins → libqxcb.so / libQt6XcbQpa.so.6 的依赖 (libxcb-icccm 等 40+)
    # → 目标机 GUI 不启动且无任何报错
    #
    # 坑2: find 必须把主程序 qtox 本身也算进去!
    # 主程序名是 "qtox", 不匹配 '*.so' / '*.so.*', 之前被整个漏掉 → 从没被 ldd 过
    # → 只被 Qt 插件用到的直接依赖全丢: libtoxcore(群组修复) / libsqlcipher(加密 profile)
    #    / libQt6Xml / libQt6MultimediaWidgets / libavdevice / libexif / libqrencode
    #    / libXss / libopenal 共 9 个
    # → 目标机 loader 直接报 "libtoxcore.so.2: cannot open shared object file", qtox 起不来
    echo ">>> [4/7] 递归收集依赖 (5 轮收敛, 含主程序 qtox)"
    local round added f so base
    for round in 1 2 3 4 5; do
        added=0
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            while IFS= read -r so; do
                [ -n "$so" ] || continue
                base="$(basename "$so")"
                if [ ! -e "$APPDIR/usr/lib/$base" ]; then
                    copy_lib "$so" && added=$((added + 1))
                fi
            done < <(collect_libs "$f")
        done < <(find "$APPDIR/usr/lib" "$APPDIR/usr/plugins" "$APPDIR/usr/bin" \
                      -type f \( -name '*.so' -o -name '*.so.*' -o -name 'qtox' \) 2>/dev/null)
        echo "    第 $round 轮: 新增 $added"
        [ "$added" -eq 0 ] && break
    done

    # 坑1 续: dlopen 加载的库 ldd 抓不到, 必须显式列全, 否则部分系统报
    # "Could not load Qt platform plugin xcb"
    echo ">>> [5/7] 显式复制 xcb / X11 / xkb / wayland 库 (dlopen 加载)"
    local EXPLICIT_LIBS="libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libxcb-util1 \
libxcb-cursor0 libxcb-glx0 libxcb-present0 libxcb-sync1 libxcb-xfixes0 libxcb-dri2-0 \
libxcb-dri3-0 libxcb-shm0 libxcb-randr6 libxcb-composite0 libxcb-damage0 libxcb-xv0 \
libxkbcommon0 libxkbcommon-x11-0 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
libX11-xcb1 libX11 libXext6 libXrender1 libXi6 libXrandr2 libXfixes3 libXcursor1 \
libXinerama1 libXtst6 libSM6 libICE6 libsm6 libice6 libfontconfig1 libfreetype6 \
libharfbuzz0b libgraphite2-3 libpng16-16 libjpeg62-turbo libbrotlidec1 \
libbrotlicommon1 libglib-2.0-0 libgobject-2.0-0 libgio-2.0-0 libgmodule-2.0-0 \
libgl1 libglx0 libglapi-mesa libEGL1 libxshmfence1 libmd4c0 libdbus-1-3 \
libpcre2-8-0 libexpat1 libuuid1 libzstd1 libbrotli1 libcap2"
    local l d
    for l in $EXPLICIT_LIBS; do
        for d in /usr/lib/x86_64-linux-gnu /lib/x86_64-linux-gnu /usr/lib /lib; do
            if [ -e "$d/$l" ]; then copy_lib "$d/$l"; break; fi
        done
    done

    # 坑2: 剔除 glibc 核心库 (目标机用自己更完整的 glibc, 避免 stack smashing)
    #      绝不能删 libstdc++ / libgcc_s: 那是 bookworm 编的 C++ 运行栈,
    #      删了目标机回退到自己的版本, 与包内 Qt 不匹配 → 登录窗口挂起
    echo ">>> [6/7] 剔除 glibc 核心库 (保留 libstdc++ / libgcc_s)"
    ( cd "$APPDIR/usr/lib" && rm -f \
        libc.so* libm.so* libpthread.so* libdl.so* librt.so* libresolv.so* \
        libutil.so* ld-linux* libnsl.so* libmvec.so* libanl.so* \
        libBrokenLocale.so* libthread_db.so* libSegFault.so* libpcprofile.so* )

    # 坑6: 依赖收集**做完之后**再剥构建机 RUNPATH。顺序不能颠倒:
    #   先剥 → 第 [4/7] 步 ldd 找不到 /opt/toxcore/lib/libtoxcore.so.2 → 该库漏打包。
    #   后剥 → 收集时 RUNPATH 完好, 库能被定位; 出包时目标机上 RUNPATH 已无,
    #          随包库只能靠 wrapper/AppRun 设的 LD_LIBRARY_PATH, 不会去空目录找。
    echo ">>> [6b/7] 剥除构建机 RUNPATH"
    if command -v patchelf > /dev/null 2>&1; then
        if patchelf --remove-rpath "$APPDIR/usr/bin/qtox" 2>/dev/null; then
            echo "    已剥除 (目标机无 /opt/toxcore, 留着会去找空目录)"
        else
            echo "    警告: patchelf 去 RUNPATH 失败, 目标机可能加载不到随包库"
        fi
    else
        echo "    警告: 无 patchelf, 无法剥 RUNPATH (装 patchelf 或手动处理)"
    fi

    echo ">>> [7/7] 复制 X11/xkb 数据 + emoji 字体"
    # smileys / sounds / themes / translations 已由 qrc 与 translations_library
    # 编进主二进制 (见 资源前缀 :/smileys/ :/themes/), 无需另拷
    mkdir -p "$APPDIR/usr/share/X11" "$APPDIR/usr/share/fonts"
    if [ -d /usr/share/X11/xkb ]; then
        cp -r /usr/share/X11/xkb "$APPDIR/usr/share/X11/"
    fi
    local f
    for f in NotoColorEmoji.ttf DejaVuSans.ttf; do
        [ -f "$SRC/res/font/$f" ] && cp "$SRC/res/font/$f" "$APPDIR/usr/share/fonts/"
    done
    return 0
}

# ---------------------------------------------------------------- 验证

verify_appdir() {
    local root="$1"
    # kind: deb = 系统种子目录架构; appimage = 自包含镜像
    # 两条通道的 bspatch 位置要求完全不同(见下方铁律 #14), 必须分开校验,
    # 否则 AppImage 会被套上 deb 的种子目录要求而永远校验失败。
    local kind="${2:-deb}"
    local fail=0
    echo ">>> 验证 $root (kind=$kind)"

    # 铁律 #13: 种子必须是真实 ELF, 不能是 wrapper 脚本 (仅 deb 有种子)
    if [ "$kind" = "deb" ] && [ -f "$root/usr/lib/qtox/app/qtox.orig" ]; then
        local kind2
        kind2="$(file -b "$root/usr/lib/qtox/app/qtox.orig" 2>/dev/null || echo "?")"
        case "$kind2" in
            ELF*) echo "    PASS qtox.orig 是 ELF" ;;
            *)    echo "    FAIL qtox.orig 不是 ELF: $kind2"; fail=1 ;;
        esac
    fi

    # 铁律 #14: bspatch 的位置两条通道相反
    #   deb      -> 必须在种子目录 /usr/lib/qtox/app/, 绝不能进 /usr/bin
    #              (系统 bsdiff 包已占用 /usr/bin/bspatch, dpkg 会报 trying to overwrite)
    #   appimage -> 自包含镜像无 dpkg 冲突, updater.sh 在 usr/bin/, 其查找顺序是
    #              $(dirname $0)/bspatch, 所以必须放 usr/bin/bspatch
    if [ "$kind" = "deb" ]; then
        if [ -x "$root/usr/lib/qtox/app/bspatch" ]; then
            echo "    PASS bspatch 在 /usr/lib/qtox/app/"
        else
            echo "    FAIL 缺 /usr/lib/qtox/app/bspatch"; fail=1
        fi
    else
        if [ -x "$root/usr/bin/bspatch" ]; then
            echo "    PASS bspatch 在 usr/bin/ (AppImage 自包含, 供 \$(dirname \$0) 查找)"
        else
            echo "    FAIL 缺 usr/bin/bspatch (AppImage 增量更新会失败)"; fail=1
        fi
    fi

    if [ -x "$root/usr/bin/updater.sh" ]; then
        echo "    PASS usr/bin/updater.sh 可执行"
    else
        echo "    FAIL 缺 usr/bin/updater.sh"; fail=1
    fi

    # 坑2: C++ 运行栈必须在, glibc 核心必须已剔除
    # 库目录: deb 在 usr/lib/qtox/lib (坑7), AppImage 在 usr/lib
    local so cxxdir
    if [ "$kind" = "deb" ]; then cxxdir="$root/usr/lib/qtox/lib"; else cxxdir="$root/usr/lib"; fi
    for so in libstdc++.so.6 libgcc_s.so.1; do
        if ls "$cxxdir/$so" > /dev/null 2>&1; then
            echo "    PASS $so 保留"
        else
            echo "    FAIL $so 被误删"; fail=1
        fi
    done
    if ls "$cxxdir"/libc.so* > /dev/null 2>&1 || ls "$root"/usr/lib/libc.so* > /dev/null 2>&1; then
        echo "    FAIL glibc 核心库未剔除"; fail=1
    else
        echo "    PASS glibc 核心库已剔除"
    fi

    # Qt 的 OpenSSL 后端不是 ELF 直接依赖，而是运行时 dlopen；普通 ldd 无法发现
    # libssl/libcrypto 漏打包或被系统版本混用。Debian 12/13 都要求同一套 OpenSSL 3。
    local plugdir_rel tls_plugin
    if [ "$kind" = "deb" ]; then plugdir_rel="usr/lib/qtox/plugins"; else plugdir_rel="usr/plugins"; fi
    tls_plugin="$root/$plugdir_rel/tls/libqopensslbackend.so"
    if [ ! -f "$tls_plugin" ]; then
        echo "    FAIL 缺 TLS 插件 libqopensslbackend.so"; fail=1
    elif [ ! -f "$cxxdir/libcrypto.so.3" ] || [ ! -f "$cxxdir/libssl.so.3" ]; then
        echo "    FAIL TLS 插件缺少成对的 OpenSSL 3 库"; fail=1
    elif ! env -u LD_PRELOAD LD_LIBRARY_PATH="$cxxdir" \
        LD_PRELOAD="$cxxdir/libcrypto.so.3:$cxxdir/libssl.so.3" \
        ldd "$tls_plugin" 2>/dev/null | grep -q 'libQt6Network.so.6 =>'; then
        echo "    FAIL TLS 插件无法在包内库环境解析"; fail=1
    else
        echo "    PASS TLS 插件与包内 OpenSSL 3 成对可加载"
    fi

    # 核验真实随包核心库能力；只看版本号或 ldd 无法发现控制消息实现缺失。
    if env LD_LIBRARY_PATH="$cxxdir" python3 - "$cxxdir/libtoxcore.so.2" <<'PYCORE'
import ctypes,sys
library=ctypes.CDLL(sys.argv[1])
query=library.tox_message_type_is_supported
query.argtypes=[ctypes.c_uint8]
query.restype=ctypes.c_bool
assert query(0) and query(1) and query(2) and not query(255)
PYCORE
    then
        echo "    PASS 核心库完整支持控制消息"
    else
        echo "    FAIL 核心库缺少控制消息能力，请先补齐并重建 toxcore"; fail=1
    fi

    # 坑2 校验: 主程序 qtox 的每个直接依赖都必须在包里(除 glibc 核心, 目标机自带)。
    # 这条能挡住"主程序没被 ldd → 只被 qtox 需要的库全丢"这类漏打包。
    # 后果极重: 目标机 loader 报 libtoxcore.so.2 not found, qtox 根本起不来。
    # 库目录: deb 在 usr/lib/qtox/lib (坑7), AppImage 在 usr/lib, 两个都要查。
    local qn qneed libdirs
    # 必须锁定真 ELF, 不能靠 `find -name qtox | head -1` 的顺序:
    # deb 里 usr/bin/qtox 是 wrapper 脚本(也名叫 qtox), 拿它跑 readelf/ldd
    # 分别得到"无 NEEDED"和"not a dynamic executable" → 下面两条校验全假 PASS。
    # 教训: 校验对象错了, 比没有校验更危险。
    qn=""
    local cand
    while IFS= read -r cand; do
        if file -b "$cand" 2>/dev/null | grep -q '^ELF'; then qn="$cand"; break; fi
    done < <(find "$root" -name 'qtox' -o -name 'qtox.orig' 2>/dev/null | sort)
    if [ -n "$qn" ]; then
        echo "    (校验主程序: ${qn#"$root"/})"
    fi
    if [ -n "$qn" ]; then
        local missing=""
        if [ "$kind" = "deb" ]; then
            libdirs="usr/lib/qtox/lib usr/lib"
        else
            libdirs="usr/lib"
        fi
        while read -r qneed; do
            case "$qneed" in
                libc.so.6|libm.so.6|linux-vdso*|"") continue ;;
                # 动态链接器本身（interpreter）由目标机 glibc 提供，
                # 与 libc.so.6 同属"绝不该打进包"的系统核心文件。
                # 它常以 NEEDED 条目形式出现在 readelf -d 输出里，
                # 漏掉会让自检误判"依赖缺失"而拒绝打包（实测卡住 deb）。
                ld-linux-x86-64.so.2|ld-linux.so.2|ld64.so.1|ld64.so.2) continue ;;
            esac
            local found=0 d
            for d in $libdirs; do
                if [ -e "$root/$d/$qneed" ]; then found=1; break; fi
            done
            [ "$found" = "1" ] || missing="$missing $qneed"
        done < <(readelf -d "$qn" 2>/dev/null | awk '/NEEDED/{print $NF}' | tr -d '[]')
        if [ -n "$missing" ]; then
            echo "    FAIL 主程序依赖缺失:$missing"; fail=1
        else
            echo "    PASS 主程序直接依赖齐全"
        fi

        # 坑6 校验: 不能残留构建机 RUNPATH。目标机没有 /opt/toxcore,
        # 留着它会让 loader 去不存在的目录找库, 掩盖真实的库路径问题。
        # 只看 RPATH/RUNPATH 行 —— NEEDED 行里的 [libtoxcore.so.2] 不算。
        if readelf -d "$qn" 2>/dev/null | grep -iE '\(R?RUN?PATH\)' | grep -qi 'toxcore'; then
            echo "    FAIL 主程序仍带构建机 RUNPATH(/opt/toxcore):"
            readelf -d "$qn" 2>/dev/null | grep -iE '\(R?RUN?PATH\)' | sed 's/^/        /'
            fail=1
        else
            echo "    PASS 无构建机 RUNPATH"
        fi

        # 坑6 校验(最硬的一条): 真按目标机的库路径做一次 ldd 闭环。
        # 只用随包目录, 屏蔽掉构建机的 /opt/toxcore, 模拟干净目标机。
        if [ "$kind" = "deb" ]; then
            loadtest_dirs="$root/usr/lib/qtox/lib"
        else
            loadtest_dirs="$root/usr/lib"
        fi
        local notfound
        notfound="$(env -u LD_LIBRARY_PATH LD_LIBRARY_PATH="$loadtest_dirs" \
                    ldd "$qn" 2>/dev/null | grep 'not found' || true)"
        if [ -n "$notfound" ]; then
            echo "    FAIL 模拟目标机加载失败(随包库不闭环):"
            echo "$notfound" | sed 's/^/        /'
            fail=1
        else
            echo "    PASS 模拟目标机加载闭环(仅靠随包库)"
        fi
    else
        echo "    FAIL 找不到主程序 qtox"; fail=1
    fi

    # 坑3 校验(仅 deb): 包内不得有任何文件被别的系统包拥有, 否则用户机器上
    # dpkg -i 直接失败: "trying to overwrite ..., which is also in package X"。
    # 真实翻车两次: /usr/share/X11/xkb/** 属于 xkb-data; /usr/bin/bspatch 属于 bsdiff。
    # AppImage 自包含不走 dpkg, 不受此限, 所以只对 kind=deb 生效。
    #
    # 注意: 这里必须用 if, 不能写成 `a && b && echo` 尾随 && 链。
    # 脚本头部是 set -euo pipefail, 尾随 && 链返回非零会让这个子 shell 直接死掉,
    # 只扫到前几个文件就静默 PASS —— 校验本身失效, 比没有校验更危险。
    if [ "$kind" = "deb" ] && command -v dpkg > /dev/null 2>&1; then
        local clash=""
        while IFS= read -r dpkgown; do
            if [ -n "$dpkgown" ]; then
                clash="$clash $dpkgown"
            fi
        done < <(cd "$root" && find . -type f -not -path './DEBIAN/*' -printf '%P\n' 2>/dev/null \
                  | while read -r p; do
                        if owner="$(dpkg -S "/$p" 2>/dev/null | head -1 | cut -d: -f1)"; then
                            if [ -n "$owner" ] && [ "$owner" != "qtox" ]; then
                                echo "/$p -> $owner"
                            fi
                        fi
                        true
                    done)
        if [ -n "$clash" ]; then
            echo "    FAIL 与系统包抢文件(dpkg -i 会失败):$clash"; fail=1
        else
            echo "    PASS 未与任何系统包抢文件"
        fi
    fi

    # 坑1 + 坑8 校验: 插件依赖闭环 + 插件目录必须和 wrapper/AppRun 指的一致。
    # 插件目录: deb 在 usr/lib/qtox/plugins, AppImage 在 usr/plugins。
    # 库目录同理(坑7): deb 在 usr/lib/qtox/lib, AppImage 在 usr/lib。
    if [ "$kind" = "deb" ]; then
        plugdir_rel="usr/lib/qtox/plugins"; libdir_rel="usr/lib/qtox/lib"
        envfile="$root/usr/bin/qtox"; envdir='$PRIV_DIR'
    else
        plugdir_rel="usr/plugins"; libdir_rel="usr/lib"
        envfile="$root/AppRun"; envdir='$HERE'
    fi
    local plugdir="$root/$plugdir_rel"
    if [ -f "$plugdir/platforms/libqxcb.so" ]; then
        local missing
        missing="$(LD_LIBRARY_PATH="$root/$libdir_rel" ldd "$plugdir/platforms/libqxcb.so" 2>/dev/null \
                   | grep 'not found' || true)"
        if [ -n "$missing" ]; then
            echo "    FAIL libqxcb.so 仍有缺失依赖:"; echo "$missing" | sed 's/^/        /'; fail=1
        else
            echo "    PASS libqxcb.so 依赖闭环"
        fi
    else
        echo "    FAIL 缺 $plugdir_rel/platforms/libqxcb.so"; fail=1
    fi

    # 坑8 校验(本次用户实机翻车点): 入口脚本必须显式导出 QT_PLUGIN_PATH 指到插件目录。
    # AppRun 一直有, deb wrapper 漏了 → Qt 插件路径为空, 启动即 Fatal:
    #   Could not find the Qt platform plugin "xcb" in ""
    # 只校验"插件文件在不在"抓不到这个 —— 两者必须对得上, 所以校验环境变量本身。
    if [ -f "$envfile" ]; then
        if grep -q '^ *\(export \)\?QT_PLUGIN_PATH=' "$envfile" 2>/dev/null; then
            echo "    PASS 入口已导出 QT_PLUGIN_PATH"
        else
            echo "    FAIL $envfile 未导出 QT_PLUGIN_PATH (Qt 找不到平台插件, 点了图标没反应)"; fail=1
        fi
    else
        echo "    FAIL 找不到入口脚本 $envfile"; fail=1
    fi
    # qt.conf 必须跟程序放在一起；环境变量不会替代 Qt 的编译期默认路径。
    local qtconf expected_prefix
    if [ "$kind" = "deb" ]; then
        qtconf="$root/usr/lib/qtox/app/qt.conf"
        expected_prefix='Prefix=/usr/lib/qtox'
        if [ -e "$root/usr/bin/qt.conf" ]; then
            echo "    FAIL 不允许安装全局 /usr/bin/qt.conf"; fail=1
        fi
        if ! grep -Fq 'cp -f "$SEED_DIR/qt.conf" "$PERSONAL_DIR/qt.conf"' "$envfile"; then
            echo "    FAIL 入口未同步个人程序的 Qt 配置"; fail=1
        fi
    else
        qtconf="$root/usr/bin/qt.conf"
        expected_prefix='Prefix=..'
    fi
    if [ -s "$qtconf" ] && grep -Fxq 'Plugins=plugins' "$qtconf" \
        && grep -Fxq "$expected_prefix" "$qtconf"; then
        echo "    PASS 私有 Qt 插件配置齐全"
    else
        echo "    FAIL 缺少私有 Qt 插件配置"; fail=1
    fi

    # 插件目录必须真的有东西, 否则上面那句 PASS 也没意义
    local plugn
    plugn="$(find "$plugdir" -name '*.so' 2>/dev/null | wc -l)"
    if [ "$plugn" -ge 1 ] 2>/dev/null; then
        echo "    PASS 插件目录 $plugdir_rel 有 $plugn 个 .so"
    else
        echo "    FAIL 插件目录 $plugdir_rel 为空或不存在"; fail=1
    fi

    if [ -f "$plugdir/platforminputcontexts/libfcitx5platforminputcontextplugin.so" ]; then
        echo "    PASS 已随包携带 Fcitx5 Qt6 输入法插件"
    else
        echo "    FAIL 缺少 Fcitx5 Qt6 输入法插件（中文输入不可用）"; fail=1
    fi

    # 坑4 校验(仅 deb): 桌面入口 + 图标必须在, 否则开始菜单里没有 qTox。
    if [ "$kind" = "deb" ]; then
        if [ -f "$root/usr/share/applications/io.github.qtox.qTox.desktop" ]; then
            echo "    PASS 桌面入口已装"
        else
            echo "    FAIL 缺 /usr/share/applications/*.desktop (开始菜单不显示)"; fail=1
        fi
        if [ -f "$root/usr/share/icons/hicolor/256x256/apps/qtox.png" ]; then
            echo "    PASS hicolor 图标已装"
        else
            echo "    FAIL 缺 hicolor 图标 (开始菜单无图标)"; fail=1
        fi
        # Exec 必须指向包内真实存在的 wrapper, 且 desktop 文件里 Icon= 要有对应文件
        if grep -q '^Exec=qtox' "$root/usr/share/applications/io.github.qtox.qTox.desktop" 2>/dev/null \
           && [ -x "$root/usr/bin/qtox" ]; then
            echo "    PASS Exec 指向包内 /usr/bin/qtox"
        else
            echo "    FAIL Exec 与 /usr/bin/qtox 不匹配"; fail=1
        fi
    fi

    return $fail
}

# ---------------------------------------------------------------- deb

build_deb() {
    echo ">>> 打 deb"

    # 铁律 #13: 顺序必须先把真实 ELF 拷为 qtox.orig, 再写 wrapper qtox。
    # 先 cat wrapper 再 mv → qtox.orig 变成 511B 脚本 → 启动报
    # "exec: Argument list too long"
    rm -rf "$APPDIR_DEB"
    cp -r "$APPDIR" "$APPDIR_DEB"
    mkdir -p "$APPDIR_DEB/DEBIAN"
    cp "$APPDIR_DEB/usr/bin/qtox" "$APPDIR_DEB/usr/lib/qtox/app/qtox.orig"
    chmod 0755 "$APPDIR_DEB/usr/lib/qtox/app/qtox.orig"
    # 不能把 qt.conf 安装到全局 /usr/bin，配置只随本程序的个人副本分发。
    rm -f "$APPDIR_DEB/usr/bin/qt.conf"
    cat > "$APPDIR_DEB/usr/lib/qtox/app/qt.conf" <<'QTCONF'
[Paths]
Prefix=/usr/lib/qtox
Plugins=plugins
Libraries=lib
QTCONF


    # 坑7: 随包库不能放 /usr/lib/。Debian 的 loader 默认搜索路径是
    # /usr/lib/x86_64-linux-gnu, /lib/x86_64-linux-gnu, /lib, /usr/local/lib
    # —— **不含 /usr/lib**。所以装在 /usr/lib 的 libtoxcore.so.2 / libsqlcipher.so.0
    # 等非系统库, wrapper 不给对 LD_LIBRARY_PATH 就一个都加载不到, qtox 起不来。
    # 挪进私有目录 /usr/lib/qtox/lib, 由 wrapper 显式指过去(与 AppImage 的
    # AppRun 设 $HERE/usr/lib 同一套思路)。

    # 坑8(用户实机翻车): Qt 插件也必须挪进私有目录, 且 wrapper 必须显式设
    # QT_PLUGIN_PATH。原来插件装在 /usr/plugins, 而 wrapper 只设了 LD_LIBRARY_PATH
    # 没设 QT_PLUGIN_PATH → Qt 插件搜索路径为空, 启动直接 Fatal:
    #   Could not find the Qt platform plugin "xcb" in ""
    #   This application failed to start because no Qt platform plugin could be initialized
    # 注意 Qt 还会搜 <exe 目录>/../plugins, 而真实 exe 在
    # ~/.local/share/qtox/app/qtox.bin, 那个 ../plugins 同样不存在 —— 兜不住。
    # 装在 /usr/plugins 还有个隐患: 那不是私有目录, 任何包都能往里塞东西。
    if [ -d "$APPDIR_DEB/usr/lib/qtox/plugins" ]; then
        echo "    usr/lib/qtox/plugins 已存在, 跳过移动"
    elif [ -d "$APPDIR_DEB/usr/plugins" ]; then
        mv "$APPDIR_DEB/usr/plugins" "$APPDIR_DEB/usr/lib/qtox/plugins"
        echo "    已把 $(find "$APPDIR_DEB/usr/lib/qtox/plugins" -type f | wc -l) 个 Qt 插件移入 usr/lib/qtox/plugins"
    fi

    if [ -d "$APPDIR_DEB/usr/lib/qtox/lib" ]; then
        echo "    usr/lib/qtox/lib 已存在, 跳过移动"
    else
        mkdir -p "$APPDIR_DEB/usr/lib/qtox/lib"
        find "$APPDIR_DEB/usr/lib" -maxdepth 1 -type f \( -name '*.so' -o -name '*.so.*' \) \
            -exec mv -t "$APPDIR_DEB/usr/lib/qtox/lib" {} + 2>/dev/null
        echo "    已把 $(find "$APPDIR_DEB/usr/lib/qtox/lib" -type f | wc -l) 个随包库移入 usr/lib/qtox/lib"
    fi

    # 坑3: deb 不能带 /usr/share/X11/xkb/** —— 那 289 个文件属于系统包 xkb-data,
    # dpkg 会拒绝覆盖并报 "trying to overwrite ..., which is also in package xkb-data"。
    # 正确做法是声明依赖, 由系统提供 (桌面 Linux 必有)。AppImage 自包含, 保留即可。
    # 注意 usr/share/fonts/*.ttf 是仓库自带字体走扁平路径, 与系统的 truetype/<厂商>/

    # 子目录不撞路径, 可以留。
    rm -rf "$APPDIR_DEB/usr/share/X11"
    echo "    已移除 usr/share/X11 (xkb-data 由 Depends 提供)"

    # 坑5: AppImage 的 bspatch 在 usr/bin/ (自包含, 供 $(dirname $0) 查找),
    # 但 assemble_appdir 是 deb/AppImage 共用的, 所以 APPDIR_DEB 里也混进了
    # usr/bin/bspatch —— 而该路径属于系统包 bsdiff, dpkg -i 直接失败:
    #   trying to overwrite '/usr/bin/bspatch', which is also in package bsdiff
    # deb 的 bspatch 只放种子目录 (铁律 #14), 这里必须删掉 usr/bin 那份。
    rm -f "$APPDIR_DEB/usr/bin/bspatch"
    echo "    已移除 usr/bin/bspatch (deb 的 bspatch 只在种子目录)"

    # 坑4: deb 必须自带桌面入口, 否则开始菜单里根本不出现图标。
    # 装 /usr/share/applications/*.desktop + hicolor 图标, postinst 刷桌面缓存。
    # AppImage 走的是 AppDir 根目录的 qtox.desktop + .DirIcon, 与 deb 这套无关。
    local sz
    mkdir -p "$APPDIR_DEB/usr/share/applications" "$APPDIR_DEB/usr/share/icons/hicolor"
    install -m 0644 "$SRC/platform/linux/io.github.qtox.qTox.desktop" \
        "$APPDIR_DEB/usr/share/applications/io.github.qtox.qTox.desktop"
    # Windows 工作区的 CRLF 不能带入 Linux 桌面入口。
    sed -i 's/\r$//' "$APPDIR_DEB/usr/share/applications/io.github.qtox.qTox.desktop"
    desktop-file-validate "$APPDIR_DEB/usr/share/applications/io.github.qtox.qTox.desktop"
    for sz in 16 24 32 128 192 256; do
        if [ -f "$SRC/img/icons/${sz}x${sz}/qtox.png" ]; then
            mkdir -p "$APPDIR_DEB/usr/share/icons/hicolor/${sz}x${sz}/apps"
            install -m 0644 "$SRC/img/icons/${sz}x${sz}/qtox.png" \
                "$APPDIR_DEB/usr/share/icons/hicolor/${sz}x${sz}/apps/qtox.png"
        fi
    done
    echo "    已装桌面入口 + hicolor 图标 $(find "$APPDIR_DEB/usr/share/icons" -name 'qtox.png' | wc -l) 个尺寸"

    # 铁律 #14: bspatch 放种子目录, 不进 /usr/bin
    if command -v bspatch > /dev/null 2>&1; then
        cp -L "$(command -v bspatch)" "$APPDIR_DEB/usr/lib/qtox/app/bspatch"
    else
        echo "    警告: 找不到 bspatch, 装包后增量更新不可用 (apt install bsdiff)"
        : > "$APPDIR_DEB/usr/lib/qtox/app/bspatch"
        chmod 0755 "$APPDIR_DEB/usr/lib/qtox/app/bspatch"
    fi
    chmod 0755 "$APPDIR_DEB/usr/lib/qtox/app/updater.sh"

    # wrapper: 个人副本架构。种子出厂只读, 个人副本可被 updater 原地替换。
    # 每次启动从种子刷新 updater.sh / bspatch → deb 升级后用户机上
    # updater 自动换新, 不需要用户重装 (阶段一新 updater 的送达路径)
    # 根治 AppArmor 沙箱冲突：不安装 /etc/apparmor.d，卸载时也自动清理残留，确保 wrapper 可正常调用 mkdir/cp/ln/zenity
    cat > "$APPDIR_DEB/usr/bin/qtox" <<'WRAPPER'
#!/bin/sh
# qTox 系统入口 wrapper (由 build_deb_appimage.sh 生成, 请勿手改)
# 个人副本架构: 种子 /usr/lib/qtox/app/qtox.orig 只读出厂, 这里硬链接出
# ~/.local/share/qtox/app/qtox.bin 供 updater 原地替换, 换新不会动 dpkg 管理的种子。
SEED_DIR=/usr/lib/qtox/app
PRIV_DIR=/usr/lib/qtox
PERSONAL_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/qtox/app"

die() {
    # 桌面点图标启动时 stderr 没人看 = "点了没反应"。必须让用户看见。
    echo "qTox 启动失败: $1" >&2
    if [ -n "$DISPLAY" ] || [ -n "$WAYLAND_DISPLAY" ]; then
        if command -v zenity > /dev/null 2>&1; then
            zenity --error --text="qTox 启动失败: $1" 2>/dev/null || true
        elif command -v notify-send > /dev/null 2>&1; then
            notify-send "qTox 启动失败" "$1" 2>/dev/null || true
        fi
    fi
    exit 1
}

[ -f "$SEED_DIR/qtox.orig" ] || die "系统种子缺失: $SEED_DIR/qtox.orig (包没装好, 请重装)"
[ -d "$PRIV_DIR/lib" ]      || die "随包库目录缺失: $PRIV_DIR/lib (包没装好, 请重装)"
[ -f "$PRIV_DIR/plugins/platforms/libqxcb.so" ] \
                              || die "Qt 平台插件缺失: $PRIV_DIR/plugins/platforms/libqxcb.so (包没装好, 请重装)"

mkdir -p "$PERSONAL_DIR" || die "无法创建个人副本目录: $PERSONAL_DIR"

# 自愈: 种子被 dpkg 换掉后, 旧个人副本因为是**硬链接**会继续保活旧 inode,
# 于是永远跑旧二进制(只判 [ ! -x ] 刷不新)。没有任何更新记录(updater.ver 不存在)
# 却又和当前种子不是同一个 inode 时, 判定为陈旧副本, 删掉让下面重链。
# 有更新记录就说明 updater 主动换过, 那是正常的, 不动它。
if [ ! -f "$PERSONAL_DIR/updater.ver" ] && [ -e "$PERSONAL_DIR/qtox.bin" ]; then
    if [ ! "$PERSONAL_DIR/qtox.bin" -ef "$SEED_DIR/qtox.orig" ] 2>/dev/null; then
        echo "qTox: 检测到陈旧个人副本, 重新链接出厂种子..." >&2
        rm -f "$PERSONAL_DIR/qtox.bin"
    fi
fi

# 修复: 手动装包（sudo dpkg -i / apt install）后必须能生效。
# 上面的自愈只在"没有更新记录"时动手；而程序启动时会把 updater.ver 写进个人副本
# 目录，所以正常用过的机器都有这个文件，于是 dpkg 换了系统种子、个人副本还留着旧
# 二进制，用户装了新包却仍在跑旧版本（表现为"新版本的问题还在"）。
# 这里改用文件时间判断：安装包的种子比个人副本新，就说明刚被 dpkg/apt 换过，
# 必须让位给种子；反过来应用内更新过的个人副本比种子新，则照旧保留。
if [ -e "$PERSONAL_DIR/qtox.bin" ] && [ ! "$PERSONAL_DIR/qtox.bin" -ef "$SEED_DIR/qtox.orig" ] 2>/dev/null; then
    if [ "$SEED_DIR/qtox.orig" -nt "$PERSONAL_DIR/qtox.bin" ] 2>/dev/null; then
        echo "qTox: 安装包比个人副本新, 改用新装的程序种子..." >&2
        rm -f "$PERSONAL_DIR/qtox.bin" "$PERSONAL_DIR/updater.ver"
    fi
fi

# 个人程序副本: 种子硬链接, 跨分区回退 cp
if [ ! -x "$PERSONAL_DIR/qtox.bin" ]; then
    ln "$SEED_DIR/qtox.orig" "$PERSONAL_DIR/qtox.bin" 2>/dev/null \
        || cp "$SEED_DIR/qtox.orig" "$PERSONAL_DIR/qtox.bin" \
        || die "无法建立个人副本: $PERSONAL_DIR/qtox.bin"
fi

# Qt 插件隔离配置必须跟随个人程序，避免加载系统里其他版本的插件。
if [ -f "$SEED_DIR/qt.conf" ]; then
    cp -f "$SEED_DIR/qt.conf" "$PERSONAL_DIR/qt.conf" || die "无法更新 Qt 插件配置"
fi

# updater / bspatch 每次启动从种子刷新: deb 升级后自动换新, 免手动重装
if [ -f "$SEED_DIR/updater.sh" ]; then
    cp -f "$SEED_DIR/updater.sh" "$PERSONAL_DIR/updater.sh" 2>/dev/null
    chmod +x "$PERSONAL_DIR/updater.sh" 2>/dev/null
fi
if [ -f "$SEED_DIR/bspatch" ]; then
    cp -f "$SEED_DIR/bspatch" "$PERSONAL_DIR/bspatch" 2>/dev/null
    chmod +x "$PERSONAL_DIR/bspatch" 2>/dev/null
fi

# 不要拼 $LD_LIBRARY_PATH: 继承桌面会话的超长环境会污染 exec
# 只认随包私有目录 /usr/lib/qtox/lib —— 随包库就装在那里。
# 注意不能依赖 Debian 的默认搜索路径找 /usr/lib 下的库: 默认路径里没有 /usr/lib。
unset LD_LIBRARY_PATH
LD_LIBRARY_PATH=$PRIV_DIR/lib
export LD_LIBRARY_PATH

# 坑8: 必须显式设 QT_PLUGIN_PATH。Qt 搜插件的顺序是
#   QT_PLUGIN_PATH -> QT_QPA_PLATFORM_PLUGIN_PATH -> 编译期 QT_INSTALL_PLUGINS(构建机路径, 目标机没有)
#   -> <exe 目录>/../plugins
# 最后一条也兜不住: 真实 exe 在 ~/.local/share/qtox/app/, 它的 ../plugins 不存在。
# 漏设的后果是启动即 Fatal: Could not find the Qt platform plugin "xcb" in ""
QT_PLUGIN_PATH=$PRIV_DIR/plugins
QT_QPA_PLATFORM_PLUGIN_PATH=$PRIV_DIR/plugins/platforms
export QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
# Qt 的 OpenSSL 插件通过 dlopen 装载 libssl/libcrypto。预加载同一目录的成对库，
# 防止 Debian 12/13 在系统库和随包库之间混用，导致 TLS 会话访问崩溃。
unset LD_PRELOAD
if [ -f "$PRIV_DIR/lib/libcrypto.so.3" ] && [ -f "$PRIV_DIR/lib/libssl.so.3" ]; then
    LD_PRELOAD="$PRIV_DIR/lib/libcrypto.so.3:$PRIV_DIR/lib/libssl.so.3"
    export LD_PRELOAD
fi
# Qt 的 xcb 平台插件要 dlopen 少量按需库, 一并指过去
QML2_IMPORT_PATH=$PRIV_DIR/qml
QML_IMPORT_PATH=$PRIV_DIR/qml
export QML2_IMPORT_PATH QML_IMPORT_PATH

exec "$PERSONAL_DIR/qtox.bin" "$@"
WRAPPER
    chmod 0755 "$APPDIR_DEB/usr/bin/qtox"

    cat > "$APPDIR_DEB/DEBIAN/control" <<CONTROL
Package: qtox
Version: $VER
Section: net
Priority: optional
Architecture: amd64
Maintainer: qTox Updater <noreply@tox.ccwu.cc>
Depends: libc6 (>= 2.34), xkb-data, xdg-utils
Description: qTox - a free communication platform
 自包含构建: 第三方库与 Qt 全部随包携带, 只依赖目标机的 glibc。
 X11 键盘布局由系统包 xkb-data 提供(不随包携带, 避免与 xkb-data 抢文件)。
 xdg-utils 提供 xdg-open, 用于"打开所在文件夹"等系统集成(最小安装默认不含)。
CONTROL

    cat > "$APPDIR_DEB/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -e
echo "qTox 已安装。首次运行 qtox 会自动建立个人程序副本。"
echo "自更新只改个人副本, 系统种子 /usr/lib/qtox/app/qtox.orig 保持出厂只读。"

# 刷新桌面环境缓存, 否则开始菜单可能不显示 qTox 图标。
# 这些工具不一定都装, 缺了就跳过, 绝不让安装失败。
if command -v update-desktop-database > /dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications 2>/dev/null || true
fi
if command -v update-mime-database > /dev/null 2>&1; then
    update-mime-database /usr/share/mime 2>/dev/null || true
fi
if command -v gtk-update-icon-cache > /dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor 2>/dev/null || true
fi
exit 0
POSTINST

    # 防御：彻底清理可能被外部流程附加的 AppArmor profile，避免 wrapper 因沙箱阻断 mkdir/cp/zenity
    rm -rf "$APPDIR_DEB/etc/apparmor.d" "$APPDIR_DEB/lib/apparmor" 2>/dev/null || true

    # 铁律: purge 只清系统文件, 聊天记录/联系人一概不动
    cat > "$APPDIR_DEB/DEBIAN/postrm" <<'POSTRM'
#!/bin/sh
set -e
# 清理可能残留的 AppArmor 配置，防止重复加载
if [ -f /etc/apparmor.d/usr.bin.qtox ]; then
    apparmor_parser -R /etc/apparmor.d/usr.bin.qtox 2>/dev/null || true
    rm -f /etc/apparmor.d/usr.bin.qtox /etc/apparmor.d/disable/usr.bin.qtox 2>/dev/null || true
fi
if [ -f /etc/apparmor.d/qtox ]; then
    apparmor_parser -R /etc/apparmor.d/qtox 2>/dev/null || true
    rm -f /etc/apparmor.d/qtox /etc/apparmor.d/disable/qtox 2>/dev/null || true
fi
if [ "$1" = "purge" ]; then
    rm -f /usr/bin/qtox
    rm -rf /usr/lib/qtox
    echo "已清除系统程序文件; 各用户 ~/.local/share/qtox/ 下的数据与个人副本请用 platform/linux/uninstall_qtox.sh 处理。"
fi
# 移除后刷新桌面缓存, 避免开始菜单留下失效入口
if command -v update-desktop-database > /dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications 2>/dev/null || true
fi
if command -v gtk-update-icon-cache > /dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor 2>/dev/null || true
fi
exit 0
POSTRM
    chmod 0755 "$APPDIR_DEB/DEBIAN/postinst" "$APPDIR_DEB/DEBIAN/postrm"

    ( cd "$APPDIR_DEB" && find . -type f ! -path './DEBIAN/*' -printf '%P\0' \
        | xargs -0 md5sum > DEBIAN/md5sums )

    verify_appdir "$APPDIR_DEB" deb || { echo "验证失败, 不打 deb"; exit 1; }

    local DEB="$OUTPUT_DIR/Debian-qtox-v$VER-x86-64.deb"
    rm -f "$DEB"
    dpkg-deb --build --root-owner-group "$APPDIR_DEB" "$DEB"
    echo "完成 deb: $DEB ($(stat -c%s "$DEB") 字节)"
}

# ---------------------------------------------------------------- AppImage

build_appimage() {
    echo ">>> 打 AppImage"
    if [ ! -x "$APPIMAGETOOL" ]; then
        echo "错误: 找不到 appimagetool: $APPIMAGETOOL"
        echo "  下载静态版放该位置并 chmod +x, 或用 APPIMAGETOOL= 指定"
        exit 1
    fi

    # AppRun: 客户端在 AppImage 内 applicationFilePath() = <mount>/usr/bin/qtox,
    # 所以 updater.sh 必须在 usr/bin (assemble_appdir 已放好)
    cat > "$APPDIR/AppRun" <<'APPRUN'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
unset LD_LIBRARY_PATH
LD_LIBRARY_PATH="$HERE/usr/lib"
QT_PLUGIN_PATH="$HERE/usr/plugins"
QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/usr/plugins/platforms"
QML2_IMPORT_PATH="$HERE/usr/qml"
QML_IMPORT_PATH="$HERE/usr/qml"
XDG_DATA_DIRS="$HERE/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export LD_LIBRARY_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH QML2_IMPORT_PATH QML_IMPORT_PATH XDG_DATA_DIRS
# 与 deb wrapper 保持同一条 TLS 加载规则，禁止 Qt 插件混入目标系统的 OpenSSL。
unset LD_PRELOAD
if [ -f "$HERE/usr/lib/libcrypto.so.3" ] && [ -f "$HERE/usr/lib/libssl.so.3" ]; then
    LD_PRELOAD="$HERE/usr/lib/libcrypto.so.3:$HERE/usr/lib/libssl.so.3"
    export LD_PRELOAD
fi
exec "$HERE/usr/bin/qtox" "$@"
APPRUN
    chmod 0755 "$APPDIR/AppRun"

    # AppImage 规范: AppDir 根目录必须有 <name>.desktop 与对应图标,
    # 否则 appimagetool 直接报 "Desktop file not found, aborting"。
    # .DirIcon 供文件管理器和桌面环境显示。
    install -m 0644 "$SRC/platform/linux/io.github.qtox.qTox.desktop" "$APPDIR/qtox.desktop"
    # 工作区在 Windows 文件系统时源 desktop 文件可能带 CRLF；AppImage
    # 规范校验只接受 LF，统一在公用打包入口规范化。
    sed -i 's/\r$//' "$APPDIR/qtox.desktop"
    install -m 0644 "$SRC/img/icons/256x256/qtox.png" "$APPDIR/qtox.png"
    ln -sf qtox.png "$APPDIR/.DirIcon"

    verify_appdir "$APPDIR" appimage || { echo "验证失败, 不打 AppImage"; exit 1; }

    local IMG="$OUTPUT_DIR/Debian-qtox-v$VER-x86-64.Appimage"
    rm -f "$IMG"
    ARCH=x86_64 "$APPIMAGETOOL" "$APPDIR" "$IMG"
    chmod 0755 "$IMG"
    echo "完成 AppImage: $IMG ($(stat -c%s "$IMG") 字节)"
    echo "注意: 上线后 AppImage 通道名 linux-appimage, 只发全量包, 用户装过一次本版即可自动更新"
}

# ---------------------------------------------------------------- 主流程

if [ "$DO_DEB" = "1" ] || [ "$DO_APPIMAGE" = "1" ]; then
    assemble_appdir
fi
[ "$DO_DEB" = "1" ] && build_deb
[ "$DO_APPIMAGE" = "1" ] && build_appimage

echo "=== 全部完成 (v$VER) ==="
