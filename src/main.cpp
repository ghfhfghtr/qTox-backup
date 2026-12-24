/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "appmanager.h"
#include "src/persistence/errorlogpath.h"
#include "src/widget/menu/texteditmenu.h"
#include "src/widget/tool/combopopupfilter.h"

#include <QApplication>
#include <QComboBox>
#include <QAbstractItemView>
#include <QFrame>
#include <QCoreApplication>
#include <QContextMenuEvent>
#include <QDebug>
#include <QEvent>
#include <QFontDatabase>
#include <QFile>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QScreen>
#include <QTextCursor>
#include <QTextEdit>
#include <QWidget>
#include <QtPlugin>

#include "src/platform/crashdiagnostics.h"
#include "updater/updaterland.h"
#include "updater/installprogressdialog.h"
#include "src/platform/qtpluginpaths.h"

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
// 【自定义】未处理异常捕获：崩溃时把异常码/崩溃地址/模块基址/调用栈写入
// %TEMP%\qtox_crash.log，便于复现定位（系统弹窗本身不落盘）
namespace {
using RtlCaptureStackBackTraceFn = ULONG(__stdcall*)(ULONG, ULONG, PVOID*, PULONG);

LONG WINAPI QtoxUnhandledExceptionFilter(EXCEPTION_POINTERS* ep)
{
    if (!ep || !ep->ExceptionRecord)
        return EXCEPTION_CONTINUE_SEARCH;
    // 使用预先保存的目录和系统日期，异常现场不调用 Qt 日志或获取日志锁。
    wchar_t directory[32768] = {};
    if (qtoxCrashLogDirectory[0])
        wcsncpy(directory, qtoxCrashLogDirectory, 32767);
    else if (!GetTempPathW(32768, directory))
        return EXCEPTION_CONTINUE_SEARCH;
    SYSTEMTIME date;
    GetLocalTime(&date);
    wchar_t path[32768] = {};
    _snwprintf(path, 32767, L"%ls/qtox-%04u-%02u-%02u.log", directory,
               date.wYear, date.wMonth, date.wDay);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"a") != 0 || f == nullptr) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    const bool isWrite = er->NumberParameters > 0 && er->ExceptionInformation[0] != 0;
    fprintf(f, "\n[crash] time=%lld code=0x%08lX addr=0x%p access=%s\n",
            (long long)GetTickCount64(), (unsigned long)er->ExceptionCode,
            er->ExceptionAddress, isWrite ? "WRITE" : "READ");

    // 尝试用 DbgHelp 解析符号名
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    HANDLE proc = GetCurrentProcess();
    SymInitialize(proc, NULL, TRUE);

    RtlCaptureStackBackTraceFn fn = reinterpret_cast<RtlCaptureStackBackTraceFn>(
        GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlCaptureStackBackTrace"));
    if (fn) {
        void* frames[64];
        const ULONG n = fn(0, 64, frames, nullptr);
        for (ULONG i = 0; i < n && i < 64; ++i) {
            DWORD64 displacement = 0;
            char buffer[sizeof(SYMBOL_INFO) + 256];
            PSYMBOL_INFO symbol = reinterpret_cast<PSYMBOL_INFO>(buffer);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 255;
            if (SymFromAddr(proc, reinterpret_cast<DWORD64>(frames[i]), &displacement, symbol)) {
                fprintf(f, "  #%02lu 0x%p  %s+0x%llx\n",
                        i, frames[i], symbol->Name, (unsigned long long)displacement);
            } else {
                fprintf(f, "  #%02lu 0x%p\n", i, frames[i]);
            }
        }
    }
    char selfName[MAX_PATH] = {};
    GetModuleFileNameA(GetModuleHandleA(nullptr), selfName, MAX_PATH);
    fprintf(f, "  module=%s base=0x%p\n", selfName, (void*)GetModuleHandleA(nullptr));

    // 转储崩溃诊断环形缓冲区
    CrashDiag::global().dumpTo(f);

    fclose(f);
    return EXCEPTION_CONTINUE_SEARCH;
}
} // namespace
#endif

namespace {

// 全局右键菜单汉化（【自定义】）：拦截 QLineEdit / QTextEdit / QPlainTextEdit
// （含搜索框、SpinBox 内嵌输入框、可编辑 ComboBox 内嵌输入框）以及可选中文字的
// QLabel 的右键菜单，用可翻译的 tr() 项替代 Qt 标准的英文菜单，全应用统一生效。
class ChineseContextMenuFilter : public QObject
{
public:
    explicit ChineseContextMenuFilter(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

protected:
    bool eventFilter(QObject* obj, QEvent* event) override
    {
        if (event->type() != QEvent::ContextMenu) {
            return QObject::eventFilter(obj, event);
        }
        auto* ev = static_cast<QContextMenuEvent*>(event);

        /* 【已合并到 ContextMenu】原本这里有 4 个几乎逐字符相同的菜单函数
         * （showLineEditMenu / showPlainTextEditMenu / showTextEditMenu / showLabelMenu），
         * 差别仅在"删除"和"粘贴"的 API 调用方式。现统一走 ContextMenu 组件，
         * 三种文本控件的差异由 IEditable 适配器吸收。 */
        if (auto* label = qobject_cast<QLabel*>(obj)) {
            if ((label->textInteractionFlags() & Qt::TextSelectableByMouse) != 0) {
                ContextMenu::execSelectableLabelMenu(label, nullptr, ev->globalPos());
                return true; // 消费事件，阻止英文默认菜单
            }
        }
        if (auto* lineEdit = qobject_cast<QLineEdit*>(obj)) {
            auto* editable = ContextMenu::adapt(lineEdit);
            ContextMenu::execEditableMenu(editable, nullptr, ev->globalPos());
            delete editable;
            return true;
        }
        if (auto* plainEdit = qobject_cast<QPlainTextEdit*>(obj)) {
            auto* editable = ContextMenu::adapt(plainEdit);
            ContextMenu::execEditableMenu(editable, nullptr, ev->globalPos());
            delete editable;
            return true;
        }
        if (auto* textEdit = qobject_cast<QTextEdit*>(obj)) {
            auto* editable = ContextMenu::adapt(textEdit);
            ContextMenu::execEditableMenu(editable, nullptr, ev->globalPos());
            delete editable;
            return true;
        }
        return QObject::eventFilter(obj, event);
    }

private:
};

} // namespace

// 【自定义】Qt 消息处理器：将 qWarning/qCritical/qFatal 转发到崩溃诊断缓冲区，
// 确保崩溃前的最后几条警告/错误信息不会丢失（即使日志文件没来得及 flush）。
void qtoxMessageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    QByteArray ba = msg.toLocal8Bit();
    switch (type) {
    case QtDebugMsg:
        fprintf(stderr, "Debug: %s\n", ba.constData());
        break;
    case QtInfoMsg:
        fprintf(stderr, "Info: %s\n", ba.constData());
        break;
    case QtWarningMsg:
        CRASH_DIAG_LOG(ba.constData());
        fprintf(stderr, "Warning: %s\n", ba.constData());
        break;
    case QtCriticalMsg:
        CRASH_DIAG_LOG(ba.constData());
        fprintf(stderr, "Critical: %s\n", ba.constData());
        break;
    case QtFatalMsg:
        CRASH_DIAG_LOG(ba.constData());
        fprintf(stderr, "Fatal: %s\n", ba.constData());
        abort();
    }
}

int main(int argc, char* argv[])
{
    (void)CrashDiag::global(); // 注册异常处理前预分配，崩溃现场不初始化诊断缓冲区。
    // 未处理崩溃记录到当日日志，避免已处理异常反复写调用栈。
#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(QtoxUnhandledExceptionFilter);
#endif
    qInstallMessageHandler(qtoxMessageHandler);
    CRASH_DIAG_LOG("process START");
#if defined(QT_STATIC) && defined(SPELL_CHECKING)
    Q_INIT_RESOURCE(trigrams);
#endif
    if (argc >= 3 && QByteArray(argv[1]) == "--update-progress") {
        QtPluginPaths::prepare();
        QApplication application(argc, argv);
        QtPluginPaths::enforce();
        application.setStyle(QStringLiteral("Fusion"));
        InstallProgressDialog dialog(application.arguments().value(2));
        dialog.show();
        return application.exec();
    }
    AppManager appManager(argc, argv);
    qApp->setStyle(QStringLiteral("Fusion"));

    // 全局提示词折行：超过该像素宽度的提示词自动换行显示

    // 全局下拉菜单透明背景
    qApp->installEventFilter(new ComboPopupDownFilter(qApp));

    // 全局输入框/搜索框右键菜单汉化（【自定义】）：所有可编辑/可选中控件统一切中文
    qApp->installEventFilter(new ChineseContextMenuFilter(qApp));

    // 【阶段一】updater 自愈：把编进本体的 updater/bspatch 落地到用户可写目录。
    // 阶段一只替换 qtox.exe 一个文件，装不进新 updater；不落地的话阶段二的
    // package 全量包永远自动不起来。放启动早期而非 aboutform 构造里 —— 后者
    // 只有用户点开"关于"页才构造，等不到就等于没自愈。
    landEmbeddedUpdater();

    // Register bundled Chinese font (after QApplication exists)
    const QString fontPath =
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/fonts/truetype/wqy/wqy-zenhei.ttc");
    if (QFile::exists(fontPath)) {
        const int id = QFontDatabase::addApplicationFont(fontPath);
        if (id != -1) {
            qDebug() << "Registered bundled font:" << fontPath;
        } else {
            qDebug() << "Failed to register bundled font:" << fontPath;
        }
    }

    // Register emoji font for cross-platform emoji rendering
    // COLRv1 format (NotoColorEmoji_WindowsCompatible.ttf) works with Qt 6.8+.
    // CBDT bitmap format (NotoColorEmoji.ttf) may not render on Qt < 6.9.
    const QStringList emojiFontPaths = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/fonts/NotoEmoji-Regular.ttf"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/fonts/NotoColorEmoji.ttf"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/NotoEmoji-Regular.ttf"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/NotoColorEmoji.ttf"),
        QStringLiteral("/usr/share/fonts/NotoEmoji-Regular.ttf"),
        QStringLiteral("/usr/share/fonts/NotoColorEmoji.ttf"),
    };
    for (const QString& efp : emojiFontPaths) {
        if (QFile::exists(efp)) {
            const int id = QFontDatabase::addApplicationFont(efp);
            if (id != -1) {
                qDebug() << "Registered emoji font:" << efp;
                break;
            } else {
                qDebug() << "Failed to register emoji font:" << efp;
            }
        }
    }
    const int errorcode = appManager.run();

    CRASH_DIAG_LOG("process EXIT");
    qDebug() << "Exit with status" << errorcode;
    return errorcode;
}

#ifdef QT_STATIC
#if defined(Q_OS_LINUX)
Q_IMPORT_PLUGIN(QLinuxFbIntegrationPlugin)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
Q_IMPORT_PLUGIN(QVncIntegrationPlugin)
Q_IMPORT_PLUGIN(QWaylandIntegrationPlugin)
Q_IMPORT_PLUGIN(QXcbIntegrationPlugin)
#elif defined(Q_OS_MACOS)
Q_IMPORT_PLUGIN(QCocoaIntegrationPlugin)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#elif defined(Q_OS_WASM)
Q_IMPORT_PLUGIN(QWasmIntegrationPlugin)
#else
#error "No static linking supported for platform"
#endif

#ifdef QTOX_USE_KIMG_QOI
Q_IMPORT_PLUGIN(QOIPlugin)
#endif
#endif // QT_STATIC
