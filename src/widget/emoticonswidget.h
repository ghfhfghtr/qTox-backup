/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */
#pragma once

#include <QMenu>
#include <QElapsedTimer>
#include <QMap>
#include <QScrollArea>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

class QIcon;
class QPushButton;
class SmileyPack;
class Settings;
class Style;

class EmoticonsWidget : public QMenu
{
    Q_OBJECT
public:
    EmoticonsWidget(SmileyPack& smileyPack, Settings& settings, Style& style,
                    QWidget* parent = nullptr);

signals:
    void insertEmoticon(QString str);
    /* 分片构建全部完成（此时才适合弹窗，否则用户会看到面板一点点长出来） */
    void buildFinished();

private slots:
    void onSmileyClicked();
    void switchCategory(int index);
    void reloadTheme();
    /* 分片构建表情网格的定时器回调 */
    void buildNextEmoticonSlice();

protected:
    void mouseReleaseEvent(QMouseEvent* ev) final;
    void wheelEvent(QWheelEvent* event) final;
    void keyPressEvent(QKeyEvent* e) final;

private:
    /* 根据 Unicode codepoint 确定表情分类索引 */
    static int categoryForCodepoint(uint32_t cp);
    static uint32_t parseCodepoint(const QString& fileAttr);

    void buildCategoryButtons();
    void buildCategoryPages();
    void updatePopupSize();
    /* 分类标签按钮的主题样式（构造与主题刷新共用） */
    QString tabButtonStyleSheet() const;

    QVBoxLayout* m_layout = nullptr;
    QWidget* m_tabBar = nullptr;              /* 分类标签栏 */
    QScrollArea* m_scrollArea = nullptr;      /* 垂直滚动区域 */
    QWidget* m_scrollContent = nullptr;       /* 滚动内容 */
    QGridLayout* m_categoryLayouts[9];        /* 每个分类的网格布局 */
    int m_currentCategory = 0;
    QList<QPushButton*> m_tabButtons;
    QList<std::shared_ptr<QIcon>> emoticonsIcons;

    /* 【性能修复】表情分片构建状态：1833 个表情一次性建完要 1.4s，
     * 会把打开面板时的 GUI 事件循环整段堵死（实测 [EmoteLag] 1418ms / 阻塞 2098ms），
     * 改为每片建 N 个就让出事件循环。 */
    QTimer* m_emoticonBuildTicker = nullptr;
    QList<QStringList> m_pendingEmoticonSets;
    int m_emoticonBuildIndex = 0;
    int m_emoticonSlowCount = 0;
    bool m_buildFinished = false;
    QElapsedTimer m_emoticonBuildTimer;

    SmileyPack& smileyPack;
    Settings& settings;
    Style& style;

public:
    QSize sizeHint() const override;
    /* 表情是否已全部构建完成 */
    bool isBuildFinished() const { return m_buildFinished; }
    /* 每次弹出前复位视图（与首次构造时一致：回到顶部 + 第一个分类） */
    void resetView();
};
