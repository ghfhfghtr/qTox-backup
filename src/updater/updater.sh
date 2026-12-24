#!/bin/bash
# updater.sh - qTox Linux 更新工具
# 用法: updater.sh <目标路径> <更新包路径>
# 流程: 等待主程序退出 → 按包类型安装/替换 → 重启
#
# 支持三类包:
#   1) .patch  增量包: bspatch 打补丁后原子替换目标文件
#   2) .deb    多文件全量包: pkexec dpkg -i 安装, 并清掉个人副本让 wrapper 重建
#   3) 其它    单文件全量: 整体覆盖目标（AppImage 走这里, 目标是外层镜像 $APPIMAGE）
#
# 注意: 目标路径由客户端传入。AppImage 运行时客户端传的是外层镜像文件本身
# ($APPIMAGE), 不是 /tmp/.mount_*/usr/bin/qtox —— 后者在只读挂载里, 替换必然失败。

TARGET="$1"
UPDATE_FILE="$2"

if [ -z "$TARGET" ] || [ -z "$UPDATE_FILE" ]; then
    echo "用法: updater.sh <目标路径> <更新包路径>"
    exit 1
fi

# 客户端传入真实日志目录；旧调用保留缓存目录兜底，不写聊天数据。
LOG_DIR="${QTOX_UPDATE_LOG_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/qTox/error_log}"
if mkdir -p -- "$LOG_DIR" 2>/dev/null; then
    find "$LOG_DIR" -maxdepth 1 -type f -name 'qtox-updater-????-??-??.log' -mtime +2 -delete 2>/dev/null
    UPDATE_LOG="$LOG_DIR/qtox-updater-$(date +%F).log"
    # 单日更新日志超限时保留最近现场，避免长期占盘。
    if [ -f "$UPDATE_LOG" ] && [ "$(stat -c %s "$UPDATE_LOG" 2>/dev/null || echo 0)" -gt 1048576 ]; then
        LOG_TAIL=$(mktemp "$LOG_DIR/.updater-tail.XXXXXX")
        if [ -n "$LOG_TAIL" ]; then
            tail -c 262144 "$UPDATE_LOG" > "$LOG_TAIL" && mv -f -- "$LOG_TAIL" "$UPDATE_LOG"
        fi
    fi
    exec > >(tee -a "$UPDATE_LOG") 2>&1
fi

# 仅在已确认安装/替换成功的分支调用，不移除失败更新的断点。
cleanup_installed_package() {
    [ "$UPDATE_FILE" = "$TARGET" ] && return
    rm -f -- "$UPDATE_FILE" "$UPDATE_FILE.part" "$UPDATE_FILE.part.json"
}

hash_update_file() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum < "$1"
    elif command -v shasum >/dev/null 2>&1; then shasum -a 256 < "$1"
    else echo "找不到SHA256校验工具" >&2; return 1; fi
}

echo "=== qTox 更新程序 ==="
echo "目标: $TARGET"
echo "更新包: $UPDATE_FILE"

if [ ! -f "$UPDATE_FILE" ]; then
    echo "错误: 更新包不存在: $UPDATE_FILE"
    exit 1
fi

# 只读挂载里的目标一律拒绝写入（AppImage 内部文件）
case "$TARGET" in
    */.mount_*)
        echo "错误: 目标是 AppImage 只读挂载内的文件, 不能替换: $TARGET"
        echo "客户端应传入外层镜像路径 (\$APPIMAGE)。请手动安装本次更新。"
        exit 1
        ;;
esac

# 等待主程序退出。
# AppImage 的目标名是镜像文件名, 但真正运行的进程名是镜像内的 qtox, 两种名字都要等。
TARGET_NAME=$(basename "$TARGET")
WAIT_NAMES="$TARGET_NAME"
IS_APPIMAGE=0
case "$TARGET" in
    *.AppImage|*.appimage|*.Appimage) WAIT_NAMES="$TARGET_NAME qtox"; IS_APPIMAGE=1 ;;
esac

# 收集待等待的 PID
# 通知用户。优先走桌面通知; 没有通知工具时退回 stderr,
# 保证"更新失败"这类关键信息一定不会静默丢失。
notify_user() {
    local title="$1"
    shift
    local msg="$*"
    if command -v notify-send >/dev/null 2>&1; then
        notify-send -a "qTox" "$title" "$msg" 2>/dev/null || echo "[更新] $title: $msg" >&2
    else
        echo "[更新] $title: $msg" >&2
    fi
}

# Qt进度窗口运行在独立进程中，状态文件在用户私有临时目录内原子更新。
PROGRESS_DIR=""
PROGRESS_FILE=""
UPDATE_SUCCEEDED=0
progress_stage() {
    echo "[安装阶段] $1: $2"
    [ -n "$PROGRESS_FILE" ] || return 0
    printf '%s\n%s\n%s\n' "$1" "$2" "$$" > "$PROGRESS_FILE.tmp" && mv -f -- "$PROGRESS_FILE.tmp" "$PROGRESS_FILE"
}
start_progress() {
    [ -n "${QTOX_UPDATE_UI_PROGRAM:-}" ] || return 0
    PROGRESS_DIR=$(mktemp -d "${TMPDIR:-/tmp}/qtox-update-ui.XXXXXX") || return 1
    PROGRESS_FILE="$PROGRESS_DIR/status"
    progress_stage waiting "正在等待旧程序退出。"
    if [ "${QTOX_UPDATE_UI_APPIMAGE:-0}" = 1 ]; then
        "${QTOX_UPDATE_UI_PROGRAM}" --appimage-extract-and-run --update-progress "$PROGRESS_FILE" &
    else
        "${QTOX_UPDATE_UI_PROGRAM}" --update-progress "$PROGRESS_FILE" &
    fi
    UI_PID=$!
    for ((attempt=0; attempt<100; ++attempt)); do
        [ -f "$PROGRESS_FILE.ui-ready" ] && return 0
        kill -0 "$UI_PID" 2>/dev/null || break
        sleep 0.2
    done
    notify_user "qTox 更新未开始" "无法显示独立安装进度窗口，安装包已保留。请重新打开软件并导出日志。"
    return 1
}
update_exit() {
    local result=$?
    if [ "$result" -ne 0 ]; then
        progress_stage failed "更新未完成（错误码 $result），安装包已保留。请重新打开软件并导出日志。"
        notify_user "qTox 更新未完成" "安装、校验或启动未确认成功，安装包已保留。"
    elif [ "$UPDATE_SUCCEEDED" = 1 ] && [ -n "$PROGRESS_DIR" ]; then
        # 先让独立窗口读取完成状态，不删任何用户配置。
        sleep 1
        rm -f -- "$PROGRESS_FILE" "$PROGRESS_FILE.tmp" "$PROGRESS_FILE.ui-ready" "$PROGRESS_DIR/startup-ready"
        rmdir -- "$PROGRESS_DIR" 2>/dev/null || true
    fi
}
trap update_exit EXIT

relaunch_app() {
    progress_stage starting "正在等待新版登录界面显示。"
    local ready
    if [ -n "$PROGRESS_DIR" ]; then ready="$PROGRESS_DIR/startup-ready"
    else ready=$(mktemp "${TMPDIR:-/tmp}/qtox-startup-ready.XXXXXX") || return 1; rm -f -- "$ready"; fi
    if [ "$IS_APPIMAGE" = 1 ]; then
        nohup "$RELAUNCH_TARGET" --appimage-extract-and-run -l --update-ready-file "$ready" >/dev/null 2>&1 &
    else
        nohup "$RELAUNCH_TARGET" -l --update-ready-file "$ready" >/dev/null 2>&1 &
    fi
    local launched=$!
    for ((attempt=0; attempt<300; ++attempt)); do
        if [ -f "$ready" ] && [ "$(cat "$ready")" = ready ] && kill -0 "$launched" 2>/dev/null; then
            progress_stage complete "安装、校验和新版登录界面启动均已确认。"
            UPDATE_SUCCEEDED=1
            cleanup_installed_package
            [ -n "$PROGRESS_DIR" ] || rm -f -- "$ready"
            return 0
        fi
        kill -0 "$launched" 2>/dev/null || break
        sleep 0.2
    done
    echo "安装后未确认新版登录界面启动，保留安装包。"
    return 1
}

start_progress || exit 1

collect_pids() {
    # 新客户端传入准确PID，不把独立进度进程或另一账号误当成待退出客户端。
    if [[ "${QTOX_UPDATE_PID:-}" =~ ^[0-9]+$ ]]; then
        kill -0 "$QTOX_UPDATE_PID" 2>/dev/null && echo "$QTOX_UPDATE_PID"
        return
    fi
    local pids=""
    local n p
    for n in $WAIT_NAMES; do
        p=$(pgrep -x "$n" 2>/dev/null)
        [ -n "$p" ] && pids="$pids $p"
    done
    echo "$pids"
}

PIDS=$(collect_pids)
if [ -n "$PIDS" ]; then
    echo "等待主程序退出 (PID:$PIDS) ..."
    TIMEOUT=30
    ELAPSED=0
    while [ -n "$(collect_pids)" ]; do
        sleep 1
        ELAPSED=$((ELAPSED + 1))
        if [ $ELAPSED -ge $TIMEOUT ]; then
            echo "超时, 强制结束"
            for pid in $(collect_pids); do
                if [ "$IS_APPIMAGE" = "1" ]; then
                    # AppImage: 只结束确实跑在镜像挂载里的那个进程,
                    # 避免误杀同机 deb 版 / 其它 qtox
                    if readlink "/proc/$pid/exe" 2>/dev/null | grep -q '/\.mount_'; then
                        kill -9 "$pid" 2>/dev/null
                    fi
                else
                    kill -9 "$pid" 2>/dev/null
                fi
            done
            sleep 1
            break
        fi
    done
fi

EXT="${UPDATE_FILE##*.}"
EXT_LOWER=$(printf '%s' "$EXT" | tr 'A-Z' 'a-z')

# 识别 deb: ar 归档魔数 "!<arch>\n"（不依赖 dpkg-deb, 也不依赖文件扩展名）
IS_DEB=0
if head -c 7 "$UPDATE_FILE" 2>/dev/null | grep -q '^!<arch>'; then
    IS_DEB=1
fi

if [ "$EXT_LOWER" = "patch" ] && [ "$IS_DEB" = "0" ]; then
    progress_stage installing "正在应用增量更新。"
    echo "应用增量更新..."
    # 查找 bspatch: 优先与 updater.sh 同目录(个人副本目录), 再系统路径
    BSPATCH=""
    for p in "$(dirname "$0")/bspatch" /usr/bin/bspatch /usr/local/bin/bspatch; do
        if [ -x "$p" ]; then
            BSPATCH="$p"
            break
        fi
    done

    if [ -z "$BSPATCH" ]; then
        echo "bspatch 未找到!"
        echo "增量更新无法应用。请使用完整包更新。"
        exit 1
    else
        TEMP_FILE="${TARGET}.tmp"
        if "$BSPATCH" "$TARGET" "$TEMP_FILE" "$UPDATE_FILE"; then
            mv -f "$TEMP_FILE" "$TARGET" || { echo "增量替换失败，更新包已保留"; exit 1; }
            echo "增量更新成功"
        else
            echo "增量更新失败（bspatch 返回错误）"
            rm -f "$TEMP_FILE"
            echo "原程序未改动，请重新检查更新或使用完整包更新。"
            exit 1
        fi
    fi
elif [ "$IS_DEB" = "1" ]; then
    progress_stage verifying "正在验证Debian安装包。"
    PACKAGE_NAME=$(dpkg-deb -f "$UPDATE_FILE" Package) || exit 1
    PACKAGE_VERSION=$(dpkg-deb -f "$UPDATE_FILE" Version) || exit 1
    [ -n "$PACKAGE_NAME" ] && [ -n "$PACKAGE_VERSION" ] || exit 1
    progress_stage authorizing "请在系统授权窗口中确认安装。"
    echo "应用 deb 全量包 (pkexec dpkg -i)..."
    if command -v pkexec > /dev/null 2>&1; then
        INSTALL_CMD="pkexec dpkg -i"
    else
        echo "错误: 找不到 pkexec, 无法提权安装 deb。请手动安装: sudo dpkg -i $UPDATE_FILE"
        exit 1
    fi

    progress_stage installing "正在等待安装授权并安装软件包。"
    $INSTALL_CMD "$UPDATE_FILE"
    RC=$?
    if [ $RC -ne 0 ]; then
        echo "deb 安装未完成 (dpkg 退出码 $RC)，可能已部分写入，请重新安装。"
        echo "请手动安装: sudo dpkg -i $UPDATE_FILE"
        exit 1
    fi
    progress_stage verifying "正在核对已安装的软件包版本和状态。"
    INSTALLED=$(dpkg-query -W -f='${Status}|${Version}' "$PACKAGE_NAME") || exit 1
    [ "$INSTALLED" = "install ok installed|$PACKAGE_VERSION" ] || { echo "安装后的软件包版本或状态不匹配"; exit 1; }
    echo "deb 安装成功"

    # deb 换的是系统种子 + wrapper, 个人副本仍是旧程序。
    # 删掉个人副本, 下次启动 wrapper 会从新种子重建（聊天记录等数据不受影响）。
    PERSONAL_APP="${XDG_DATA_HOME:-$HOME/.local/share}/qtox/app"
    if [ -d "$PERSONAL_APP" ]; then
        rm -rf "$PERSONAL_APP"
        echo "已清除个人副本, 下次启动从新种子重建: $PERSONAL_APP"
    fi

    # 重启走 wrapper, 让它重建个人副本
    TARGET="$(command -v qtox || echo /usr/bin/qtox)"
    RELAUNCH_TARGET="$TARGET"
    relaunch_app
    exit $?
else
    progress_stage installing "正在写入新版程序。"
    echo "应用单文件全量更新..."
    if [ "$IS_APPIMAGE" = "1" ]; then
        echo "目标为 AppImage 镜像, 将整体替换: $TARGET"
    fi
    # 写入临时文件后原子替换 (rm+mv), 避免 cp 原地覆盖: 若主程序是硬链接到种子,
    # 原地覆盖会连种子一起损坏, 中断时两个文件都成半成品。
    # 临时文件必须与目标同目录, 否则 mv 可能跨文件系统退化成复制。
    TARGET_DIR=$(dirname "$TARGET")
    TMP_UPDATE="${TARGET}.tmpfull"
    cp -f "$UPDATE_FILE" "$TMP_UPDATE" || { echo "完整包写入临时文件失败"; exit 1; }
    progress_stage verifying "正在校验临时文件与更新包一致。"
    ORIGINAL_HASH=$(hash_update_file "$UPDATE_FILE") || exit 1
    COPIED_HASH=$(hash_update_file "$TMP_UPDATE") || exit 1
    [ "${ORIGINAL_HASH%% *}" = "${COPIED_HASH%% *}" ] || { echo "写入文件校验失败，原程序未替换"; rm -f -- "$TMP_UPDATE"; exit 1; }
    chmod +x "$TMP_UPDATE" 2>/dev/null
    mv -f "$TMP_UPDATE" "$TARGET" || { echo "替换目标文件失败"; rm -f "$TMP_UPDATE"; exit 1; }
    if [ ! -w "$TARGET_DIR" ]; then
        # 目录不可写时替换必然失败, 与其走到最后再报错, 不如当场说清楚
        notify_user "qTox 更新未完成" \
"没有权限写入 $TARGET_DIR\n请用管理员权限重新安装, 或把程序移到你有写权限的目录后再更新。"
        exit 1
    fi
fi

chmod +x "$TARGET" 2>/dev/null

RELAUNCH_TARGET="$TARGET"
case "$(basename "$TARGET")" in
    qtox.bin)
        if [ -x /usr/bin/qtox ] && [ -f /usr/lib/qtox/app/qtox.orig ]; then
            RELAUNCH_TARGET="/usr/bin/qtox"
        fi
        ;;
esac
if [ -x "$TARGET" ]; then
    echo "更新成功！正在重启..."
    progress_stage verifying "正在检查安装后的程序。"
    relaunch_app
    exit $?
else
    # 替换失败时目标可能已被破坏, 此时不盲目重启（否则用户连旧版本都打不开）,
    # 但必须明确告知怎么办, 而不是像原来那样只留一句"更新失败"就退出。
    notify_user "qTox 更新未完成" \
"未能替换程序文件, 请手动下载新版本覆盖:\n$TARGET"
    exit 1
fi
