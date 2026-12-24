#!/usr/bin/env python3
"""统一补齐自定义消息能力与群邀请重试清理；默认只检查，--apply 才备份并写入源码。"""
import argparse
from pathlib import Path
from datetime import datetime
import shutil

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--source', required=True)
parser.add_argument('--apply', action='store_true')
args=parser.parse_args()
root=Path(args.source).resolve()
names=['Messenger.c','Messenger.h','net_crypto.c','net_crypto.h','friend_connection.c','friend_connection.h','tox.c','tox.h','group_chats.c']
texts={name:(root/'toxcore'/name).read_text(encoding='utf-8') for name in names}
def replace(name,old,new):
    assert texts[name].count(old)==1,(name,'定位不唯一',old[:70])
    texts[name]=texts[name].replace(old,new,1)

if 'MESSAGE_CUSTOM,' not in texts['Messenger.h']:
    replace('Messenger.h','    MESSAGE_ACTION,','    MESSAGE_ACTION,\n    MESSAGE_CUSTOM,')
if 'PACKET_ID_CUSTOM' not in texts['net_crypto.h']:
    line=next(line for line in texts['net_crypto.h'].splitlines() if 'PACKET_ID_ACTION ' in line)
    replace('net_crypto.h',line,line+'\n    PACKET_ID_CUSTOM             = 66, // 独立控制消息，不经过聊天正文')
if 'TOX_MESSAGE_TYPE_CUSTOM,' not in texts['tox.h']:
    replace('tox.h','    TOX_MESSAGE_TYPE_ACTION,','    TOX_MESSAGE_TYPE_ACTION,\n    TOX_MESSAGE_TYPE_CUSTOM,')

# 群邀请建立直连时优先使用好友已验证的 UDP 连接地址；DHT 地址可能尚未建立或已过期。
if 'qtox_active_friend_ip_port' not in texts['friend_connection.c']:
    marker = 'const IP_Port *friend_conn_get_dht_ip_port(const Friend_Conn *fc)'
    pos = texts['friend_connection.c'].index(marker)
    texts['friend_connection.c'] = texts['friend_connection.c'][:pos] + '''bool qtox_active_friend_ip_port(const Friend_Connections *fr_c, const Friend_Conn *fc, IP_Port *ip_port)
{
    return qtox_active_crypto_ip_port(fr_c->net_crypto, fc->crypt_connection_id, ip_port);
}

''' + texts['friend_connection.c'][pos:]
    replace('friend_connection.h', 'const IP_Port *_Nullable friend_conn_get_dht_ip_port(const Friend_Conn *_Nonnull fc);',
            'const IP_Port *_Nullable friend_conn_get_dht_ip_port(const Friend_Conn *_Nonnull fc);\nbool qtox_active_friend_ip_port(const Friend_Connections *_Nonnull fr_c, const Friend_Conn *_Nonnull fc, IP_Port *_Nonnull ip_port);')
    replace('net_crypto.h', 'int set_direct_ip_port(Net_Crypto *_Nonnull c, int crypt_connection_id, const IP_Port *_Nonnull ip_port, bool connected);',
            'int set_direct_ip_port(Net_Crypto *_Nonnull c, int crypt_connection_id, const IP_Port *_Nonnull ip_port, bool connected);\nbool qtox_active_crypto_ip_port(const Net_Crypto *_Nonnull c, int crypt_connection_id, IP_Port *_Nonnull ip_port);')
    marker = 'static int send_packet_to('
    pos = texts['net_crypto.c'].index(marker)
    texts['net_crypto.c'] = texts['net_crypto.c'][:pos] + '''bool qtox_active_crypto_ip_port(const Net_Crypto *c, int crypt_connection_id, IP_Port *ip_port)
{
    bool direct_connected = false;
    if (!crypto_connection_status(c, crypt_connection_id, &direct_connected, nullptr) || !direct_connected) {
        return false;
    }
    *ip_port = return_ip_port_connection(c, crypt_connection_id);
    return ipport_isset(ip_port);
}

''' + texts['net_crypto.c'][pos:]
    replace('group_chats.c', '''    const IP_Port *friend_ip_port = friend_conn_get_dht_ip_port(connection);

    if (!ipport_isset(friend_ip_port)) {
        return false;
    }

    gconn->addr.ip_port = *friend_ip_port;
''', '''    IP_Port active_ip_port;
    if (qtox_active_friend_ip_port(m->fr_c, connection, &active_ip_port)) {
        gconn->addr.ip_port = active_ip_port;
        return true;
    }

    const IP_Port *friend_ip_port = friend_conn_get_dht_ip_port(connection);
    if (!ipport_isset(friend_ip_port)) {
        return false;
    }

    gconn->addr.ip_port = *friend_ip_port;
''')

# 群邀请确认后可复用好友经过加密通道分享的中继。
if 'qtox_copy_friend_relays' not in texts['friend_connection.c']:
    marker = 'const IP_Port *friend_conn_get_dht_ip_port(const Friend_Conn *fc)'
    pos = texts['friend_connection.c'].index(marker)
    texts['friend_connection.c'] = texts['friend_connection.c'][:pos] + '''uint32_t qtox_copy_friend_relays(const Friend_Conn *fc, Node_format *nodes, uint32_t capacity)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < FRIEND_MAX_STORED_TCP_RELAYS && count < capacity; ++i) {
        const uint16_t index = (fc->tcp_relay_counter - (i + 1)) % FRIEND_MAX_STORED_TCP_RELAYS;
        if (ipport_isset(&fc->tcp_relays[index].ip_port)) {
            nodes[count++] = fc->tcp_relays[index];
        }
    }
    return count;
}

''' + texts['friend_connection.c'][pos:]
    replace('friend_connection.h', 'const IP_Port *_Nullable friend_conn_get_dht_ip_port(const Friend_Conn *_Nonnull fc);',
            'const IP_Port *_Nullable friend_conn_get_dht_ip_port(const Friend_Conn *_Nonnull fc);\nuint32_t qtox_copy_friend_relays(const Friend_Conn *_Nonnull fc, Node_format *_Nonnull nodes, uint32_t capacity);')

# 清理曾在邀请确认之前预置中继的试验代码：它可能使已消费的邀请被重放。
early_relay = '''    /* 复用邀请好友分享的中继，减少私有群首次握手等待。 */
    const Friend *inviter = &c->messenger->friendlist[friend_number];
    const Friend_Conn *friend_connection = get_conn(c->messenger->fr_c, inviter->friendcon_id);
    GC_Connection *gconn = get_gc_connection(chat, peer_id);
    if (friend_connection != nullptr && gconn != nullptr) {
        Node_format relays[GCC_MAX_TCP_SHARED_RELAYS];
        const uint32_t count = qtox_copy_friend_relays(friend_connection, relays, GCC_MAX_TCP_SHARED_RELAYS);
        const uint32_t added = add_gc_tcp_relays(chat, gconn, relays, count);
        gconn->friend_number = friend_number;
        LOGGER_INFO(chat->log, "Group invitation friend relays: available=%u added=%u", count, added);
    }

'''
assert texts['group_chats.c'].count(early_relay) <= 1
texts['group_chats.c'] = texts['group_chats.c'].replace(early_relay, '')

if 'QTOX_GROUP_CONFIRMED_FRIEND_RELAYS' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('int handle_gc_invite_confirmed_packet(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    marker = '    if (tcp_relays_added == 0 && '
    pos = block.index(marker)
    block = block[:pos] + '''    /* QTOX_GROUP_CONFIRMED_FRIEND_RELAYS: 确认包之后才复用好友中继。 */
    const Friend *inviter = &c->messenger->friendlist[friend_number];
    const Friend_Conn *friend_connection = get_conn(c->messenger->fr_c, inviter->friendcon_id);
    if (friend_connection != nullptr && gconn->tcp_relays_count == 0) {
        Node_format saved_relays[GCC_MAX_TCP_SHARED_RELAYS];
        const uint32_t count = qtox_copy_friend_relays(friend_connection, saved_relays, GCC_MAX_TCP_SHARED_RELAYS);
        tcp_relays_added += add_gc_tcp_relays(chat, gconn, saved_relays, count);
    }

''' + block[pos:]
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 只记录握手阶段和数量，便于区分发送端没有确认、缺中继和确认后仍不通。
if 'QTOX_GROUP_INVITE_ROUTE_DIAGNOSTIC' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('bool handle_gc_invite_accepted_packet(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    if (num_tcp_relays == 0 && !has_ip_port) {'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_INVITE_ROUTE_DIAGNOSTIC */
    LOGGER_INFO(chat->log, "Group invite accepted route: relays=%u direct=%u", num_tcp_relays, has_ip_port);
''' + old)
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 无 UDP 地址时，邀请确认提供的中继也可以走群协议已有的 OOB 握手。
if 'QTOX_GROUP_INVITE_OOB_ROUTE' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('int handle_gc_invite_confirmed_packet(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    gconn->pending_handshake_type = HS_INVITE_REQUEST;'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_INVITE_OOB_ROUTE: 只在确认邀请后尝试中继直达握手。 */
    if (!has_ip_port && gconn->tcp_relays_count > 0) {
        Node_format relay = {{0}};
        if (gcc_copy_tcp_relay(chat->rng, &relay, gconn)) {
            memcpy(gconn->oob_relay_pk, relay.public_key, CRYPTO_PUBLIC_KEY_SIZE);
            gconn->is_oob_handshake = true;
        }
    }
''' + old)
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]
if 'QTOX_GROUP_OOB_STANDARD_FALLBACK' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('static bool send_pending_handshake(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '''    if (gconn->is_oob_handshake) {
        return send_gc_oob_handshake_request(chat, gconn);
    }
'''
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_OOB_STANDARD_FALLBACK: 中继直达失败时保留常规路径。 */
    if (gconn->is_oob_handshake && send_gc_oob_handshake_request(chat, gconn)) {
        return true;
    }
''')
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 仅私有群的未确认邀请握手加快重试；其他成员连接与握手响应沿用原间隔。
if 'QTOX_GROUP_INVITE_HANDSHAKE_INTERVAL' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('static bool send_pending_handshake(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    if (!mono_time_is_timeout(chat->mono_time, gconn->last_handshake_request, GC_SEND_HANDSHAKE_INTERVAL)) {'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_INVITE_HANDSHAKE_INTERVAL: 入群请求较快重试，其余保持原频率。 */
    const uint64_t request_interval = chat->join_type == HJ_PRIVATE && !gconn->confirmed
                                      && gconn->pending_handshake_type == HS_INVITE_REQUEST
                                      ? 1 : GC_SEND_HANDSHAKE_INTERVAL;
    if (!mono_time_is_timeout(chat->mono_time, gconn->last_handshake_request, request_interval)) {''')
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 在已确认的私有群邀请中交替尝试中继直达与常规通路，避免单一路径持续未响应。
if 'QTOX_GROUP_INVITE_ALTERNATE_ROUTE' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('static bool send_pending_handshake(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '''    if (gconn->is_oob_handshake && send_gc_oob_handshake_request(chat, gconn)) {
        return true;
    }
'''
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_INVITE_ALTERNATE_ROUTE: 私有群邀请交替尝试两条路径。 */
    const bool alternate = chat->join_type == HJ_PRIVATE && !gconn->confirmed
                           && gconn->pending_handshake_type == HS_INVITE_REQUEST;
    if (gconn->is_oob_handshake && (!alternate || gconn->handshake_attempts % 2 == 0)) {
        const bool sent = send_gc_oob_handshake_request(chat, gconn);
        if (alternate && sent) ++gconn->handshake_attempts;
        if (sent) return true;
    }
''')
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 仅记录握手状态转换，不记录成员标识或消息内容，用于区分链路与状态同步耗时。
if 'QTOX_GROUP_HANDSHAKE_TIMING' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('static int handle_gc_handshake_request(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    gconn->is_pending_handshake_response = true;'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_HANDSHAKE_TIMING: 只记录状态变化。 */
    if (!gconn->is_pending_handshake_response) {
        LOGGER_INFO(chat->log, "Group handshake request accepted: group=%u", chat->group_number);
    }
''' + old)
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]
    start = texts['group_chats.c'].index('static int handle_gc_handshake_response(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    gconn->handshaked = true;'
    assert block.count(old) == 1
    block = block.replace(old, '''    if (!gconn->handshaked) {
        LOGGER_INFO(chat->log, "Group handshake response accepted: group=%u", chat->group_number);
    }
''' + old)
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]
    start = texts['group_chats.c'].index('int handle_gc_invite_confirmed_packet(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    gconn->pending_handshake_type = HS_INVITE_REQUEST;'
    assert block.count(old) == 1
    block = block.replace(old, '''    LOGGER_INFO(chat->log, "Group invite confirmed route: relays=%u direct=%u", gconn->tcp_relays_count, has_ip_port);
''' + old)
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 接受确认时，中继可能已由邀请好友预先加入；重复加入返回零不代表没有可用中继。
if 'QTOX_GROUP_EXISTING_RELAY_FIX' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('int handle_gc_invite_confirmed_packet(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    if (tcp_relays_added == 0 && !has_ip_port) {'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_EXISTING_RELAY_FIX: 已有中继也属于可用连接信息。 */
    if (tcp_relays_added == 0 && gconn->tcp_relays_count == 0 && !has_ip_port) {''')
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]

# 未完成入群可能被写入存档；连接中或离线的旧槽不应挡住新的邀请。
if 'QTOX_GROUP_PENDING_INVITE_FIX' not in texts['group_chats.c']:
    start = texts['group_chats.c'].index('bool group_not_added(')
    end = texts['group_chats.c'].index('\n}', start) + 2
    block = texts['group_chats.c'][start:end]
    old = '    return !group_exists(c, chat_id);'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_PENDING_INVITE_FIX: 未连接的旧槽不能挡住新邀请。 */
    if (!group_exists(c, chat_id)) return true;
    const GC_Chat *chat = gc_get_group_by_public_key(c, chat_id);
    return chat != nullptr && chat->connection_state != CS_CONNECTED;''')
    texts['group_chats.c'] = texts['group_chats.c'][:start] + block + texts['group_chats.c'][end:]
if 'QTOX_GROUP_CONNECTED_STATE_FIX' not in texts['tox.c']:
    start = texts['tox.c'].index('bool tox_group_is_connected(')
    end = texts['tox.c'].index('\n}', start) + 2
    block = texts['tox.c'][start:end]
    old = '    const bool ret = chat->connection_state == CS_CONNECTED || chat->connection_state == CS_CONNECTING;'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* QTOX_GROUP_CONNECTED_STATE_FIX: 连接中不是已经入群。 */
    const bool ret = chat->connection_state == CS_CONNECTED;''')
    texts['tox.c'] = texts['tox.c'][:start] + block + texts['tox.c'][end:]
if 'case PACKET_ID_CUSTOM:' not in texts['Messenger.c']:
    marker='        case PACKET_ID_INVITE_CONFERENCE:'
    replace('Messenger.c',marker,'        case PACKET_ID_CUSTOM:\n            return m_handle_packet_message(m, friendcon_id, payload, payload_length, MESSAGE_CUSTOM, userdata);\n'+marker)
if 'bool m_message_type_is_supported(uint8_t type)' not in texts['Messenger.c']:
    marker='int m_send_message_generic('
    pos=texts['Messenger.c'].index(marker)
    texts['Messenger.c']=texts['Messenger.c'][:pos]+'''// 校验与能力查询共用同一规则，避免公共接口与内部实现再次不一致。
bool m_message_type_is_supported(uint8_t type)
{
    return type <= MESSAGE_CUSTOM;
}

'''+texts['Messenger.c'][pos:]
    old='if (type > MESSAGE_CUSTOM)' if 'if (type > MESSAGE_CUSTOM)' in texts['Messenger.c'] else 'if (type > MESSAGE_ACTION)'
    replace('Messenger.c',old,'if (!m_message_type_is_supported(type))')
if 'bool m_message_type_is_supported(uint8_t type);' not in texts['Messenger.h']:
    pos=texts['Messenger.h'].index('int m_send_message_generic(')
    texts['Messenger.h']=texts['Messenger.h'][:pos]+'bool m_message_type_is_supported(uint8_t type);\n\n'+texts['Messenger.h'][pos:]
if 'bool tox_message_type_is_supported(uint8_t type)' not in texts['tox.c']:
    pos=texts['tox.c'].index('uint32_t tox_friend_send_message(')
    texts['tox.c']=texts['tox.c'][:pos]+'''// 客户端先查实际加载库能力，不把类型编号硬塞给不支持的旧核心库。
bool tox_message_type_is_supported(uint8_t type)
{
    return m_message_type_is_supported(type);
}

'''+texts['tox.c'][pos:]
if 'bool tox_message_type_is_supported(uint8_t type);' not in texts['tox.h']:
    replace('tox.h','uint32_t tox_version_major(void);','uint32_t tox_version_major(void);\n\n// 查询库实际支持的消息类型，不依赖客户端头文件或版本号猜测。\nbool tox_message_type_is_supported(uint8_t type);')
# 退群只是设置 flag_exit，下一次 do_gc 才释放；重新邀请不得把确认包送进旧群槽。
if 'QTOX_GROUP_INVITE_RETRY_FIX' not in texts['group_chats.c']:
    name = 'group_chats.c'
    start = texts[name].index('GC_Chat *gc_get_group_by_public_key(')
    end = texts[name].index('\n}', start) + 2
    block = texts[name][start:end]
    old = 'if (chat->connection_state == CS_NONE)'
    assert block.count(old) == 1
    block = block.replace(old, '/* QTOX_GROUP_INVITE_RETRY_FIX: 跳过已退群、尚未释放的槽。 */\n        if (chat->connection_state == CS_NONE || chat->flag_exit)')
    texts[name] = texts[name][:start] + block + texts[name][end:]

    # 接受邀请失败时立即释放尚未成功建立的群，避免下一张邀请被幽灵槽截获。
    start = texts[name].index('int gc_accept_invite(')
    end = texts[name].index('\n}', start) + 2
    block = texts[name][start:end]
    old = 'if (peer_id < 0) {\n        return -2;'
    assert block.count(old) == 1
    block = block.replace(old, 'if (peer_id < 0) {\n        group_delete(c, chat);\n        return -2;')
    old = 'if (send_gc_invite_accepted_packet(c->messenger, chat, friend_number) != 0) {\n        return -7;'
    assert block.count(old) == 1
    block = block.replace(old, 'if (send_gc_invite_accepted_packet(c->messenger, chat, friend_number) != 0) {\n        group_delete(c, chat);\n        return -7;')
    texts[name] = texts[name][:start] + block + texts[name][end:]

# 密码校验失败不能提前消耗邀请；只有确认入群后才撤销本次授权。
if 'QTOX_GROUP_PASSWORD_RETRY_FIX' not in texts['group_chats.c']:
    name = 'group_chats.c'
    start = texts[name].index('static bool friend_was_invited(')
    end = texts[name].index('\n}', start) + 2
    block = texts[name][start:end]
    old = '            chat->saved_invites[i] = -1;\n'
    assert block.count(old) == 1
    block = block.replace(old, '            /* QTOX_GROUP_PASSWORD_RETRY_FIX: 密码失败可继续使用尚未完成的邀请。 */\n')
    texts[name] = texts[name][:start] + block + texts[name][end:]

    start = texts[name].index('static int handle_gc_peer_info_response(')
    end = texts[name].index('\n}', start) + 2
    block = texts[name][start:end]
    old = '    gconn->confirmed = true;'
    assert block.count(old) == 1
    block = block.replace(old, old + '''

    /* 密码与成员身份均已验证成功，才消费该好友的一次性邀请。 */
    if (!was_confirmed && gconn->friend_number >= 0) {
        for (size_t i = 0; i < MAX_GC_SAVED_INVITES; ++i) {
            if (chat->saved_invites[i] == gconn->friend_number) {
                chat->saved_invites[i] = -1;
            }
        }
    }''')
    texts[name] = texts[name][:start] + block + texts[name][end:]

    start = texts[name].index('bool handle_gc_invite_accepted_packet(')
    end = texts[name].index('\n}', start) + 2
    block = texts[name][start:end]
    old = '    const int peer_number = peer_add(chat, nullptr, invite_chat_pk);\n\n'
    assert block.count(old) == 1
    block = block.replace(old, '')
    old = '    GC_Connection *gconn = get_gc_connection(chat, peer_number);'
    assert block.count(old) == 1
    block = block.replace(old, '''    /* 未被邀请的请求不得先生成未确认成员，避免留下幽灵头像。 */
    const int peer_number = peer_add(chat, nullptr, invite_chat_pk);
    if (peer_number < 0) {
        return false;
    }

''' + old)
    texts[name] = texts[name][:start] + block + texts[name][end:]

# 幂等检查同时校验完整性，不能只看标记而漏掉授权消费或鉴权顺序。
native = texts['group_chats.c']
start = native.index('static bool friend_was_invited(')
lookup = native[start:native.index('\n}', start)]
assert 'chat->saved_invites[i] = -1;' not in lookup, '邀请仍被提前消费'
start = native.index('static int handle_gc_peer_info_response(')
confirmation = native[start:native.index('\n}', start)]
assert 'if (!was_confirmed && gconn->friend_number >= 0)' in confirmation, '缺少成功入群后的授权清理'
assert 'chat->saved_invites[i] = -1;' in confirmation, '成功入群后未消费邀请'
start = native.index('bool handle_gc_invite_accepted_packet(')
acceptance = native[start:native.index('\n}', start)]
assert acceptance.index('friend_was_invited(') < acceptance.index('peer_add('), '必须先鉴权再分配成员'

changed=[name for name in names if texts[name]!=(root/'toxcore'/name).read_text(encoding='utf-8')]
if args.apply and changed:
    backup=root/('qtox-control-backup-'+datetime.now().strftime('%Y%m%d-%H%M%S'))
    backup.mkdir()
    for name in changed:
        path=root/'toxcore'/name
        shutil.copy2(path,backup/name)
        raw=path.read_bytes()
        newline='\r\n' if b'\r\n' in raw else '\n'
        path.write_bytes(texts[name].replace('\r\n','\n').replace('\n',newline).encode('utf-8'))
    print('备份:',backup)
print('已写入' if args.apply else '待修改',len(changed),'个文件:',', '.join(changed))
