#pragma once

#include <QAction>
#include <QDateTime>
#include <QKeySequence>
#include <QString>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {

inline QAction* makeAction(QObject* parent, const QString& text, const char* icon, const QString& name, const QString& tip,
                    const QString& shortcut = QString()) {
    auto* a = new QAction(text, parent);
    if (!shortcut.isEmpty()) {
        a->setShortcut(QKeySequence(shortcut));
    }
    a->setIcon(icons::icon(QString::fromLatin1(icon), theme::kText, theme::kText, theme::kAccent));
    a->setIconText(name);
    const QString keys = a->shortcut().toString(QKeySequence::NativeText);
    a->setToolTip(keys.isEmpty() ? tip : QStringLiteral("%1  ·  %2").arg(tip, keys));
    return a;
}

inline QString nowIso() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }

}
