#pragma once

#include <QPushButton>

class QAction;
class QMenu;
class Settings;
class Style;

/**
 * 【公用组件】输入区附件菜单按钮
 *
 * 图标是回形针（附件），点击后在按钮正上方弹出小菜单，内含两个功能入口：
 *   1. 截图 —— 直接发起截图；
 *   2. 附件 —— 二级菜单：发送文件（不限类型，音视频/压缩包等全部可选）/ 发送文件夹。
 *
 * 单聊与群聊共用这一个实现；具体发送逻辑由各聊天窗口通过信号自行接管。
 */
class AttachMenuButton : public QPushButton
{
    Q_OBJECT

public:
    AttachMenuButton(Settings& settings, Style& style, QWidget* parent = nullptr);

    void applyStyle();            // 主题切换后刷新按钮与菜单样式
    void setOnline(bool online);  // 在线使用主题色，离线使用灰色
    void retranslate();           // 语言切换刷新按钮提示与菜单文案

signals:
    void screenshotRequested();   // 菜单截图或当前窗口 Ctrl+J
    void attachFilesRequested();  // 菜单点了"发送文件"
    void attachFolderRequested(); // 菜单点了"发送文件夹"

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void showMenuUpward(); // 在按钮正上方弹菜单，越界时钳制在屏幕内

    Settings& settings;
    Style& style;
    QMenu* menu;
    QAction* screenshotAction;
    QAction* attachAction;
    QAction* filesAction;
    QAction* folderAction;
};
