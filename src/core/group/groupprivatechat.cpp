/*
 * groupprivatechat.cpp - 发起群内私聊的交互实现
 *
 * 只做三件事：收集输入、调用 PrivateMessage 发送、呈现结果。
 * 不含任何业务规则（长度上限、错误码翻译都在 PrivateMessage 里）。
 */
#include "groupprivatechat.h"

#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QWidget>

#include "src/core/core.h"
#include "src/core/group/groupprivatemessage.h"
#include "src/core/toxpk.h"

namespace Group {

bool startPrivateChat(QWidget* parent, Core& core, uint32_t groupId, uint32_t peerNumber,
                     const QString& peerName, const ToxPk& peerPk, QString* sentContent)
{
    bool ok = false;
    const QString text = QInputDialog::getText(parent, QObject::tr("私聊 %1").arg(peerName),
                                               QObject::tr("私聊内容（仅对方可见）："),
                                               QLineEdit::Normal, QString(), &ok);
    if (!ok) {
        return false;
    }

    const QString content = text.trimmed();
    if (content.isEmpty()) {
        return false;
    }

    /* 校验与发送全部交给 PrivateMessage，本组件不重复定义长度规则，
     * 避免"发送失败 错误码 7"这种天书再次出现。 */
    QString reason;
    // 输入期间成员可能退群再加入，发送前按公钥重新查询编号。
    peerNumber = core.getConferencePeerNumber(groupId, peerPk);
    if (peerNumber == UINT32_MAX) {
        QMessageBox::warning(parent, QObject::tr("私聊未发出"), QObject::tr("该成员已不在群里"));
        return false;
    }
    const auto result = PrivateMessage::send(core, groupId, peerNumber, content, &reason);
    if (result != PrivateMessage::Result::Sent) {
        QMessageBox::warning(parent, QObject::tr("私聊未发出"),
                             reason.isEmpty() ? QObject::tr("发送失败，请稍后重试。") : reason);
        return false;
    }

    qInfo().nospace() << "[GrpLog] 群内私聊发出 grp=" << groupId
                      << " peer=" << peerNumber << " pk=" << peerPk.toString().left(16)
                      << " len=" << content.size();
    if (sentContent) *sentContent = content;
    return true;
}

}  // namespace Group
