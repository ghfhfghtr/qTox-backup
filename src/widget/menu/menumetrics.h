/*
 * menumetrics.h - 菜单尺寸与自适应（独立组件）
 *
 * 要解决的问题:
 *   在高分屏（150%/200% 缩放）上，右键菜单的字号、行高、内边距都按物理像素算，
 *   不随系统缩放变大，结果菜单显得很小、很费眼睛。
 *
 * 【本组件职责】
 * 统一菜单测量、居中绘制和缩放，供所有菜单共用：
 *   - 字号、行高、边距随全局界面倍率放大，系统高分屏由 Qt 处理
 *   - 设置一个下限，避免 100% 缩放的系统上被放大到过大
 *
 * 之所以独立成组件：右键菜单在本项目里散落在多处
 * （ContextMenu / ConferenceForm 成员标签 / 侧栏好友 / 文件菜单…），
 * 尺寸规则只应有一份，否则改一处必漏另一处。
 */
#pragma once

#include <QString>

#include <QMenu>

namespace MenuMetrics {

/**
 * @brief 当前界面的缩放倍率（1.0 = 100%）
 *
 * 与页面、头像、提示框共用 Style 的全局界面倍率，系统 DPI 由 Qt 处理。
 */
qreal scaleFactor();

/**
 * @brief 菜单正文字号（像素）
 *
 * @param base 100% 缩放下的基准字号，默认取应用当前字体
 */
int fontPixelSize(int base = 0);

/**
 * @brief 菜单项高度（像素）
 */
int itemHeight();

/**
 * @brief 菜单图标边长（像素）
 */
int iconSize();

/**
 * @brief 菜单上下左右内边距（像素）
 */
int padding();

/**
 * @brief 菜单外壳留白规则（只含尺寸，不含颜色）
 *
 * 由 Style::applyThemeToMenu() 统一并入菜单样式表。
 * 【为什么单独提供】尺寸与配色若各写一次 setStyleSheet()，后写的会把先写的整段
 * 覆盖掉 —— 这正是此前"默认主题下右键菜单黑底、字看不见"的根因。
 * 现在菜单样式表只有一个写入者（Style），这里只提供纯尺寸片段。
 */
QString styleSheet();

/**
 * @brief 按具体菜单生成尺寸规则
 *
 * 与无参版本的区别：菜单里存在子菜单项时，额外为右侧的子菜单箭头留出宽度，
 * 否则箭头会直接压在文字右端（"附件"的"件"字上像有一层重影）。
 *
 * @param menu 要生成规则的菜单，可为空（等同于无参版本）
 */
QString styleSheet(const QMenu* menu);

/**
 * @brief 统一套用到某个菜单上（字号与图标）
 *
 * 只设置字号、图标尺寸，不写样式表；行高/边距通过 styleSheet() 交给
 * Style::applyThemeToMenu() 一并写入，避免两处互相覆盖。
 *
 * @param menu 待调整的菜单，可为空（安全忽略）
 */
void apply(QMenu* menu);

}  // namespace MenuMetrics
