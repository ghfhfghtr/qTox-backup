#!/usr/bin/env bash
# qtox 卸载脚本（Debian/Ubuntu 自包含 DEB 版）
#
# 为什么要专门写卸载：qtox 的 DEB 采用「系统种子 + 用户个人副本」架构。
#   - 系统文件   : /usr/bin/qtox (wrapper), /usr/lib/qtox/ (种子+依赖)
#   - 个人副本   : ~/.local/share/qtox/app/qtox.bin (实际运行的程序)
# DEB 升级只替换系统种子，个人副本若已存在则不会被覆盖，
# 导致「重装新版 DEB 后启动仍是旧版本」。因此必须把 app/ 个人副本一并清除。
#
# 注意：本脚本【绝不删除】任何个人数据——
#   - 配置文件 ~/.config/qtox/
#   - 聊天记录/联系人/头像 ~/.local/share/qtox/ (除 app/ 程序副本外全部保留)
# 只删除：deb 安装包、/usr 下的程序文件与全部依赖库、各用户目录下的 app/ 程序副本。
#
# 用法（root）:
#   sudo bash uninstall_qtox.sh
#
# 卸载完成后装新版：
#   sudo dpkg -i Debian-qtox-vXXXX.XX-x86-64.deb

set -u

echo "=== 1/4 停止正在运行的 qtox ==="
# 结束主程序和 updater，避免运行中删文件失败或覆盖行为冲突
pkill -f "qtox.bin" 2>/dev/null || true
pkill -f "/usr/bin/qtox" 2>/dev/null || true
pkill -f "updater.sh" 2>/dev/null || true
sleep 1

echo "=== 2/4 卸载 deb 包 ==="
/usr/bin/dpkg --remove qtox 2>/dev/null || true

echo "=== 3/4 清除系统残留文件 ==="
rm -rf /usr/lib/qtox
rm -rf /usr/share/qtox
rm -f  /usr/bin/qtox
rm -f  /usr/share/applications/qtox.desktop
rm -f  /usr/share/icons/hicolor/256x256/apps/qtox.png 2>/dev/null || true
rm -f  /usr/share/icons/hicolor/128x128/apps/qtox.png 2>/dev/null || true

echo "=== 4/4 清除各用户的程序个人副本 (~/.local/share/qtox/app) ==="
# 只删这个 app/ 程序副本（这是「重装后仍显旧版」的根因），
# 新版首次启动就会从新种子重建 qtox.bin。
# ~/.local/share/qtox/ 下的其它内容（聊天记录/联系人等）一概不动。
for home in /root /home/*; do
  [ -d "$home/.local/share/qtox/app" ] || continue
  rm -rf "$home/.local/share/qtox/app"
  echo "  已删除: $home/.local/share/qtox/app"
done
# 兜底：当前用户
[ -d "$HOME/.local/share/qtox/app" ] && rm -rf "$HOME/.local/share/qtox/app" \
  && echo "  已删除: $HOME/.local/share/qtox/app"

echo ""
echo "=== 卸载完成 ==="
echo "个人数据（聊天记录/联系人/配置文件）已全部保留。"
echo "请安装新版本："
echo "  sudo dpkg -i Debian-qtox-vXXX.XX-x86-64.deb"
echo "安装后首次启动即运行新版本。"