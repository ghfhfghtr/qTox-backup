/*
 * updateprogress.h - 更新进度窗口（独立组件）
 *
 * 解决的问题:
 *   qTox 退出后由 updater.exe 接手安装, 而 NSIS 静默安装 (/S) 不显示任何窗口,
 *   updater 又是纯命令行程序 —— 于是整个安装阶段屏幕上什么都不出现,
 *   用户以为软件崩溃了。
 *
 * 本组件负责一件事: 在等待安装器期间, 用一个模态窗口告诉用户
 * "程序没死, 正在做第几步", 并把日志写进界面, 方便用户截图反馈。
 *
 * 职责边界:
 *   - 只负责显示, 不负责任何安装逻辑
 *   - 无准确计量时显示动态进度条，不按时间或阶段权重编造百分比
 */
#ifndef UPDATEPROGRESS_H
#define UPDATEPROGRESS_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 阶段标识：决定当前提示文字；未知进度使用动态显示。 */
typedef enum {
    UP_STAGE_WAIT_EXIT = 0,   /* 正在等待 qTox 退出 */
    UP_STAGE_PATCH,           /* 正在应用更新 */
    UP_STAGE_LAUNCH_INSTALLER,/* 正在启动安装器 */
    UP_STAGE_INSTALLING,      /* 正在安装 */
    UP_STAGE_VERIFY,          /* 正在校验 */
    UP_STAGE_STARTING,        /* 正在启动并等待新版窗口 */
    UP_STAGE_DONE,            /* 新版窗口已经显示 */
    UP_STAGE_FAILED           /* 更新失败 */
} up_stage_t;

/*
 * @brief 创建并显示进度窗口
 *
 * @param parent 父窗口, 一般传 NULL (updater 没有主窗口)
 * @return 窗口句柄; 失败返回 NULL (此时不影响安装流程, 退化为无界面模式)
 */
HWND up_progress_create(HWND parent);

/*
 * @brief 更新阶段与进度
 *
 * @param hwnd     up_progress_create 的返回值, 可为 NULL (无窗口时安全忽略)
 * @param stage    当前阶段
 * @param frac     可准确计量的阶段比例0~1；无法计量必须传-1
 * @param detail   补充说明文字, 可为 NULL
 *
 * 不合成整体百分比。完成状态仅由安装、校验及启动确认后的调用方设置。
 */
void up_progress_set(HWND up_progress_hwnd, up_stage_t stage, double frac, const char* detail);

/*
 * @brief 追加一行日志 (同时显示在界面上)
 *
 * 日志会写入界面与日志文件, 用户可截图反馈。
 */
void up_progress_log(HWND hwnd, const char* fmt, ...);

/*
 * @brief 阶段对应的中文提示文字
 */
const char* up_stage_text(up_stage_t stage);

/*
 * @brief 供消息循环调用: 取回日志全文 (UTF-8)
 *
 * 返回内部缓冲的指针, 由本组件管理, 调用方不要释放。
 */
const char* up_progress_log_text(void);

/*
 * @brief 显示"查看日志"对话框
 *
 * 供界面按钮与失败提示使用。
 */
void up_progress_show_log(HWND parent);

/*
 * @brief 关闭窗口 (可带一个短暂停留, 让用户看清最终状态)
 */
void up_progress_close(HWND hwnd, int delay_ms);
void up_progress_pump(void);

#ifdef __cplusplus
}
#endif

#endif /* UPDATEPROGRESS_H */
