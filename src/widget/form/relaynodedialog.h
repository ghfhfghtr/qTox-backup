#pragma once

#include <QColor>
#include <QJsonArray>
#include <QString>
#include <QMap>
#include <QVector>
#include <QWidget>

#include <QPixmap>

class QEvent;
class QLabel;
class QPushButton;
class QIcon;

class QTreeWidget;
class QTreeWidgetItem;
class ContentLayout;
class Settings;
class Style;

struct RelayNodeInfo
{
    QString ipv4;
    QString ipv6;
    int port = 0;
    QVector<int> tcpPorts;
    QString publicKey;
    QString maintainer;
    QString location;
    bool statusUdp = false;
    bool statusTcp = false;
    QString version;
    QString motd;
};

class RelayNodeDialog : public QWidget
{
    Q_OBJECT
public:
    explicit RelayNodeDialog(const QJsonArray& nodes, Style& style_, Settings& settings_,
                             QWidget* parent = nullptr);

    bool isShown() const;
    void show(ContentLayout* contentLayout);

signals:
    void backRequested();

private:
    void buildUI(const QJsonArray& nodes);
    void populateTree(const QJsonArray& nodes);
    void reloadTheme();
    QPixmap renderBackIcon(const QColor& chip, const QColor& arrow) const;
    bool eventFilter(QObject* watched, QEvent* event) override;
    QTreeWidgetItem* createCountryGroup(const QString& countryCode, int totalNodes, int tcpNodes, bool expanded);
    QTreeWidgetItem* createNodeItem(const RelayNodeInfo& node);
    static RelayNodeInfo parseNode(const QJsonValue& val);
    static QString countryName(const QString& code);
    int statusIconIndex(const RelayNodeInfo& node) const;

    QTreeWidget* treeWidget;
    QLabel* headerLabel;
    QPushButton* backButton;
    QIcon backIcon;
    QIcon backIconHover;
    QVector<QPair<QString, QVector<RelayNodeInfo>>> sortedGroups;
    Style& style;
    Settings& settings;
};
