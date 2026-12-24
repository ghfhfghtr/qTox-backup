/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "bootstrapnodeupdater.h"
#include "networkrequestpolicy.h"

#include "src/core/toxpk.h"
#include "src/persistence/paths.h"

#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>
#include <QMutex>
#include <QMutexLocker>

#include <cstdint>

namespace NodeFields {
const QLatin1String status_udp{"status_udp"};
const QLatin1String status_tcp{"status_tcp"};
const QLatin1String ipv4{"ipv4"};
const QLatin1String ipv6{"ipv6"};
const QLatin1String public_key{"public_key"};
const QLatin1String udp_port{"port"};
const QLatin1String maintainer{"maintainer"};
const QLatin1String tcp_ports{"tcp_ports"};
const QStringList neededFields{status_udp, status_tcp, ipv4,      ipv6,
                               public_key, udp_port,   tcp_ports, maintainer};
} // namespace NodeFields

namespace {
const QUrl NodeListAddress{"https://nodes.tox.chat/json"};
const QLatin1String jsonNodeArrayName{"nodes"};
const QLatin1String emptyAddress{"-"};
const QRegularExpression ToxPkRegEx(QString("(^|\\s)[A-Fa-f0-9]{%1}($|\\s)").arg(64));
const QLatin1String builtinNodesFile{":/conf/nodes.json"};

void jsonNodeToDhtServer(const QJsonObject& node, QList<DhtServer>& outList)
{
    // first check if the node in question has all needed fields
    bool found = true;
    for (const auto& key : NodeFields::neededFields) {
        found &= node.contains(key);
    }

    if (!found) {
        qDebug() << "Node is missing required fields.";
        return;
    }

    const QString public_key = node[NodeFields::public_key].toString({});
    const auto udp_port = node[NodeFields::udp_port].toInt(-1);
    const auto status_udp = node[NodeFields::status_udp].toBool(false);
    const auto status_tcp = node[NodeFields::status_tcp].toBool(false);
    const QString maintainer = node[NodeFields::maintainer].toString({});

    std::vector<uint16_t> tcp_ports;
    const auto jsonTcpPorts = node[NodeFields::tcp_ports].toArray();
    for (int i = 0; i < jsonTcpPorts.count(); ++i) {
        const auto port = jsonTcpPorts.at(i).toInt();
        if (port < 1 || port > std::numeric_limits<uint16_t>::max()) {
            qDebug() << "Invalid TCP port in nodes list:" << port;
            return;
        }
        tcp_ports.emplace_back(static_cast<uint16_t>(port));
    }

    // nodes.tox.chat doesn't use empty strings for empty addresses
    QString ipv6_address = node[NodeFields::ipv6].toString({});
    if (ipv6_address == emptyAddress) {
        ipv6_address = QString{};
    }

    QString ipv4_address = node[NodeFields::ipv4].toString({});
    if (ipv4_address == emptyAddress) {
        ipv4_address = QString{};
    }

    if (ipv4_address.isEmpty() && ipv6_address.isEmpty()) {
        qWarning() << "Both ipv4 and ipv4 addresses are empty for" << public_key;
    }

    if (status_udp && udp_port == -1) {
        qWarning() << "UDP enabled but no UDP port for" << public_key;
    }

    if (status_tcp && tcp_ports.empty()) {
        qWarning() << "TCP enabled but no TCP ports for:" << public_key;
    }

    if (udp_port < 1 || udp_port > std::numeric_limits<uint16_t>::max()) {
        qDebug() << "Invalid port in nodes list:" << udp_port;
        return;
    }
    const auto udp_port_u16 = static_cast<quint16>(udp_port);

    if (!public_key.contains(ToxPkRegEx)) {
        qDebug() << "Invalid public key in nodes list" << public_key;
        return;
    }

    DhtServer server;
    server.statusUdp = true;
    server.statusTcp = status_tcp;
    server.tcpPorts = tcp_ports;
    server.publicKey = ToxPk{public_key};
    server.udpPort = udp_port_u16;
    server.maintainer = maintainer;
    server.ipv4 = ipv4_address;
    server.ipv6 = ipv6_address;
    outList.append(server);
}

QList<DhtServer> jsonToNodeList(const QJsonDocument& nodeList)
{
    QList<DhtServer> result;

    if (!nodeList.isObject()) {
        qWarning() << "Bootstrap JSON is missing root object";
        return result;
    }

    QJsonObject rootObj = nodeList.object();
    if (!(rootObj.contains(jsonNodeArrayName) && rootObj[jsonNodeArrayName].isArray())) {
        qWarning() << "Bootstrap JSON is missing nodes array";
        return result;
    }
    const QJsonArray nodes = rootObj[jsonNodeArrayName].toArray();
    for (const auto node : nodes) {
        if (node.isObject()) {
            jsonNodeToDhtServer(node.toObject(), result);
        }
    }

    return result;
}

QList<DhtServer> loadNodesFile(const QString& file)
{
    QFile nodesFile{file};
    if (!nodesFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "Couldn't read bootstrap nodes from" << file;
        return {};
    }

    const QByteArray data = nodesFile.readAll();
    nodesFile.close();

    QJsonParseError parseError;
    auto jsonDoc = QJsonDocument::fromJson(data, &parseError);
    if (jsonDoc.isNull()) {
        qWarning() << "Failed to parse bootstrap nodes JSON from" << file << ":"
                   << parseError.errorString() << "at offset" << parseError.offset;
        return {};
    }

    const auto nodes = jsonToNodeList(jsonDoc);
    qDebug() << "Loaded" << nodes.size() << "bootstrap nodes from" << file;
    return nodes;
}

QByteArray serialize(QList<DhtServer> nodes)
{
    QJsonArray jsonNodes;
    for (auto& node : nodes) {
        QJsonObject nodeJson;
        nodeJson.insert(NodeFields::status_udp, node.statusUdp);
        nodeJson.insert(NodeFields::status_tcp, node.statusTcp);
        nodeJson.insert(NodeFields::ipv4, node.ipv4);
        nodeJson.insert(NodeFields::ipv6, node.ipv6);
        nodeJson.insert(NodeFields::public_key, node.publicKey.toString());
        nodeJson.insert(NodeFields::udp_port, node.udpPort);
        nodeJson.insert(NodeFields::maintainer, node.maintainer);

        QJsonArray tcp_ports;
        for (const unsigned short tcpPort : node.tcpPorts) {
            tcp_ports.push_back(tcpPort);
        }
        nodeJson.insert(NodeFields::tcp_ports, tcp_ports);
        jsonNodes.append(nodeJson);
    }
    QJsonObject rootObj;
    rootObj.insert("nodes", jsonNodes);

    const QJsonDocument doc{rootObj};
    return doc.toJson(QJsonDocument::Indented);
}

void createExampleBootstrapNodesFile(const QString& examplePath)
{
    // 后台生成可编辑的节点示例；仅内容变化时原子更新，避免每次登录重复落盘。
    static QMutex exampleMutex;
    QMutexLocker guard(&exampleMutex);
    auto buildInNodes = loadNodesFile(builtinNodesFile);
    auto serializedNodes = serialize(buildInNodes);

    QFile existing(examplePath);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == serializedNodes) return;
    existing.close();
    QSaveFile outFile(examplePath);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "createExampleBootstrapNodesFile: Can't open file";
        return;
    }
    if (outFile.write(serializedNodes) != serializedNodes.size() || !outFile.commit())
        qWarning() << "Could not save example bootstrap nodes file";
}
} // namespace

/**
 * @brief Fetches a list of currently online bootstrap nodes from node.tox.chat
 * @param proxy Proxy to use for the lookup, must outlive this object
 */
BootstrapNodeUpdater::BootstrapNodeUpdater(const QNetworkProxy& proxy_, Paths& paths_, QObject* parent,
                                           const QUrl& source)
    : QObject{parent}
    , proxy{proxy_}
    , paths{paths_}
    , nodeListAddress{source.isEmpty() ? NodeListAddress : source}
{
    // 示例文件不参与实际联网；只捕获路径，后台任务不持有账号或 QObject。
    const QString examplePath = paths_.getExampleNodesFilePath();
    QThreadPool::globalInstance()->start([examplePath] {
        createExampleBootstrapNodesFile(examplePath);
    });
}

QList<DhtServer> BootstrapNodeUpdater::getBootstrapNodes() const
{
    const auto userFilePath = paths.getUserNodesFilePath();
    if (QFile::exists(userFilePath)) {
        qDebug() << "User bootstrap nodes file found at" << userFilePath;
        auto nodes = loadNodesFile(userFilePath);
        if (!nodes.isEmpty()) {
            return nodes;
        }
        qWarning()
            << "User bootstrap nodes file was empty or invalid, falling back to built-in nodes";
    } else {
        qDebug() << "No user bootstrap nodes file at" << userFilePath << ", using built-in nodes";
    }
    return loadNodesFile(builtinNodesFile);
}

void BootstrapNodeUpdater::requestBootstrapNodes()
{
    // 仅在确实请求在线节点时初始化网络后端，登录无需为此等待系统网络服务。
    if (!nam) {
        nam = std::make_unique<QNetworkAccessManager>(this);
        connect(nam.get(), &QNetworkAccessManager::finished, this, &BootstrapNodeUpdater::onRequestComplete);
    }
    nam->setProxy(proxy);

    QNetworkRequest request{nodeListAddress};
    NetworkRequestPolicy::applyCompatibilityPolicy(request);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    nam->get(request);
}

/**
 * @brief 更新拉取节点列表所用的代理
 * @param proxy_ 新的网络代理
 * @note 代理设置变更后调用，让后续的节点列表拉取走新代理
 */
void BootstrapNodeUpdater::setProxy(const QNetworkProxy& proxy_)
{
    proxy = proxy_;
    if (nam) nam->setProxy(proxy);
}

/**
 * @brief Loads the list of built in bootstrap nodes
 * @return List of bootstrap nodes on success, empty list on error
 */
QList<DhtServer> BootstrapNodeUpdater::loadDefaultBootstrapNodes()
{
    return loadNodesFile(builtinNodesFile);
}

void BootstrapNodeUpdater::onRequestComplete(QNetworkReply* reply)
{
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "拉取 bootstrap 节点列表失败:" << reply->error() << reply->errorString();
        if (nam) nam->clearAccessCache();
        emit availableBootstrapNodes({});
        return;
    }

    // parse the reply JSON
    const QJsonDocument jsonDocument = QJsonDocument::fromJson(reply->readAll());
    if (jsonDocument.isNull()) {
        qWarning() << "bootstrap 节点列表 JSON 解析失败";
        emit availableBootstrapNodes({});
        return;
    }

    const QList<DhtServer> result = jsonToNodeList(jsonDocument);

    emit availableBootstrapNodes(result);
}
