#include "chatclear.h"

#include "src/model/sessionchatlog.h"
#include "src/persistence/history.h"
#include "src/persistence/messageattachmentcleanup.h"
#include <limits>

/* 清空内存侧。
 *
 * 索引游标必须复位 —— 它是独立成员，不随容器 clear() 自动重置，
 * 不复位的话界面会按旧坐标继续渲染旧消息（实测清空后仍返回 8）。
 *
 * 复位到 0 而不是初始下标：ChatLogIdx 体系就是"数据库累计条数"，
 * 起始下标由 getInitialChatLogIdx() 取自数据库现有条数。
 * 数据库已清空，该值即为 0，内存坐标必须与之一致；
 * 保留旧坐标会让内存与数据库彻底错位，后续加载与新消息的索引全部对不上。
 */
static void wipeMemory(SessionChatLog& sessionLog)
{
    sessionLog.clearAll();
}

size_t ChatClear::wipeAllMessages(History* history, const ChatId& chatId, SessionChatLog& sessionLog,
                                  QMultiHash<quint64, RowId>& idxToRowId, const Settings& settings)
{
    /* 内存侧条数：先取，因为清完内存就取不到了 */
    const size_t inMemory = static_cast<size_t>(sessionLog.getNextIdx().get());

    QStringList memoryFiles;
    for (auto idx = sessionLog.getFirstIdx(); idx < sessionLog.getNextIdx(); ++idx) {
        const auto& item = sessionLog.at(idx);
        if (item.getContentType() == ChatLogItem::ContentType::fileTransfer)
            memoryFiles.append(item.getContentAsFile().file.filePath);
    }

    size_t removed = 0;
    const auto preservedFiles = sessionLog.attachmentPathsToPreserve();
    if (history != nullptr && history->isValid()) {
        /* 按会话整会话删除，而不是按已加载的行号删。
         * 分页加载只把窗口内的消息映射成行号，窗口外的历史根本没进过内存，
         * 按行号删根本删不到 —— 那正是"清空后对方一发消息旧记录又回来"的根因。 */
        const int result = history->removeAllMessagesByChatId(chatId, memoryFiles, preservedFiles);
        if (result < 0)
            return std::numeric_limits<size_t>::max();
        removed = static_cast<size_t>(result);
    } else {
        MessageAttachmentCleanup::removeFiles(memoryFiles,
            MessageAttachmentCleanup::defaultRoots(settings),
            MessageAttachmentCleanup::customDirectories(settings, chatId), preservedFiles);
    }

    idxToRowId.clear();
    wipeMemory(sessionLog);

    return removed != 0 ? removed : inMemory;
}
