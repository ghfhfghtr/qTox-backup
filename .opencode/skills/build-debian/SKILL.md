---
name: build-debian
description: 编译和打包 qTox Debian 版本（deb + AppImage）。用户说"打个 Debian 包"、"打包 Linux"时使用。
---

# Build qTox for Debian (deb + AppImage)

## 环境

- Ubuntu 24.04 或 Debian 13
- toxcore: `/opt/toxcore`（bin/include/lib）
- 构建目录: `~/qtox_build`（必须英文路径）
- 源码: `/mnt/e/源码/qTox-master/qTox-master`

## 步骤

### 1. 安装编译依赖
```bash
sudo apt update
sudo apt install -y \
  build-essential cmake ninja-build git \
  qt6-base-dev qt6-multimedia-dev qt6-svg-dev qt6-tools-dev qt6-tools-dev-tools \
  libqt6opengl6-dev \
  libavcodec-dev libavdevice-dev libavformat-dev libavutil-dev \
  libswscale-dev libswresample-dev \
  libopenal-dev \
  libsodium-dev \
  libopus-dev \
  libvpx-dev \
  libxss-dev \
  libqrencode-dev \
  libsqlcipher-dev \
  libexif-dev \
  libpcre2-dev \
  libgl1-mesa-dev \
  libdbus-1-dev \
  libxext-dev \
  dpkg-dev \
  pkg-config
```

### 2. 编译（-j2）
```bash
SRC=/mnt/d/tox/qTox-master/qTox-master
BUILD=~/qtox_build
rm -rf $BUILD && mkdir -p $BUILD && cd $BUILD
cmake $SRC -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DSPELL_CHECK=OFF \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_PREFIX_PATH=/opt/toxcore
ninja -j2
```

> ⚠️ **不要传 `-DUPDATE_CHECK=OFF`**。`CMakeLists.txt:73` 用
> `set(UPDATE_CHECK ON CACHE BOOL "..." FORCE)` 强制开启，命令行传值会被覆盖。
> 阶段二已验证**更新通道必须开启**（deb/AppImage 依赖 manifest 里的
> `linux-deb` / `linux-appimage` 条目），所以 v2609.28 的包就是 ON 状态下打的。
> 这也是铁律第 1 条"命令行选项不与源码冲突"的一个实例。

### 3. 打自包含 deb 包（跨 Debian 12/13 通用）
使用**自包含方案**：把 Qt 全部依赖 + 插件依赖打包进 `/usr/lib/qtox`，直接装到任意 Debian 12/13 机器都能跑。

**唯一权威脚本**（已入库，2026-09-28 清理 `Temp\opencode` 后废弃临时副本）：
```bash
export HOME=/root   # 关键！WSL 下 Windows 的 HOME 会污染脚本内 $HOME 路径
bash /mnt/d/tox/qTox-master/qTox-master/platform/linux/build_deb_appimage.sh deb
# 产出 ~/Debian-qtox-v2609.28-x86-64.deb
```

> ❌ 不要引用 `/mnt/c/Users/AOC/AppData/Local/Temp/opencode/build_deb_full.sh`。
> 那是一次性临时副本，**已删除**。所有 deb/AppImage 打包逻辑已合并进
> `platform/linux/build_deb_appimage.sh`（35 KB，实测验证过），且 git 受版本控制。

脚本核心步骤（不可省略，见下）：
1. 从 `~/qtox_build/qtox` 拷二进制进 AppDir/usr/bin
2. 拷 Qt 插件到 `AppDir/usr/plugins`
3. **递归收集依赖，范围必须覆盖 `usr/lib` + `usr/plugins`**（关键，见坑1）
4. 显式复制 xcb/X11/xkb/wayland 库（dlopen 加载，ldd 抓不到）
5. **剔除 glibc 核心库 libc/libm/libpthread（但保留 libstdc++/libgcc_s！）**（关键，见坑2）
6. 复制 X11/xkb 数据 + emoji 字体 + translations/smileys/sounds/themes 资源
7. 打 `/usr/bin/qtox` wrapper（设 LD_LIBRARY_PATH 指向 /usr/lib/qtox）+ `/usr/bin/qtox.bin`（真实二进制）

### 4. 打 AppImage（跨发行版通用）
```bash
export HOME=/root
# 需 appimagetool：/root/bin/appimagetool，并 apt install libfuse2
bash /mnt/d/tox/qTox-master/qTox-master/platform/linux/build_deb_appimage.sh appimage
# 产出 ~/Debian-qtox-v2609.28-x86-64.Appimage
```

> AppImage 走 `/tmp/appimagetool`（脚本内自动复制），依赖 `libfuse2`。
> 手册旧版"无需 FUSE"的描述已过时——appimagetool 封装需要 FUSE。
（用 `/tmp/squashfs-root/AppRun` 这个免 FUSE 的 appimagetool 从 AppDir 打包）

## 注意事项（血泪教训，下次打包必须先读这 3 条）

### 坑1 —— Qt 插件依赖必须递归打进包
**症状**：DEB/AppImage 在构建机（Debian 12 bookworm）能启动，但换到别的 Debian 版本（13）点击无反应、无任何报错。
**根因**：打包只递归收集了 `usr/lib/*.so` 和主二进制，**没递归收集 `usr/plugins/*.so`（尤其 libqxcb.so、libQt6XcbQpa.so.6）的依赖**（libxcb-icccm/libxcb-image/libxkbcommon/libwayland/libx264 等 40+ 个系统库）。这些只在构建机系统路径能找到，目标机没有 → xcb 平台插件加载失败 → GUI 不启动。
**修复**：递归收集阶段必须 `find "$APPDIR/usr/lib" "$APPDIR/usr/plugins"` 两个目录都跑（build_deb_full.sh 已做，用 x5 轮收敛依赖闭环）。用 `verify2.sh` 验证 `LD_LIBRARY_PATH=AppDir/usr/lib ldd AppDir/usr/plugins/**` 无 "not found"。

### 坑2 —— 剔除 libc 核心库，但绝不能删 libstdc++/libgcc_s
**症状（删过头）**：如果连 `libstdc++.so.6`/`libgcc_s.so.1` 也一起从包内删除，装到 Debian 13 后登录窗口**初始化挂起、无反应**（进程活着但窗口不出）。
**根因**：`libstdc++.so.6` 是**在 bookworm 上编译的 C++ 运行库**，包内其他 Qt 库（同为 bookworm 构建）依赖它。删掉后动态链接器回退到目标机 (trixie) 的 libstdc++，**版本与包内 Qt 库不匹配** → 窗口无法初始化。这是 C/C++ 运行栈，**不是** glibc 系统核心库，必须保留。

**该删的（真正的 glibc 核心，走系统）**：`libc libm libpthread libdl librt libresolv libutil ld-linux libnsl libmvec libanl libBrokenLocale libthread_db libSegFault libpcprofile`（目标机 trixie 用**自己**的 glibc，避免 stack smashing）。
**绝不能删的**：`libstdc++ libgcc_s libgomp libatomic`（随包携带 bookworm 版本，与包内 Qt 匹配）。

**修复（当前脚本已验证）**：
```bash
# 只删 glibc 系统核心，保留 libstdc++/libgcc_s
rm -f libc.so* libm.so* libpthread.so* libdl.so* librt.so* libresolv.so* \
      libutil.so* ld-linux* libnsl.so* libmvec.so* libanl.so* \
      libBrokenLocale.so* libthread_db.so* libSegFault.so* libpcprofile.so*
```
验证：`ls /usr/lib/qtox/libstdc++.so.6 libgcc_s.so.1` 必须存在；`libc.so*` 应为空。

### 坑3 —— WSL 打包必须正确定义 HOME
**症状**：打包脚本 `set -e` 中途静默退出(rc=1)、或全部写错目录。
**根因**：Windows 的 `HOME` 环境变量会污染 WSL 里的 `$HOME`（变成 `C:UsersAOC`），脚本里 `$HOME/AppDir` 全错。
**修复**：执行打包前 `export HOME=/root`（root 用户的 WSL 家目录是 /root）。build_deb_full.sh 开头已加 `export HOME="${HOME:-/root}"` 兜底。

### 坑4 —— wrapper 与真实二进制的顺序（Debian 13 无法启动的最终根因）
**症状**：装好后 `qtox` 报 `exec: /usr/bin/qtox.bin: Argument list too long`，或"无反应、窗口不出"。
**根因**：打包脚本里先 `cat > qtox`（写 wrapper）**覆盖了真实 ELF**，再 `mv qtox qtox.bin` → 结果 `/usr/bin/qtox.bin` 变成了 **511 字节的 shell 脚本**而非真实程序。dash 去 exec 该"脚本"时报 `Argument list too long`，qtox 从未真正启动。
**修复**：**先把真实 ELF 拷为 `/usr/bin/qtox.bin`，之后才写 wrapper `/usr/bin/qtox`**。绝不能让任何 `cat`/`mv` 覆盖真实二进制。验证：`dpkg-deb -x xxx.deb /tmp/x; file /tmp/x/usr/bin/qtox.bin` 必须显示 `ELF 64-bit ... executable`，**绝不可是 shell script**。
**附加**：wrapper 里 `unset LD_LIBRARY_PATH` 再设固定值 `= /usr/lib/qtox`，不要拼 `:$LD_LIBRARY_PATH`，避免继承桌面会话的超长环境。（注意：真实环境通常只有几千字节，真正元凶是坑4的脚本覆盖，不是 ARG_MAX。）

## 其他说明

- **版本**：`VERSION=2608.31`，与 `CMakeLists.txt`、`installer.nsi`、Windows 脚本保持一致
- 构建目录必须英文路径，否则 moc 崩溃
- 编译报缺什么就 `apt install` 补什么（Qt6 dev、libsodium/opus/vpx dev）
- 目标 Debian 12/13 通用原理：第三方库全打包、核心库用系统自带的 → 一份包通吃
