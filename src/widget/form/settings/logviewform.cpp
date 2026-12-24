#include "logviewform.h"

#include "ui_logviewsettings.h"

#include "src/widget/style.h"
#include "src/widget/translator.h"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QTextStream>

LogViewForm::LogViewForm(Style& style_)
    : GenericForm(QPixmap(":/img/settings/general.png"), style_)
    , bodyUI(std::make_unique<Ui::LogViewSettings>())
{
    bodyUI->setupUi(this);
    bodyUI->changelogBrowser->setOpenExternalLinks(true);

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);
}

LogViewForm::~LogViewForm()
{
    Translator::unregister(this);
}

void LogViewForm::retranslateUi()
{
    bodyUI->retranslateUi(this);

    QFile file(":/changelog.md");
    QString md;
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        md = QString::fromUtf8(file.readAll());
        md.replace(QRegularExpression("(?=^## )", QRegularExpression::MultilineOption),
                   "<hr>\n");
        md.replace(QRegularExpression("^### (.+)$", QRegularExpression::MultilineOption),
                   "<h3>\\1</h3>");
        md.replace(QRegularExpression("^## (.+)$", QRegularExpression::MultilineOption),
                   "<h2>\\1</h2>");
        md.replace(QRegularExpression("^# (.+)$", QRegularExpression::MultilineOption),
                   "<h1>\\1</h1>");
        md.replace(QRegularExpression("(^- .+(?:\n(?![-##]).*)*)", QRegularExpression::MultilineOption),
                   "<ul style='padding-left:20px'>\n\\1\n</ul>");
        md.replace(QRegularExpression("^- (.+)$", QRegularExpression::MultilineOption),
                   "<li>\\1</li>");
        md.replace(QRegularExpression("\\*\\*(.+?)\\*\\*"), "<b>\\1</b>");
        md.replace(QRegularExpression("\\(https?://[^)]+\\)"), "");
    }

    QString html;
    QTextStream out(&html);
    out << "<html><body style='font-size:10pt; padding:8px 48px; line-height:1.0'>";
    out << "<style>body{text-align:left}h2{margin:6px 0 2px 0}h3{margin:4px 0 2px 0}li{margin:0;padding:0}ul{margin:0;padding-left:20px}*{margin:0;padding:0}</style>";
    out << md.replace("\n", "");
    out << "</body></html>";

    bodyUI->changelogBrowser->setHtml(html);
}
