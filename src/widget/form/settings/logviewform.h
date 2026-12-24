#pragma once

#include "genericsettings.h"

#include <memory>

class Style;

namespace Ui {
class LogViewSettings;
}

class LogViewForm : public GenericForm
{
    Q_OBJECT
public:
    LogViewForm(Style& style);
    ~LogViewForm() override;
    QString getFormName() final
    {
        return tr("日志");
    }

private:
    void retranslateUi();

private:
    std::unique_ptr<Ui::LogViewSettings> bodyUI;
};
