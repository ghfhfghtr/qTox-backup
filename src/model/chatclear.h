#pragma once

#include <cstddef>

#include <QMultiHash>
#include <QtGlobal>

#include "src/persistence/history.h" // RowId 的真实定义（它是类型别名，无法前置声明）

/* ==========================================================================
 * 组件：会话消息清空
 * ==========================================================================
 *
 * 统一负责"把某个会话的消息全部抹掉"这件事，**只有这一个入口**。
 *
 * 为什么要有这个组件：
 *   清空消息要同时动三处 —— 数据库记录、内存消息、索引游标，
 *   三者必须一起清，漏任何一处都会出问题：
 *     只清数据库 → 内存里旧消息还显示着
 *     只清内存   → 对方一发消息触发历史同步，旧记录被拉回界面
 *     不复位游标 → 界面按旧坐标渲染，看起来像没清
 *   三件事散着写必然会漏，所以收敛到本组件，由它编排。
 *
 * 明确不做的事：
 *   本组件**不保留任何"已清空"标记**。
 *   标记会让清空后的会话永远不再写入历史 —— 关闭重开、重启都恢复不了，
 *   那是另一种功能损坏。正确语义是"抹掉此刻之前的记录，之后照常记录"，
 *   数据库清干净后本就没有旧记录可复活。
 *
 * 阅后即焚（单条 removeMessage）是另一回事，不走本组件。
 * ========================================================================== */

class ChatId;
class History;
class SessionChatLog;
class Settings;

namespace ChatClear
{
/* 抹掉某个会话的全部消息：数据库记录 + 内存消息 + 索引游标，一次清干净。
 *
 * @param history       历史数据库（可为 nullptr，此时只清内存）
 * @param chatId        目标会话
 * @param sessionLog    内存消息容器
 * @param idxToRowId    内存索引到数据库行号的映射，清空后一并清掉
 * @param settings      默认附件目录与自定义目录的边界来源；配置根目录不参与附件删除
 * @return 被抹掉的消息条数；数据库失败返回 size_t 最大值，保持消息和附件原样
 */
size_t wipeAllMessages(History* history, const ChatId& chatId, SessionChatLog& sessionLog,
                       QMultiHash<quint64, RowId>& idxToRowId, const Settings& settings);

} // namespace ChatClear
