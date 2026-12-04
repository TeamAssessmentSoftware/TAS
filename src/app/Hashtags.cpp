#include "Hashtags.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "MapRadial.h"
#include "Theme.h"
#include "sa/datapkg/DataPackage.h"

namespace sa::app::hashtags {
namespace {

constexpr const char* kKey = "hashtags/sticky";

std::vector<std::string> toStd(const QStringList& list) {
    std::vector<std::string> out;
    for (const QString& s : list) {
        out.push_back(s.toStdString());
    }
    return out;
}

}  // namespace

QStringList sticky() { return QSettings().value(QLatin1String(kKey)).toStringList(); }

void setSticky(const QStringList& tags) {
    QStringList clean;
    for (const QString& t : tags) {
        const QString tag = QString::fromStdString(datapkg::normaliseTag(t.toStdString()));
        if (!tag.isEmpty() && !clean.contains(tag, Qt::CaseInsensitive)) {
            clean << tag;
        }
    }
    if (clean.isEmpty()) {
        QSettings().remove(QLatin1String(kKey));
    } else {
        QSettings().setValue(QLatin1String(kKey), clean);
    }
}

QString withSticky(const QString& remarks) {
    const QStringList tags = sticky();
    if (tags.isEmpty()) {
        return remarks;
    }
    return QString::fromStdString(datapkg::withTags(remarks.toStdString(), toStd(tags)));
}

QStringList parse(const QString& text) {
    QStringList out;
    for (const std::string& t : datapkg::hashtags(text.toStdString())) {
        out << QString::fromStdString(t);
    }
    return out;
}

QStringList fromList(const QString& commaSeparated) {
    QStringList out;
    for (const QString& part : commaSeparated.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString tag = QString::fromStdString(datapkg::normaliseTag(part.trimmed().toStdString()));
        if (!tag.isEmpty() && !out.contains(tag, Qt::CaseInsensitive)) {
            out << tag;
        }
    }
    return out;
}

void editSticky(QWidget* window) {
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, QStringLiteral("StickyTags"), body);
    QStringList tags = sticky();
    auto* entryRow = new QHBoxLayout;
    entryRow->setSpacing(4);
    auto* entry = new QLineEdit;
    entry->setToolTip(QStringLiteral("A hashtag added to the remarks of everything you place on the map"));
    auto* add = new QToolButton;
    add->setProperty("role", "rowAction");
    add->setIcon(icons::icon(QStringLiteral("add")));
    add->setIconSize(QSize(20, 20));
    add->setToolTip(QStringLiteral("Add the hashtag"));
    entryRow->addWidget(entry, 1);
    entryRow->addWidget(add);
    body->addSpacing(8);
    body->addLayout(entryRow);
    auto* list = new QVBoxLayout;
    list->setSpacing(0);
    body->addSpacing(6);
    body->addLayout(list);
    std::function<void()> rebuild;
    rebuild = [&] {
        while (QLayoutItem* item = list->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        for (const QString& tag : tags) {
            auto* row = new QWidget;
            row->setObjectName(QStringLiteral("StickyTagRow"));
            row->setStyleSheet(QStringLiteral("#StickyTagRow { border-bottom: 1px solid #3F3F46; }"));
            auto* line = new QHBoxLayout(row);
            line->setContentsMargins(0, 2, 0, 2);
            auto* label = new QLabel(tag);
            label->setObjectName(QStringLiteral("MapDialogText"));
            label->setFont(theme::ui(13));
            auto* remove = new QToolButton;
            remove->setProperty("role", "rowAction");
            remove->setIcon(icons::icon(QStringLiteral("delete"), theme::kText, theme::kText, theme::kText));
            remove->setIconSize(QSize(20, 20));
            remove->setToolTip(QStringLiteral("Stop adding %1").arg(tag));
            QObject::connect(remove, &QToolButton::clicked, dialog, [&, tag] {
                tags.removeAll(tag);
                QMetaObject::invokeMethod(dialog, [&] { rebuild(); dialog->adjustSize(); }, Qt::QueuedConnection);
            });
            line->addWidget(label, 1);
            line->addWidget(remove);
            list->addWidget(row);
        }
    };
    const auto addTag = [&] {
        const QString tag = QString::fromStdString(datapkg::normaliseTag(entry->text().trimmed().toStdString()));
        entry->clear();
        if (tag.isEmpty() || tags.contains(tag, Qt::CaseInsensitive)) {
            return;
        }
        tags << tag;
        rebuild();
        dialog->adjustSize();
    };
    QObject::connect(add, &QToolButton::clicked, dialog, addTag);
    QObject::connect(entry, &QLineEdit::returnPressed, dialog, addTag);
    rebuild();
    body->addSpacing(28);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* ok = new QPushButton(QStringLiteral("OK"));
    ok->setObjectName(QStringLiteral("MapDialogButton"));
    ok->setFixedSize(196, 30);
    ok->setAutoDefault(false);
    QObject::connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    buttons->addWidget(ok);
    body->addLayout(buttons);
    dialog->setFixedWidth(448);
    entry->setFocus();
    if (runCentred(window, dialog) == QDialog::Accepted && !entry->text().trimmed().isEmpty()) {
        addTag();
    }
    setSticky(tags);
    dialog->deleteLater();
}

}  // namespace sa::app::hashtags
