#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

#include <quickjs.h>

#include <functional>
#include <map>
#include <vector>

#include "Icons.h"
#include "PanelKit.h"
#include "PluginRuntime.h"
#include "sa/plugin/Manifest.h"

namespace sa::app {

namespace pluginjs {

inline QString qstr(JSContext* c, JSValueConst v) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        return {};
    }
    std::size_t len = 0;
    const char* s = JS_ToCStringLen(c, &len, v);
    if (s == nullptr) {
        JS_FreeValue(c, JS_GetException(c));
        return {};
    }
    QString out = QString::fromUtf8(s, static_cast<qsizetype>(len));
    JS_FreeCString(c, s);
    return out;
}

inline JSValue jstr(JSContext* c, const QByteArray& utf8) {
    return JS_NewStringLen(c, utf8.constData(), static_cast<std::size_t>(utf8.size()));
}

inline QString describeError(JSContext* c, JSValueConst e) {
    QString text = qstr(c, e);
    if (JS_IsObject(e)) {
        JSValue stack = JS_GetPropertyStr(c, e, "stack");
        const QString s = qstr(c, stack).trimmed();
        JS_FreeValue(c, stack);
        if (!s.isEmpty()) {
            text += QLatin1Char('\n') + s;
        }
    }
    return text;
}

inline QByteArray jsonText(const QJsonValue& v) {
    QJsonArray wrap;
    wrap.append(v);
    const QByteArray a = QJsonDocument(wrap).toJson(QJsonDocument::Compact);
    return a.mid(1, a.size() - 2);
}

inline QJsonValue parseJson(const QByteArray& json) {
    const QJsonDocument doc = QJsonDocument::fromJson("[" + (json.isEmpty() ? QByteArrayLiteral("null") : json) + "]");
    return doc.array().isEmpty() ? QJsonValue() : doc.array().at(0);
}

inline QIcon pluginIcon(const QString& dir, const QString& name) {
    if (name.isEmpty()) {
        return icons::icon(QStringLiteral("extension"));
    }
    if (name.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive) || name.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) {
        return plugin::safeRelativePath(name.toStdString()) ? QIcon(QDir(dir).filePath(name)) : icons::icon(QStringLiteral("extension"));
    }
    if (!QFile::exists(QStringLiteral(":/icons/%1.svg").arg(name))) {
        return icons::icon(QStringLiteral("extension"));
    }
    return icons::icon(name);
}

inline int fnId(const QJsonValue& v) {
    return v.isObject() ? v.toObject().value(QStringLiteral("$fn")).toInt() : v.toInt();
}

}

class PluginPane : public QObject {
public:
    PluginPane(QObject* owner, QWidget* host, QString title, QString icon)
        : QObject(owner), host_(host), title_(std::move(title)), icon_(std::move(icon)) {
        column_ = new QVBoxLayout(host);
        column_->setContentsMargins(0, 0, 0, 14);
        column_->setSpacing(6);
        column_->addStretch(1);
    }

    QWidget* hostWidget() const { return host_; }
    const QString& title() const { return title_; }
    const QString& icon() const { return icon_; }
    void setTitle(const QString& t) { title_ = t; }

    QWidget* row(const QString& caption, QWidget* field) {
        auto* r = new QWidget;
        auto* line = new QHBoxLayout(r);
        line->setContentsMargins(14, 0, 14, 0);
        line->setSpacing(12);
        if (!caption.isEmpty()) {
            QLabel* c = kit::caption(caption);
            c->setMinimumWidth(90);
            line->addWidget(c);
        }
        if (field != nullptr) {
            line->addWidget(field, 1);
        }
        return r;
    }

    void put(const QString& id, QWidget* w, QWidget* field) {
        if (host_.isNull()) {
            delete w;
            return;
        }
        column_->insertWidget(column_->count() - 1, w);
        if (!id.isEmpty()) {
            const auto old = rows_.find(id);
            if (old != rows_.end() && !old->second.isNull()) {
                old->second->deleteLater();
            }
            rows_[id] = w;
            if (field != nullptr) {
                widgets_[id] = field;
            }
        }
    }

    QWidget* widget(const QString& id) const {
        const auto it = widgets_.find(id);
        return it == widgets_.end() ? nullptr : it->second.data();
    }

    QWidget* rowOf(const QString& id) const {
        const auto it = rows_.find(id);
        return it == rows_.end() ? nullptr : it->second.data();
    }

    void clear() {
        rows_.clear();
        widgets_.clear();
        if (host_.isNull()) {
            return;
        }
        while (column_->count() > 1) {
            QLayoutItem* item = column_->takeAt(0);
            if (item->widget() != nullptr) {
                item->widget()->deleteLater();
            }
            delete item;
        }
    }

    static void fillList(QListWidget* list, const QJsonValue& items) {
        list->clear();
        const QJsonArray a = items.toArray();
        for (int i = 0; i < a.size(); ++i) {
            const QJsonValue item = a.at(i);
            auto* row = new QListWidgetItem;
            if (item.isObject()) {
                const QJsonObject o = item.toObject();
                const QString label = o.value(QStringLiteral("label")).toString();
                const QString detail = o.value(QStringLiteral("detail")).toString();
                row->setText(detail.isEmpty() ? label : QStringLiteral("%1\n%2").arg(label, detail));
                row->setData(Qt::UserRole, pluginjs::jsonText(o.contains(QStringLiteral("value")) ? o.value(QStringLiteral("value")) : QJsonValue(i)));
            } else {
                row->setText(item.isString() ? item.toString() : QString::fromUtf8(pluginjs::jsonText(item)));
                row->setData(Qt::UserRole, pluginjs::jsonText(item));
            }
            list->addItem(row);
        }
    }

private:
    QPointer<QWidget> host_;
    QVBoxLayout* column_ = nullptr;
    QString title_;
    QString icon_;
    std::map<QString, QPointer<QWidget>> widgets_;
    std::map<QString, QPointer<QWidget>> rows_;
};

struct PluginRuntime::Js {
    static void call(PluginRuntime& self, const char* name, std::vector<JSValue> argv, const QString& what);
    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    JSValue module = JS_UNDEFINED;
    JSValue api = JS_UNDEFINED;
};

}
