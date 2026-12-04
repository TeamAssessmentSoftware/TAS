#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QSettings>
#include <QSysInfo>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWebSocket>

#include <cmath>

#include "PluginJs.h"
#include "Product.h"
#include "sa/cot/Cot.h"
#include "sa/plugin/Items.h"

namespace sa::app {

using namespace pluginjs;

namespace {

QString str(const QJsonObject& a, const char* key, const QString& fallback = QString()) {
    const QJsonValue v = a.value(QLatin1String(key));
    if (v.isString()) {
        return v.toString();
    }
    if (v.isDouble()) {
        return QString::number(v.toDouble());
    }
    return fallback;
}

double num(const QJsonObject& a, const char* key, double fallback) {
    const QJsonValue v = a.value(QLatin1String(key));
    return v.isDouble() ? v.toDouble() : fallback;
}

bool flag(const QJsonObject& a, const char* key, bool fallback) {
    const QJsonValue v = a.value(QLatin1String(key));
    return v.isBool() ? v.toBool() : fallback;
}

int fnOf(const QJsonObject& a, const char* key) { return fnId(a.value(QLatin1String(key))); }

nlohmann::json toNl(const QJsonValue& v) { return nlohmann::json::parse(jsonText(v).toStdString(), nullptr, false); }

QJsonValue fromNl(const nlohmann::json& j) { return parseJson(QByteArray::fromStdString(j.dump())); }

QString platformName() {
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

std::optional<std::pair<double, double>> latLonOf(const QJsonValue& v) {
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() >= 2 && a.at(0).isDouble() && a.at(1).isDouble()) {
            return std::make_pair(a.at(0).toDouble(), a.at(1).toDouble());
        }
        return std::nullopt;
    }
    const QJsonObject o = v.toObject();
    if (o.value(QStringLiteral("lat")).isDouble() && o.value(QStringLiteral("lon")).isDouble()) {
        return std::make_pair(o.value(QStringLiteral("lat")).toDouble(), o.value(QStringLiteral("lon")).toDouble());
    }
    return std::nullopt;
}

void collectShapes(const QJsonValue& node, const QJsonObject& props, std::vector<LiveShape>& points, std::vector<LiveShape>& lines,
                   std::vector<LiveShape>& areas) {
    const QJsonObject o = node.toObject();
    const QString type = o.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("FeatureCollection")) {
        for (const QJsonValue& f : o.value(QStringLiteral("features")).toArray()) {
            collectShapes(f, {}, points, lines, areas);
        }
        return;
    }
    if (type == QLatin1String("Feature")) {
        collectShapes(o.value(QStringLiteral("geometry")), o.value(QStringLiteral("properties")).toObject(), points, lines, areas);
        return;
    }
    if (type == QLatin1String("GeometryCollection")) {
        for (const QJsonValue& g : o.value(QStringLiteral("geometries")).toArray()) {
            collectShapes(g, props, points, lines, areas);
        }
        return;
    }
    LiveShape base;
    base.name = props.value(QStringLiteral("name")).toString(props.value(QStringLiteral("title")).toString());
    base.description = props.value(QStringLiteral("description")).toString();
    base.colour = props.value(QStringLiteral("colour")).toString(
        props.value(QStringLiteral("color")).toString(props.value(QStringLiteral("stroke")).toString()));
    const QJsonArray c = o.value(QStringLiteral("coordinates")).toArray();
    const auto position = [](const QJsonValue& p) -> std::optional<std::pair<double, double>> {
        const QJsonArray a = p.toArray();
        if (a.size() >= 2 && a.at(0).isDouble() && a.at(1).isDouble()) {
            return std::make_pair(a.at(0).toDouble(), a.at(1).toDouble());
        }
        return std::nullopt;
    };
    const auto ring = [&](const QJsonValue& r) {
        std::vector<std::pair<double, double>> out;
        for (const QJsonValue& p : r.toArray()) {
            if (const auto lonLat = position(p)) {
                out.push_back(*lonLat);
            }
        }
        return out;
    };
    if (type == QLatin1String("Point")) {
        if (const auto p = position(QJsonValue(c))) {
            LiveShape s = base;
            s.parts.push_back({*p});
            points.push_back(std::move(s));
        }
    } else if (type == QLatin1String("MultiPoint")) {
        for (const QJsonValue& p : c) {
            if (const auto lonLat = position(p)) {
                LiveShape s = base;
                s.parts.push_back({*lonLat});
                points.push_back(std::move(s));
            }
        }
    } else if (type == QLatin1String("LineString")) {
        LiveShape s = base;
        s.parts.push_back(ring(QJsonValue(c)));
        lines.push_back(std::move(s));
    } else if (type == QLatin1String("MultiLineString")) {
        LiveShape s = base;
        for (const QJsonValue& part : c) {
            s.parts.push_back(ring(part));
        }
        lines.push_back(std::move(s));
    } else if (type == QLatin1String("Polygon")) {
        LiveShape s = base;
        for (const QJsonValue& r : c) {
            s.parts.push_back(ring(r));
        }
        areas.push_back(std::move(s));
    } else if (type == QLatin1String("MultiPolygon")) {
        for (const QJsonValue& poly : c) {
            LiveShape s = base;
            for (const QJsonValue& r : poly.toArray()) {
                s.parts.push_back(ring(r));
            }
            areas.push_back(std::move(s));
        }
    }
}

}

void PluginRuntime::installOps() {
    ops_.clear();
    const auto settleLater = [this](int promise, bool ok, QJsonValue value) {
        QPointer<PluginRuntime> self(this);
        QTimer::singleShot(0, this, [self, promise, ok, value] {
            if (!self.isNull() && self->running()) {
                self->settle(promise, ok, value);
            }
        });
    };
    const auto require = [this](plugin::Permission p, const char* what, QString* error) {
        if (allows(p)) {
            return true;
        }
        *error = QStringLiteral("%1 needs the \"%2\" permission in plugin.json")
                     .arg(QString::fromLatin1(what), QString::fromStdString(plugin::permissionName(p)));
        addLog(QStringLiteral("error"), *error);
        return false;
    };
    const auto def = [this](const char* name, Op op) { ops_[QString::fromLatin1(name)] = std::move(op); };

    def("log", [this](const QJsonObject& a, QString*) {
        addLog(str(a, "level", QStringLiteral("info")), str(a, "text"));
        return QJsonValue();
    });
    def("plugin.info", [this](const QJsonObject&, QString*) {
        QJsonObject info;
        info.insert(QStringLiteral("id"), QString::fromStdString(manifest_.id));
        info.insert(QStringLiteral("name"), QString::fromStdString(manifest_.name));
        info.insert(QStringLiteral("version"), QString::fromStdString(manifest_.version));
        info.insert(QStringLiteral("dir"), dir_);
        info.insert(QStringLiteral("dataDir"), dataDir_);
        info.insert(QStringLiteral("apiLevel"), plugin::kApiLevel);
        info.insert(QStringLiteral("app"), QStringLiteral(SA_PRODUCT_SHORT));
        info.insert(QStringLiteral("platform"), platformName());
#ifdef SA_VERSION
        info.insert(QStringLiteral("appVersion"), QStringLiteral(SA_VERSION));
#endif
        QJsonArray perms;
        for (const plugin::Permission p : manifest_.permissions) {
            perms.append(QString::fromStdString(plugin::permissionName(p)));
        }
        info.insert(QStringLiteral("permissions"), perms);
        return QJsonValue(info);
    });

    def("timer.start", [this](const QJsonObject& a, QString*) {
        const int fn = fnOf(a, "fn");
        const bool repeat = flag(a, "repeat", false);
        const int id = ++nextId_;
        auto* t = new QTimer(this);
        t->setSingleShot(!repeat);
        t->setInterval(std::max(repeat ? 10 : 0, static_cast<int>(num(a, "ms", 0))));
        t->setProperty("fn", fn);
        timers_[id] = t;
        connect(t, &QTimer::timeout, this, [this, id, fn, repeat] {
            if (!repeat) {
                const auto it = timers_.find(id);
                if (it != timers_.end()) {
                    it->second->deleteLater();
                    timers_.erase(it);
                }
            }
            dispatch(fn, {}, repeat ? QStringLiteral("setInterval") : QStringLiteral("setTimeout"));
            if (!repeat) {
                release(fn);
            }
        });
        t->start();
        return QJsonValue(id);
    });
    def("timer.stop", [this](const QJsonObject& a, QString*) {
        const auto it = timers_.find(static_cast<int>(num(a, "id", 0)));
        if (it != timers_.end()) {
            const int fn = it->second->property("fn").toInt();
            it->second->stop();
            it->second->deleteLater();
            timers_.erase(it);
            release(fn);
        }
        return QJsonValue();
    });

    def("ui.button", [this](const QJsonObject& a, QString* error) {
        QWidget* group = ribbonGroup();
        if (group == nullptr || !host_->addRibbonAction) {
            *error = QStringLiteral("this app has no place for plugin buttons");
            return QJsonValue();
        }
        QString label = str(a, "label");
        if (label.isEmpty()) {
            label = QString::fromStdString(manifest_.name);
        }
        auto* action = new QAction(label, group);
        action->setIconText(label);
        action->setIcon(pluginIcon(dir_, str(a, "icon")));
        const QString tip = str(a, "tooltip");
        action->setToolTip(tip.isEmpty() ? label : tip);
        const int fn = fnOf(a, "fn");
        connect(action, &QAction::triggered, this, [this, fn] { dispatch(fn, {}, QStringLiteral("button onClick")); });
        host_->addRibbonAction(group, action);
        const int id = ++nextId_;
        buttons_[id] = action;
        return QJsonValue(id);
    });
    def("button.set", [this](const QJsonObject& a, QString*) {
        const auto it = buttons_.find(static_cast<int>(num(a, "id", 0)));
        if (it == buttons_.end() || it->second.isNull()) {
            return QJsonValue();
        }
        QAction* action = it->second;
        const QString prop = str(a, "prop");
        const QJsonValue v = a.value(QStringLiteral("value"));
        if (prop == QLatin1String("enabled")) {
            action->setEnabled(v.toBool());
        } else if (prop == QLatin1String("label")) {
            action->setText(v.toString());
            action->setIconText(v.toString());
        } else if (prop == QLatin1String("tooltip")) {
            action->setToolTip(v.toString());
        } else if (prop == QLatin1String("checked")) {
            action->setCheckable(true);
            action->setChecked(v.toBool());
        } else if (prop == QLatin1String("remove")) {
            action->deleteLater();
            buttons_.erase(it);
        }
        return QJsonValue();
    });

    def("ui.pane", [this](const QJsonObject& a, QString* error) {
        if (!host_->acquirePane) {
            *error = QStringLiteral("this app has no place for plugin panes");
            return QJsonValue();
        }
        QString title = str(a, "title");
        if (title.isEmpty()) {
            title = QString::fromStdString(manifest_.name);
        }
        const QString icon = str(a, "icon", QStringLiteral("extension"));
        QWidget* host = host_->acquirePane(title, icon);
        if (host == nullptr) {
            *error = QStringLiteral("no pane is free");
            return QJsonValue();
        }
        const int id = ++nextId_;
        panes_[id] = new PluginPane(this, host, title, icon);
        return QJsonValue(id);
    });
    const auto paneOf = [this](const QJsonObject& a) -> PluginPane* {
        const auto it = panes_.find(static_cast<int>(num(a, "pane", 0)));
        return it == panes_.end() ? nullptr : it->second;
    };
    def("pane.add", [this, paneOf](const QJsonObject& a, QString* error) {
        PluginPane* p = paneOf(a);
        if (p == nullptr) {
            *error = QStringLiteral("that pane has gone");
            return QJsonValue();
        }
        const QString kind = str(a, "kind");
        const QString id = str(a, "id");
        const QJsonObject o = a.value(QStringLiteral("options")).toObject();
        const auto ostr = [&](const char* key, const QString& fallback = QString()) { return str(o, key, fallback); };
        if (kind == QLatin1String("heading")) {
            p->put(QString(), kit::sectionHeading(ostr("text")), nullptr);
        } else if (kind == QLatin1String("hint")) {
            p->put(QString(), p->row(QString(), kit::hint(ostr("text"))), nullptr);
        } else if (kind == QLatin1String("separator")) {
            auto* line = new QFrame;
            line->setFrameShape(QFrame::HLine);
            p->put(QString(), p->row(QString(), line), nullptr);
        } else if (kind == QLatin1String("label")) {
            QLabel* v = kit::value(ostr("value"));
            p->put(id, p->row(ostr("caption"), v), v);
        } else if (kind == QLatin1String("text")) {
            const int change = fnOf(o, "onChange");
            const int submit = fnOf(o, "onSubmit");
            if (static_cast<int>(num(o, "lines", 1)) > 1) {
                auto* edit = new QPlainTextEdit;
                edit->setPlainText(ostr("value"));
                edit->setPlaceholderText(ostr("placeholder"));
                edit->setFixedHeight(static_cast<int>(num(o, "lines", 3)) * 20 + 12);
                connect(edit, &QPlainTextEdit::textChanged, this, [this, change, edit] {
                    dispatch(change, QJsonArray{edit->toPlainText()}, QStringLiteral("onChange"));
                });
                p->put(id, p->row(ostr("label"), edit), edit);
            } else {
                auto* edit = new QLineEdit;
                edit->setText(ostr("value"));
                edit->setPlaceholderText(ostr("placeholder"));
                connect(edit, &QLineEdit::textEdited, this, [this, change](const QString& t) {
                    dispatch(change, QJsonArray{t}, QStringLiteral("onChange"));
                });
                connect(edit, &QLineEdit::returnPressed, this, [this, submit, edit] {
                    dispatch(submit, QJsonArray{edit->text()}, QStringLiteral("onSubmit"));
                });
                p->put(id, p->row(ostr("label"), edit), edit);
            }
        } else if (kind == QLatin1String("number")) {
            auto* spin = new QDoubleSpinBox;
            spin->setDecimals(static_cast<int>(num(o, "decimals", 0)));
            spin->setRange(num(o, "min", -1e9), num(o, "max", 1e9));
            spin->setSingleStep(num(o, "step", 1));
            spin->setSuffix(ostr("suffix"));
            spin->setValue(num(o, "value", 0));
            spin->setKeyboardTracking(false);
            const int change = fnOf(o, "onChange");
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this, change](double v) {
                dispatch(change, QJsonArray{v}, QStringLiteral("onChange"));
            });
            p->put(id, p->row(ostr("label"), spin), spin);
        } else if (kind == QLatin1String("select")) {
            auto* box = new QComboBox;
            for (const QJsonValue& item : o.value(QStringLiteral("options")).toArray()) {
                if (item.isObject()) {
                    const QJsonObject io = item.toObject();
                    const QString value = io.value(QStringLiteral("value")).toVariant().toString();
                    box->addItem(io.contains(QStringLiteral("label")) ? io.value(QStringLiteral("label")).toString() : value, value);
                } else {
                    const QString v = item.toVariant().toString();
                    box->addItem(v, v);
                }
            }
            const int at = box->findData(ostr("value"));
            if (at >= 0) {
                box->setCurrentIndex(at);
            }
            const int change = fnOf(o, "onChange");
            connect(box, &QComboBox::currentIndexChanged, this, [this, change, box](int) {
                dispatch(change, QJsonArray{box->currentData().toString()}, QStringLiteral("onChange"));
            });
            p->put(id, p->row(ostr("label"), box), box);
        } else if (kind == QLatin1String("check")) {
            auto* box = new QCheckBox(ostr("label"));
            box->setChecked(flag(o, "value", false));
            box->setCursor(Qt::PointingHandCursor);
            const int change = fnOf(o, "onChange");
            connect(box, &QCheckBox::toggled, this, [this, change](bool on) { dispatch(change, QJsonArray{on}, QStringLiteral("onChange")); });
            p->put(id, p->row(QString(), box), box);
        } else if (kind == QLatin1String("button")) {
            auto* b = new QPushButton(ostr("label", id));
            b->setCursor(Qt::PointingHandCursor);
            if (!ostr("icon").isEmpty()) {
                b->setIcon(pluginIcon(dir_, ostr("icon")));
            }
            if (flag(o, "primary", false)) {
                b->setProperty("role", "primary");
            }
            const int click = fnOf(o, "onClick");
            connect(b, &QPushButton::clicked, this, [this, click] { dispatch(click, {}, QStringLiteral("onClick")); });
            p->put(id, p->row(QString(), b), b);
        } else if (kind == QLatin1String("list")) {
            auto* list = new QListWidget;
            list->setMinimumHeight(static_cast<int>(num(o, "height", 160)));
            list->setWordWrap(true);
            PluginPane::fillList(list, o.value(QStringLiteral("items")));
            const int selectFn = fnOf(o, "onSelect");
            connect(list, &QListWidget::itemClicked, this, [this, selectFn](QListWidgetItem* item) {
                dispatch(selectFn, QJsonArray{parseJson(item->data(Qt::UserRole).toByteArray())}, QStringLiteral("onSelect"));
            });
            p->put(id, p->row(QString(), list), list);
        } else if (kind == QLatin1String("image")) {
            auto* img = new QLabel;
            img->setProperty("pluginImage", true);
            img->setAlignment(Qt::AlignCenter);
            img->setMinimumHeight(static_cast<int>(num(o, "height", 0)));
            img->setText(ostr("placeholder"));
            p->put(id, p->row(ostr("label"), img), img);
        } else if (kind == QLatin1String("progress")) {
            auto* bar = new QProgressBar;
            bar->setRange(0, 1000);
            bar->setValue(static_cast<int>(std::lround(std::clamp(num(o, "value", 0), 0.0, 1.0) * 1000)));
            bar->setTextVisible(false);
            p->put(id, p->row(ostr("label"), bar), bar);
        } else {
            *error = QStringLiteral("unknown pane row %1").arg(kind);
        }
        return QJsonValue();
    });
    def("pane.set", [paneOf](const QJsonObject& a, QString*) {
        PluginPane* p = paneOf(a);
        QWidget* w = p != nullptr ? p->widget(str(a, "id")) : nullptr;
        if (w == nullptr) {
            return QJsonValue();
        }
        const QJsonValue v = a.value(QStringLiteral("value"));
        const QString shown = v.isString() ? v.toString() : (v.isDouble() ? QString::number(v.toDouble()) : QString::fromUtf8(jsonText(v)));
        if (auto* img = qobject_cast<QLabel*>(w); img != nullptr && img->property("pluginImage").toBool()) {
            const QString text = v.isString() ? v.toString() : QString();
            const qsizetype comma = text.startsWith(QLatin1String("data:")) ? text.indexOf(QLatin1Char(',')) : -1;
            QPixmap pixmap;
            if (comma > 0 && text.left(comma).endsWith(QLatin1String(";base64"))) {
                pixmap.loadFromData(QByteArray::fromBase64(text.mid(comma + 1).toLatin1()));
            }
            if (pixmap.isNull()) {
                img->setPixmap(QPixmap());
                img->setText(text.startsWith(QLatin1String("data:")) ? QString() : text);
            } else {
                const int width = std::max(240, img->width());
                img->setPixmap(pixmap.scaledToWidth(std::min(width, pixmap.width() * 2), Qt::SmoothTransformation));
            }
        } else if (auto* l = qobject_cast<QLabel*>(w)) {
            l->setText(shown);
        } else if (auto* e = qobject_cast<QLineEdit*>(w)) {
            e->setText(shown);
        } else if (auto* pe = qobject_cast<QPlainTextEdit*>(w)) {
            const QSignalBlocker block(pe);
            pe->setPlainText(shown);
        } else if (auto* s = qobject_cast<QDoubleSpinBox*>(w)) {
            const QSignalBlocker block(s);
            s->setValue(v.toDouble());
        } else if (auto* b = qobject_cast<QCheckBox*>(w)) {
            const QSignalBlocker block(b);
            b->setChecked(v.toBool());
        } else if (auto* box = qobject_cast<QComboBox*>(w)) {
            const QSignalBlocker block(box);
            const int at = box->findData(v.toVariant().toString());
            if (at >= 0) {
                box->setCurrentIndex(at);
            }
        } else if (auto* pb = qobject_cast<QPushButton*>(w)) {
            pb->setText(shown);
        } else if (auto* list = qobject_cast<QListWidget*>(w)) {
            PluginPane::fillList(list, v);
        } else if (auto* bar = qobject_cast<QProgressBar*>(w)) {
            bar->setValue(static_cast<int>(std::lround(std::clamp(v.toDouble(), 0.0, 1.0) * 1000)));
        }
        return QJsonValue();
    });
    def("pane.get", [paneOf](const QJsonObject& a, QString*) {
        PluginPane* p = paneOf(a);
        QWidget* w = p != nullptr ? p->widget(str(a, "id")) : nullptr;
        if (auto* l = qobject_cast<QLabel*>(w)) {
            return QJsonValue(l->text());
        }
        if (auto* e = qobject_cast<QLineEdit*>(w)) {
            return QJsonValue(e->text());
        }
        if (auto* pe = qobject_cast<QPlainTextEdit*>(w)) {
            return QJsonValue(pe->toPlainText());
        }
        if (auto* s = qobject_cast<QDoubleSpinBox*>(w)) {
            return QJsonValue(s->value());
        }
        if (auto* b = qobject_cast<QCheckBox*>(w)) {
            return QJsonValue(b->isChecked());
        }
        if (auto* box = qobject_cast<QComboBox*>(w)) {
            return QJsonValue(box->currentData().toString());
        }
        if (auto* list = qobject_cast<QListWidget*>(w)) {
            return list->currentItem() != nullptr ? parseJson(list->currentItem()->data(Qt::UserRole).toByteArray()) : QJsonValue();
        }
        if (auto* bar = qobject_cast<QProgressBar*>(w)) {
            return QJsonValue(bar->value() / 1000.0);
        }
        return QJsonValue();
    });
    def("pane.flag", [paneOf](const QJsonObject& a, QString*) {
        PluginPane* p = paneOf(a);
        if (p == nullptr) {
            return QJsonValue();
        }
        const QString id = str(a, "id");
        const bool on = flag(a, "on", true);
        if (str(a, "flag") == QLatin1String("enabled")) {
            if (QWidget* w = p->widget(id)) {
                w->setEnabled(on);
            }
        } else if (QWidget* r = p->rowOf(id)) {
            r->setVisible(on);
        }
        return QJsonValue();
    });
    def("pane.title", [this, paneOf](const QJsonObject& a, QString*) {
        if (PluginPane* p = paneOf(a)) {
            p->setTitle(str(a, "title"));
            if (p->hostWidget() != nullptr && host_->retitlePane) {
                host_->retitlePane(p->hostWidget(), p->title(), p->icon());
            }
        }
        return QJsonValue();
    });
    def("pane.clear", [paneOf](const QJsonObject& a, QString*) {
        if (PluginPane* p = paneOf(a)) {
            p->clear();
        }
        return QJsonValue();
    });
    def("pane.show", [this, paneOf](const QJsonObject& a, QString*) {
        PluginPane* p = paneOf(a);
        if (p != nullptr && p->hostWidget() != nullptr && host_->showPane) {
            if (host_->retitlePane) {
                host_->retitlePane(p->hostWidget(), p->title(), p->icon());
            }
            host_->showPane(p->hostWidget());
        }
        return QJsonValue();
    });

    def("ui.menu", [this](const QJsonObject& a, QString*) {
        const int handle = ++nextId_;
        PluginMenuEntry entry;
        entry.runtime = this;
        entry.handle = handle;
        entry.label = str(a, "label", QString::fromStdString(manifest_.name));
        entry.icon = pluginIcon(dir_, str(a, "icon"));
        menus_[handle] = entry;
        menuFns_[handle] = fnOf(a, "fn");
        emit menusChanged();
        return QJsonValue(handle);
    });
    def("ui.menu.off", [this](const QJsonObject& a, QString*) {
        const int handle = static_cast<int>(num(a, "id", 0));
        if (menus_.erase(handle) > 0) {
            release(menuFns_[handle]);
            menuFns_.erase(handle);
            emit menusChanged();
        }
        return QJsonValue();
    });
    def("ui.playVideo", [this, require](const QJsonObject& a, QString* error) {
        const QUrl u(str(a, "url"));
        const QString scheme = u.scheme().toLower();
        if (!u.isValid() || (scheme != QLatin1String("https") && scheme != QLatin1String("http") && scheme != QLatin1String("rtsp"))) {
            *error = QStringLiteral("ui.playVideo plays http, https and rtsp streams only");
            return QJsonValue(false);
        }
        QString why;
        if (!require(plugin::Permission::Network, "ui.playVideo", &why)) {
            *error = why;
            return QJsonValue(false);
        }
        if (!plugin::hostAllowed(manifest_, u.host().toStdString())) {
            *error = QStringLiteral("ui.playVideo: %1 is not in the plugin's \"hosts\" list").arg(u.host());
            return QJsonValue(false);
        }
        if (!host_->playVideo) {
            *error = QStringLiteral("this app has no video player");
            return QJsonValue(false);
        }
        return QJsonValue(host_->playVideo(u.toString(), str(a, "title")));
    });
    def("ui.openUrl", [](const QJsonObject& a, QString* error) {
        const QUrl u(str(a, "url"));
        if (!u.isValid() || (u.scheme() != QLatin1String("https") && u.scheme() != QLatin1String("http"))) {
            *error = QStringLiteral("ui.openUrl opens http and https addresses only");
            return QJsonValue(false);
        }
        return QJsonValue(QDesktopServices::openUrl(u));
    });
    def("ui.notify", [this](const QJsonObject& a, QString*) {
        if (host_->notify) {
            host_->notify(QStringLiteral("%1: %2").arg(QString::fromStdString(manifest_.name), str(a, "text")));
        }
        return QJsonValue();
    });
    def("ui.alert", [this](const QJsonObject& a, QString*) {
        if (host_->alert) {
            const QString title = str(a, "title");
            host_->alert(title.isEmpty() ? QString::fromStdString(manifest_.name) : title, str(a, "text"));
        }
        return QJsonValue();
    });
    def("ui.confirm", [this](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        const QString title = str(a, "title");
        const QString body = str(a, "text");
        QPointer<PluginRuntime> self(this);
        QTimer::singleShot(0, this, [self, promise, title, body] {
            if (self.isNull() || !self->running()) {
                return;
            }
            const bool yes = self->host_->confirm ? self->host_->confirm(title, body) : false;
            if (!self.isNull() && self->running()) {
                self->settle(promise, true, yes);
            }
        });
        return QJsonValue();
    });
    def("ui.prompt", [this](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        const QString title = str(a, "title");
        const QString body = str(a, "text");
        const QString memo = QStringLiteral("pluginPrompts/%1/%2").arg(QString::fromStdString(manifest_.id), QString::fromLatin1(QCryptographicHash::hash((title + QLatin1Char('\n') + body).toUtf8(), QCryptographicHash::Sha1).toHex()));
        QString value = str(a, "value");
        if (value.isEmpty()) {
            value = QSettings().value(memo).toString();
        }
        QPointer<PluginRuntime> self(this);
        QTimer::singleShot(0, this, [self, promise, title, body, value, memo] {
            if (self.isNull() || !self->running()) {
                return;
            }
            const auto answer = self->host_->prompt ? self->host_->prompt(title, body, value) : std::nullopt;
            if (answer && !answer->trimmed().isEmpty()) {
                QSettings().setValue(memo, *answer);
            }
            if (!self.isNull() && self->running()) {
                self->settle(promise, true, answer ? QJsonValue(*answer) : QJsonValue());
            }
        });
        return QJsonValue();
    });

    def("map.points", [this](const QJsonObject& a, QString*) {
        if (!host_->showPoints) {
            return QJsonValue();
        }
        std::vector<LivePoint> out;
        for (const QJsonValue& v : a.value(QStringLiteral("points")).toArray()) {
            const QJsonObject o = v.toObject();
            LivePoint lp;
            lp.lat = o.value(QStringLiteral("lat")).toDouble();
            lp.lon = o.value(QStringLiteral("lon")).toDouble();
            lp.name = o.value(QStringLiteral("name")).toString();
            lp.description = o.value(QStringLiteral("description")).toString();
            lp.colour = o.value(QStringLiteral("colour")).toString(o.value(QStringLiteral("color")).toString(QStringLiteral("#ef4444")));
            lp.icon = o.value(QStringLiteral("icon")).toString();
            if (o.value(QStringLiteral("course")).isDouble()) {
                lp.course = o.value(QStringLiteral("course")).toDouble();
            }
            out.push_back(lp);
        }
        const QString name = layerName(str(a, "layer"));
        layers_.insert(name);
        host_->showPoints(name, out);
        return QJsonValue();
    });
    def("map.lines", [this](const QJsonObject& a, QString*) {
        if (!host_->showLines) {
            return QJsonValue();
        }
        std::vector<LiveLine> out;
        for (const QJsonValue& v : a.value(QStringLiteral("lines")).toArray()) {
            const QJsonObject o = v.toObject();
            LiveLine line;
            line.name = o.value(QStringLiteral("name")).toString();
            std::vector<std::pair<double, double>> part;
            for (const QJsonValue& pt : o.value(QStringLiteral("points")).toArray()) {
                if (const auto at = latLonOf(pt)) {
                    part.emplace_back(at->second, at->first);
                }
            }
            if (part.size() >= 2) {
                line.parts.push_back(std::move(part));
                out.push_back(std::move(line));
            }
        }
        const QJsonObject style = a.value(QStringLiteral("style")).toObject();
        QColor colour(style.value(QStringLiteral("colour")).toString(style.value(QStringLiteral("color")).toString(QStringLiteral("#f97316"))));
        if (!colour.isValid()) {
            colour = QColor(0xF9, 0x73, 0x16);
        }
        const QString name = layerName(str(a, "layer")) + QStringLiteral(" lines");
        layers_.insert(name);
        host_->showLines(name, out, colour, style.value(QStringLiteral("width")).toDouble(2.0));
        return QJsonValue();
    });
    def("map.geojson", [this](const QJsonObject& a, QString* error) {
        if (!host_->showShapes) {
            *error = QStringLiteral("this app cannot draw GeoJSON layers");
            return QJsonValue();
        }
        std::vector<LiveShape> points;
        std::vector<LiveShape> lines;
        std::vector<LiveShape> areas;
        collectShapes(a.value(QStringLiteral("data")), {}, points, lines, areas);
        const QJsonObject s = a.value(QStringLiteral("style")).toObject();
        LiveShapeStyle style;
        style.colour = s.value(QStringLiteral("colour")).toString(s.value(QStringLiteral("color")).toString(style.colour));
        style.width = s.value(QStringLiteral("width")).toDouble(style.width);
        style.fillOpacity = s.value(QStringLiteral("fillOpacity")).toDouble(style.fillOpacity);
        style.size = s.value(QStringLiteral("radius")).isDouble() ? s.value(QStringLiteral("radius")).toDouble() * 2.0 : style.size;
        const QString base = layerName(str(a, "layer"));
        const auto show = [&](const QString& name, LiveShapeKind kind, const std::vector<LiveShape>& shapes) {
            if (shapes.empty()) {
                if (layers_.contains(name) && host_->removeLayer) {
                    host_->removeLayer(name);
                    layers_.remove(name);
                }
                return;
            }
            layers_.insert(name);
            host_->showShapes(name, kind, shapes, style);
        };
        show(base, LiveShapeKind::Point, points);
        show(base + QStringLiteral(" lines"), LiveShapeKind::Line, lines);
        show(base + QStringLiteral(" areas"), LiveShapeKind::Area, areas);
        return QJsonValue(static_cast<int>(points.size() + lines.size() + areas.size()));
    });
    def("map.tiles", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Network, "map.tiles", error)) {
            return QJsonValue();
        }
        const QString url = str(a, "url");
        const QUrl u(url);
        if (!u.isValid() || (u.scheme() != QLatin1String("https") && u.scheme() != QLatin1String("http")) ||
            !url.contains(QLatin1String("{z}")) || !url.contains(QLatin1String("{x}")) || !url.contains(QLatin1String("{y}"))) {
            *error = QStringLiteral("map.tiles needs an http(s) URL template with {z}, {x} and {y}");
            return QJsonValue();
        }
        if (!plugin::hostAllowed(manifest_, u.host().toStdString())) {
            *error = QStringLiteral("map.tiles: %1 is not in the plugin's \"hosts\" list").arg(u.host());
            return QJsonValue();
        }
        if (!host_->showTiles) {
            *error = QStringLiteral("this app cannot add tile layers");
            return QJsonValue();
        }
        const QString name = layerName(str(a, "layer")) + QStringLiteral(" tiles");
        layers_.insert(name);
        host_->showTiles(name, url, static_cast<int>(num(a, "maxZoom", num(a, "maxzoom", 19))), std::clamp(num(a, "opacity", 1.0), 0.0, 1.0));
        return QJsonValue();
    });
    def("map.clear", [this](const QJsonObject& a, QString*) {
        if (host_->removeLayer) {
            const QString base = layerName(str(a, "layer"));
            for (const QString& name : {base, base + QStringLiteral(" lines"), base + QStringLiteral(" areas"), base + QStringLiteral(" tiles")}) {
                if (layers_.remove(name)) {
                    host_->removeLayer(name);
                }
            }
        }
        return QJsonValue();
    });
    def("map.goto", [this](const QJsonObject& a, QString*) {
        if (host_->goTo) {
            const QJsonValue z = a.value(QStringLiteral("zoom"));
            host_->goTo(num(a, "lat", 0), num(a, "lon", 0), z.isDouble() ? std::optional<double>(z.toDouble()) : std::nullopt);
        }
        return QJsonValue();
    });
    def("map.view", [this](const QJsonObject&, QString*) {
        const auto v = host_->view ? host_->view() : std::nullopt;
        return v ? QJsonValue(viewJson(*v)) : QJsonValue();
    });
    def("map.on", [this](const QJsonObject& a, QString* error) {
        const QString event = str(a, "event");
        if (event != QLatin1String("click") && event != QLatin1String("longpress") && event != QLatin1String("moveend")) {
            *error = QStringLiteral("map.on knows click, longpress and moveend, not %1").arg(event);
            return QJsonValue();
        }
        const int handle = ++nextId_;
        mapListeners_[handle] = {event, fnOf(a, "fn")};
        emit listenersChanged();
        return QJsonValue(handle);
    });
    def("map.off", [this](const QJsonObject& a, QString*) {
        const auto it = mapListeners_.find(static_cast<int>(num(a, "id", 0)));
        if (it != mapListeners_.end()) {
            release(it->second.second);
            mapListeners_.erase(it);
            emit listenersChanged();
        }
        return QJsonValue();
    });
    def("map.pick", [this, settleLater](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        if (!host_->pickPoint) {
            settleLater(promise, false, QStringLiteral("picking a point is not available"));
            return QJsonValue();
        }
        QString prompt = str(a, "prompt");
        if (prompt.isEmpty()) {
            prompt = QStringLiteral("Click the map");
        }
        QPointer<PluginRuntime> self(this);
        host_->pickPoint(prompt, [self, promise](double lat, double lon) {
            if (!self.isNull() && self->running()) {
                self->settle(promise, true, QJsonObject{{QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}});
            }
        });
        return QJsonValue();
    });
    def("map.elevation", [this, settleLater](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        std::vector<std::pair<double, double>> query;
        for (const QJsonValue& v : a.value(QStringLiteral("points")).toArray()) {
            if (const auto at = latLonOf(v)) {
                query.push_back(*at);
            }
        }
        if (!host_->elevations || query.empty()) {
            settleLater(promise, true, QJsonArray());
            return QJsonValue();
        }
        QPointer<PluginRuntime> self(this);
        host_->elevations(std::move(query), 10.0, [self, promise](std::vector<double> h) {
            if (self.isNull() || !self->running()) {
                return;
            }
            QJsonArray out;
            for (const double v : h) {
                out.append(std::isnan(v) ? QJsonValue() : QJsonValue(v));
            }
            self->settle(promise, true, out);
        });
        return QJsonValue();
    });
    def("map.addpoint", [this](const QJsonObject& a, QString*) {
        if (host_->addPoint) {
            host_->addPoint(num(a, "lat", 0), num(a, "lon", 0), str(a, "name"));
        }
        return QJsonValue();
    });
    def("map.addgeojson", [this](const QJsonObject& a, QString* error) {
        if (!host_->openData) {
            *error = QStringLiteral("this app cannot add GIS layers");
            return QJsonValue(false);
        }
        QString file = str(a, "name");
        file.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _.-]")), QStringLiteral("_"));
        if (file.isEmpty()) {
            file = QStringLiteral("layer");
        }
        QDir().mkpath(dataDir_ + QStringLiteral("/layers"));
        const QString path = QDir(dataDir_).filePath(QStringLiteral("layers/%1.geojson").arg(file));
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(jsonText(a.value(QStringLiteral("data")))) < 0 || !out.commit()) {
            *error = QStringLiteral("could not write %1").arg(path);
            return QJsonValue(false);
        }
        host_->openData(path);
        return QJsonValue(true);
    });
    def("map.metric", [this](const QJsonObject&, QString*) { return QJsonValue(!host_->metric || host_->metric()); });

    const auto findObject = [this](const QString& id) -> std::optional<nlohmann::json> {
        if (!host_->itemsList) {
            return std::nullopt;
        }
        for (const nlohmann::json& o : host_->itemsList()) {
            const nlohmann::json& v = o.contains("id") ? o["id"] : nlohmann::json();
            const std::string s = v.is_string() ? v.get<std::string>() : v.dump();
            if (QString::fromStdString(s) == id) {
                return std::optional<nlohmann::json>(std::in_place, o);
            }
        }
        return std::nullopt;
    };
    def("items.list", [this, require](const QJsonObject&, QString* error) {
        if (!require(plugin::Permission::Items, "items.list", error) || !host_->itemsList) {
            return QJsonValue(QJsonArray());
        }
        QJsonArray out;
        for (const nlohmann::json& o : host_->itemsList()) {
            out.append(fromNl(plugin::itemFromObject(o)));
        }
        return QJsonValue(out);
    });
    def("items.get", [require, findObject](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Items, "items.get", error)) {
            return QJsonValue();
        }
        const auto o = findObject(str(a, "id"));
        return o ? fromNl(plugin::itemFromObject(*o)) : QJsonValue();
    });
    def("items.add", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Items, "items.add", error)) {
            return QJsonValue();
        }
        if (!host_->itemApply) {
            *error = QStringLiteral("this app cannot add map items");
            return QJsonValue();
        }
        const std::string id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
        std::string why;
        const auto object = plugin::objectFromItem(toNl(a.value(QStringLiteral("item"))), nullptr, id, QDateTime::currentMSecsSinceEpoch(), &why);
        if (!object) {
            *error = QString::fromStdString(why);
            return QJsonValue();
        }
        if (!host_->itemApply(*object)) {
            *error = QStringLiteral("the map refused the item");
            return QJsonValue();
        }
        return QJsonValue(QString::fromStdString(id));
    });
    def("items.update", [this, require, findObject](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Items, "items.update", error)) {
            return QJsonValue(false);
        }
        const QString id = str(a, "id");
        const auto existing = findObject(id);
        if (!existing || !host_->itemApply) {
            *error = QStringLiteral("no map item %1").arg(id);
            return QJsonValue(false);
        }
        std::int64_t stamp = QDateTime::currentMSecsSinceEpoch();
        if (existing->contains("updatedAt") && (*existing)["updatedAt"].is_number()) {
            stamp = std::max<std::int64_t>(stamp, static_cast<std::int64_t>((*existing)["updatedAt"].get<double>()) + 1);
        }
        std::string why;
        const auto object = plugin::objectFromItem(toNl(a.value(QStringLiteral("patch"))), &*existing, id.toStdString(), stamp, &why);
        if (!object) {
            *error = QString::fromStdString(why);
            return QJsonValue(false);
        }
        return QJsonValue(host_->itemApply(*object));
    });
    def("items.remove", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Items, "items.remove", error)) {
            return QJsonValue(false);
        }
        return QJsonValue(host_->itemRemove && host_->itemRemove(str(a, "id").toStdString()));
    });
    def("items.on", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Items, "items.on", error)) {
            return QJsonValue();
        }
        const int handle = ++nextId_;
        itemListeners_[handle] = fnOf(a, "fn");
        emit listenersChanged();
        return QJsonValue(handle);
    });
    def("items.off", [this](const QJsonObject& a, QString*) {
        const auto it = itemListeners_.find(static_cast<int>(num(a, "id", 0)));
        if (it != itemListeners_.end()) {
            release(it->second);
            itemListeners_.erase(it);
            emit listenersChanged();
        }
        return QJsonValue();
    });

    def("cot.send", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Cot, "cot.send", error)) {
            return QJsonValue(false);
        }
        return QJsonValue(host_->sendCot && host_->sendCot(str(a, "xml").toStdString()));
    });
    def("cot.on", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Cot, "cot.on", error)) {
            return QJsonValue();
        }
        const int handle = ++nextId_;
        cotListeners_[handle] = fnOf(a, "fn");
        return QJsonValue(handle);
    });
    def("cot.off", [this](const QJsonObject& a, QString*) {
        const auto it = cotListeners_.find(static_cast<int>(num(a, "id", 0)));
        if (it != cotListeners_.end()) {
            release(it->second);
            cotListeners_.erase(it);
        }
        return QJsonValue();
    });
    def("cot.connected", [this](const QJsonObject&, QString*) { return QJsonValue(host_->cotConnected && host_->cotConnected()); });
    def("cot.marker", [this](const QJsonObject& o, QString*) {
        cot::Marker m;
        m.uid = o.value(QStringLiteral("uid"))
                    .toString(QStringLiteral("%1.%2").arg(QString::fromStdString(manifest_.id)).arg(QDateTime::currentMSecsSinceEpoch()))
                    .toStdString();
        m.callsign = o.value(QStringLiteral("callsign")).toString(o.value(QStringLiteral("name")).toString()).toStdString();
        m.lat = o.value(QStringLiteral("lat")).toDouble();
        m.lon = o.value(QStringLiteral("lon")).toDouble();
        m.cotType = o.value(QStringLiteral("type")).toString(QStringLiteral("a-f-G")).toStdString();
        m.remarks = o.value(QStringLiteral("remarks")).toString().toStdString();
        m.staleSeconds = o.value(QStringLiteral("staleSeconds")).toDouble(3600);
        return QJsonValue(QString::fromStdString(cot::buildMarkerCot(m, QDateTime::currentMSecsSinceEpoch())));
    });

    def("self", [this, require](const QJsonObject&, QString* error) {
        if (!require(plugin::Permission::Cot, "self", error)) {
            return QJsonValue();
        }
        return host_->self ? QJsonValue(host_->self()) : QJsonValue();
    });
    def("cot.inject", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Cot, "cot.inject", error)) {
            return QJsonValue(false);
        }
        const QString xml = str(a, "xml");
        if (!xml.contains(QLatin1String("<event"))) {
            *error = QStringLiteral("cot.inject needs a CoT <event> document");
            return QJsonValue(false);
        }
        const QString via = str(a, "via").trimmed().isEmpty() ? QString::fromStdString(manifest_.name) : str(a, "via").trimmed();
        return QJsonValue(host_->injectCot && host_->injectCot(xml.toStdString(), via, flag(a, "relay", true)));
    });
    def("cot.outgoing", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Cot, "cot.outgoing", error)) {
            return QJsonValue();
        }
        const int handle = ++nextId_;
        outgoingListeners_[handle] = fnOf(a, "fn");
        emit listenersChanged();
        return QJsonValue(handle);
    });
    def("cot.outgoing.off", [this](const QJsonObject& a, QString*) {
        const auto it = outgoingListeners_.find(static_cast<int>(num(a, "id", 0)));
        if (it != outgoingListeners_.end()) {
            release(it->second);
            outgoingListeners_.erase(it);
            emit listenersChanged();
        }
        return QJsonValue();
    });
    def("cot.link", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Cot, "cot.link", error)) {
            return QJsonValue();
        }
        const QString name = str(a, "name").trimmed().isEmpty() ? QString::fromStdString(manifest_.name) : str(a, "name").trimmed();
        const bool connected = flag(a, "connected", false);
        if (connected) {
            links_.insert(name);
        } else {
            links_.remove(name);
        }
        if (host_->setLink) {
            host_->setLink(QString::fromStdString(manifest_.id) + QLatin1Char('/') + name, name, connected, str(a, "detail"));
        }
        return QJsonValue();
    });

    def("device.kinds", [](const QJsonObject&, QString*) {
        return QJsonValue(QJsonArray{QStringLiteral("serial"), QStringLiteral("tcp")});
    });
    def("device.serialPorts", [settleLater, require](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        QString why;
        if (!require(plugin::Permission::Devices, "device.serialPorts", &why)) {
            settleLater(promise, false, why);
            return QJsonValue();
        }
        QJsonArray ports;
        for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
            QStringList detail;
            const QString what = info.description().isEmpty() ? info.manufacturer() : info.description();
            if (!what.isEmpty()) {
                detail << what;
            }
            if (info.hasVendorIdentifier()) {
                detail << QStringLiteral("%1:%2")
                              .arg(info.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                              .arg(info.productIdentifier(), 4, 16, QLatin1Char('0'));
            }
            QJsonObject p;
            p.insert(QStringLiteral("id"), info.portName());
            p.insert(QStringLiteral("name"), info.portName());
            p.insert(QStringLiteral("detail"), detail.join(QStringLiteral(" · ")));
            ports.append(p);
        }
        settleLater(promise, true, ports);
        return QJsonValue();
    });
    def("device.bleScan", [settleLater](const QJsonObject& a, QString*) {
        settleLater(static_cast<int>(num(a, "$promise", 0)), false,
                    QStringLiteral("Bluetooth radios cannot be reached from this computer yet. Connect the radio by USB or over the network."));
        return QJsonValue();
    });
    def("device.open", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Devices, "device.open", error)) {
            return QJsonValue();
        }
        const QString kind = str(a, "kind");
        const int fn = fnOf(a, "fn");
        const int id = ++nextId_;
        const QPointer<PluginRuntime> self(this);
        const auto event = [self, fn](const QString& type, const QJsonValue& payload) {
            if (!self.isNull() && self->running()) {
                self->dispatch(fn, QJsonArray{type, payload}, QStringLiteral("device"));
            }
        };
        const auto lost = [self, id, event](const QString& type, const QString& why) {
            if (self.isNull() || self->devices_.count(id) == 0) {
                return;
            }
            self->closeDevice(id);
            event(type, why);
        };
        if (kind == QLatin1String("serial")) {
            const QString portName = str(a, "id").section(QLatin1Char(' '), 0, 0);
            if (portName.isEmpty()) {
                *error = QStringLiteral("device.open needs the serial port's id, from device.serialPorts()");
                return QJsonValue();
            }
            auto* port = new QSerialPort(this);
            port->setPortName(portName);
            port->setBaudRate(static_cast<qint32>(num(a, "baud", 115200)));
            port->setDataBits(QSerialPort::Data8);
            port->setParity(QSerialPort::NoParity);
            port->setStopBits(QSerialPort::OneStop);
            port->setFlowControl(QSerialPort::NoFlowControl);
            devices_[id] = port;
            connect(port, &QSerialPort::readyRead, this, [port, event] {
                event(QStringLiteral("data"), QString::fromLatin1(port->readAll().toBase64()));
            });
            connect(port, &QSerialPort::errorOccurred, this, [portName, lost](QSerialPort::SerialPortError e) {
                if (e == QSerialPort::ResourceError || e == QSerialPort::PermissionError) {
                    lost(QStringLiteral("close"), QStringLiteral("The device on %1 went away.").arg(portName));
                }
            });
            QTimer::singleShot(0, this, [self, id, port, portName, event, lost] {
                if (self.isNull() || self->devices_.count(id) == 0) {
                    return;
                }
                if (!port->open(QIODevice::ReadWrite)) {
                    lost(QStringLiteral("error"), QStringLiteral("Could not open %1: %2").arg(portName, port->errorString()));
                    return;
                }
                event(QStringLiteral("open"), QJsonObject{{QStringLiteral("name"), portName}});
            });
            return QJsonValue(id);
        }
        if (kind == QLatin1String("tcp")) {
            const QString hostName = str(a, "host").trimmed();
            const int port = static_cast<int>(num(a, "port", 0));
            if (hostName.isEmpty() || port <= 0 || port > 65535) {
                *error = QStringLiteral("device.open needs a host and a port for a network device");
                return QJsonValue();
            }
            const QString where = QStringLiteral("%1:%2").arg(hostName).arg(port);
            auto* socket = new QTcpSocket(this);
            socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            devices_[id] = socket;
            connect(socket, &QTcpSocket::connected, this, [event, where] {
                event(QStringLiteral("open"), QJsonObject{{QStringLiteral("name"), where}});
            });
            connect(socket, &QTcpSocket::readyRead, this, [socket, event] {
                event(QStringLiteral("data"), QString::fromLatin1(socket->readAll().toBase64()));
            });
            connect(socket, &QTcpSocket::errorOccurred, this, [socket, where, lost](QAbstractSocket::SocketError) {
                lost(QStringLiteral("error"), QStringLiteral("%1: %2").arg(where, socket->errorString()));
            });
            connect(socket, &QTcpSocket::disconnected, this, [where, lost] {
                lost(QStringLiteral("close"), QStringLiteral("%1 closed the connection.").arg(where));
            });
            socket->connectToHost(hostName, static_cast<quint16>(port));
            return QJsonValue(id);
        }
        if (kind == QLatin1String("ble")) {
            *error = QStringLiteral("Bluetooth radios cannot be reached from this computer yet. Connect the radio by USB or over the network.");
            return QJsonValue();
        }
        *error = QStringLiteral("device.open: unknown kind \"%1\" (serial, tcp or ble)").arg(kind);
        return QJsonValue();
    });
    def("device.write", [this](const QJsonObject& a, QString* error) {
        const auto it = devices_.find(static_cast<int>(num(a, "id", 0)));
        if (it == devices_.end() || it->second.isNull() || !it->second->isOpen()) {
            *error = QStringLiteral("the device is not open");
            return QJsonValue(false);
        }
        const QByteArray bytes = QByteArray::fromBase64(str(a, "data").toLatin1());
        return QJsonValue(it->second->write(bytes) == bytes.size());
    });
    def("device.read", [settleLater](const QJsonObject& a, QString*) {
        settleLater(static_cast<int>(num(a, "$promise", 0)), false, QStringLiteral("device.read is for Bluetooth devices"));
        return QJsonValue();
    });
    def("device.subscribe", [settleLater](const QJsonObject& a, QString*) {
        settleLater(static_cast<int>(num(a, "$promise", 0)), false, QStringLiteral("device.subscribe is for Bluetooth devices"));
        return QJsonValue();
    });
    def("device.close", [this](const QJsonObject& a, QString*) {
        closeDevice(static_cast<int>(num(a, "id", 0)));
        return QJsonValue();
    });

    def("net.fetch", [this, settleLater, require](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        const QString url = str(a, "url");
        const QUrl u(url);
        QString why;
        if (!u.isValid() || (u.scheme() != QLatin1String("https") && u.scheme() != QLatin1String("http"))) {
            why = QStringLiteral("net.fetch needs an http or https address: %1").arg(url);
        } else if (!require(plugin::Permission::Network, "net.fetch", &why)) {
        } else if (!plugin::hostAllowed(manifest_, u.host().toStdString())) {
            why = QStringLiteral("net.fetch: %1 is not in the plugin's \"hosts\" list").arg(u.host());
        }
        if (!why.isEmpty()) {
            addLog(QStringLiteral("error"), why);
            settleLater(promise, false, why);
            return QJsonValue();
        }
        QNetworkRequest req(u);
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral(SA_PRODUCT_SHORT " plugin %1/%2").arg(QString::fromStdString(manifest_.id), QString::fromStdString(manifest_.version)));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
        req.setTransferTimeout(static_cast<int>(num(a, "timeout", 30000)));
        const QJsonObject headers = a.value(QStringLiteral("headers")).toObject();
        for (auto it = headers.begin(); it != headers.end(); ++it) {
            req.setRawHeader(it.key().toUtf8(), it.value().toVariant().toString().toUtf8());
        }
        const QByteArray body = a.value(QStringLiteral("body")).toString().toUtf8();
        if (flag(a, "json", false) && !req.hasRawHeader("Content-Type")) {
            req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        }
        QNetworkReply* reply = network()->sendCustomRequest(req, str(a, "method", QStringLiteral("GET")).toUpper().toUtf8(), body);
        QPointer<PluginRuntime> self(this);
        const bool binary = flag(a, "binary", false);
        const bool secure = u.scheme() == QLatin1String("https");
        connect(reply, &QNetworkReply::redirected, this, [this, reply, secure](const QUrl& next) {
            if ((secure && next.scheme() != QLatin1String("https")) || !plugin::hostAllowed(manifest_, next.host().toStdString())) {
                reply->setProperty("refusedRedirect", next.toString());
                reply->abort();
                return;
            }
            emit reply->redirectAllowed();
        });
        connect(reply, &QNetworkReply::finished, this, [self, reply, promise, binary] {
            reply->deleteLater();
            if (self.isNull() || !self->running()) {
                return;
            }
            const QString refused = reply->property("refusedRedirect").toString();
            if (!refused.isEmpty()) {
                const QString refusal = QStringLiteral("net.fetch: the redirect to %1 is not in the plugin's \"hosts\" list").arg(refused);
                self->addLog(QStringLiteral("error"), refusal);
                self->settle(promise, false, refusal);
                return;
            }
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 0 && reply->error() != QNetworkReply::NoError) {
                self->settle(promise, false, reply->errorString());
                return;
            }
            QJsonObject headerMap;
            for (const auto& pair : reply->rawHeaderPairs()) {
                headerMap.insert(QString::fromUtf8(pair.first).toLower(), QString::fromUtf8(pair.second));
            }
            QJsonObject r;
            r.insert(QStringLiteral("status"), status);
            r.insert(QStringLiteral("url"), reply->url().toString());
            r.insert(QStringLiteral("headers"), headerMap);
            if (binary) {
                r.insert(QStringLiteral("text"), QString());
                r.insert(QStringLiteral("base64"), QString::fromLatin1(reply->readAll().toBase64()));
            } else {
                r.insert(QStringLiteral("text"), QString::fromUtf8(reply->readAll()));
            }
            self->settle(promise, true, r);
        });
        return QJsonValue();
    });
    def("net.socket", [this, require](const QJsonObject& a, QString* error) {
        const QString url = str(a, "url");
        const QUrl u(url);
        if (!u.isValid() || (u.scheme() != QLatin1String("wss") && u.scheme() != QLatin1String("ws"))) {
            *error = QStringLiteral("net.socket needs a ws or wss address: %1").arg(url);
            return QJsonValue();
        }
        if (!require(plugin::Permission::Network, "net.socket", error)) {
            return QJsonValue();
        }
        if (!plugin::hostAllowed(manifest_, u.host().toStdString())) {
            *error = QStringLiteral("net.socket: %1 is not in the plugin's \"hosts\" list").arg(u.host());
            return QJsonValue();
        }
        const int id = ++nextId_;
        const int fn = fnOf(a, "fn");
        auto* socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
        sockets_[id] = socket;
        connect(socket, &QWebSocket::connected, this, [this, fn] { dispatch(fn, QJsonArray{QStringLiteral("open"), QJsonValue()}, QStringLiteral("socket")); });
        connect(socket, &QWebSocket::textMessageReceived, this, [this, fn](const QString& text) {
            dispatch(fn, QJsonArray{QStringLiteral("message"), text}, QStringLiteral("socket"));
        });
        connect(socket, &QWebSocket::binaryMessageReceived, this, [this, fn](const QByteArray& bytes) {
            dispatch(fn, QJsonArray{QStringLiteral("message"), QString::fromLatin1(bytes.toBase64())}, QStringLiteral("socket"));
        });
        connect(socket, &QWebSocket::errorOccurred, this, [this, fn, socket](QAbstractSocket::SocketError) {
            dispatch(fn, QJsonArray{QStringLiteral("error"), socket->errorString()}, QStringLiteral("socket"));
        });
        connect(socket, &QWebSocket::disconnected, this, [this, fn, id] {
            dispatch(fn, QJsonArray{QStringLiteral("close"), QJsonValue()}, QStringLiteral("socket"));
            sockets_.erase(id);
        });
        QNetworkRequest req(u);
        QStringList protocols;
        for (const QJsonValue& p : a.value(QStringLiteral("protocols")).toArray()) {
            protocols << p.toString();
        }
        if (!protocols.isEmpty()) {
            req.setRawHeader("Sec-WebSocket-Protocol", protocols.join(QStringLiteral(", ")).toUtf8());
        }
        socket->open(req);
        return QJsonValue(id);
    });
    def("socket.send", [this](const QJsonObject& a, QString* error) {
        const auto it = sockets_.find(static_cast<int>(num(a, "id", 0)));
        if (it == sockets_.end() || it->second.isNull() || it->second->state() != QAbstractSocket::ConnectedState) {
            *error = QStringLiteral("the socket is not open");
            return QJsonValue(false);
        }
        it->second->sendTextMessage(str(a, "text"));
        return QJsonValue(true);
    });
    def("socket.close", [this](const QJsonObject& a, QString*) {
        const auto it = sockets_.find(static_cast<int>(num(a, "id", 0)));
        if (it != sockets_.end() && !it->second.isNull()) {
            it->second->close();
        }
        return QJsonValue();
    });

    const QString storageGroup = QStringLiteral("pluginData/%1").arg(QString::fromStdString(manifest_.id));
    def("storage.get", [storageGroup](const QJsonObject& a, QString*) {
        QSettings s;
        s.beginGroup(storageGroup);
        const QString key = str(a, "key");
        return s.contains(key) ? QJsonValue(s.value(key).toString()) : QJsonValue();
    });
    def("storage.set", [storageGroup](const QJsonObject& a, QString*) {
        QSettings s;
        s.beginGroup(storageGroup);
        s.setValue(str(a, "key"), str(a, "value", QStringLiteral("null")));
        return QJsonValue();
    });
    def("storage.remove", [storageGroup](const QJsonObject& a, QString*) {
        QSettings s;
        s.beginGroup(storageGroup);
        s.remove(str(a, "key"));
        return QJsonValue();
    });
    def("storage.keys", [storageGroup](const QJsonObject&, QString*) {
        QSettings s;
        s.beginGroup(storageGroup);
        return QJsonValue(QJsonArray::fromStringList(s.childKeys()));
    });

    const auto dataPath = [this](const QString& name) {
        return plugin::safeRelativePath(name.toStdString()) ? QDir(dataDir_).filePath(name) : QString();
    };
    def("files.read", [dataPath](const QJsonObject& a, QString*) {
        const QString path = dataPath(str(a, "name"));
        QFile f(path);
        if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return QJsonValue();
        }
        return QJsonValue(QString::fromUtf8(f.readAll()));
    });
    def("files.write", [dataPath](const QJsonObject& a, QString* error) {
        const QString name = str(a, "name");
        const QString path = dataPath(name);
        if (path.isEmpty()) {
            *error = QStringLiteral("files.write: %1 is not a name inside the plugin's data folder").arg(name);
            return QJsonValue(false);
        }
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        return QJsonValue(f.open(QIODevice::WriteOnly) && f.write(str(a, "text").toUtf8()) >= 0 && f.commit());
    });
    def("files.list", [this](const QJsonObject&, QString*) {
        QJsonArray out;
        for (const QFileInfo& fi : QDir(dataDir_).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
            out.append(fi.fileName());
        }
        return QJsonValue(out);
    });
    def("files.open", [this, settleLater, require](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        QString why;
        if (!require(plugin::Permission::Files, "files.open", &why)) {
            settleLater(promise, false, why);
            return QJsonValue();
        }
        const QString title = str(a, "title", QStringLiteral("Open"));
        const QString filter = str(a, "filter");
        QPointer<PluginRuntime> self(this);
        QTimer::singleShot(0, this, [self, promise, title, filter] {
            if (self.isNull() || !self->running()) {
                return;
            }
            const QString file = QFileDialog::getOpenFileName(self->host_->window ? self->host_->window() : nullptr, title, QString(), filter);
            if (self.isNull() || !self->running()) {
                return;
            }
            if (file.isEmpty()) {
                self->settle(promise, true, QJsonValue());
                return;
            }
            QFile f(file);
            QJsonObject out;
            out.insert(QStringLiteral("name"), QFileInfo(file).fileName());
            out.insert(QStringLiteral("path"), file);
            out.insert(QStringLiteral("text"), f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString());
            self->settle(promise, true, out);
        });
        return QJsonValue();
    });
    def("files.save", [this, settleLater, require](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        QString why;
        if (!require(plugin::Permission::Files, "files.save", &why)) {
            settleLater(promise, false, why);
            return QJsonValue();
        }
        const QString title = str(a, "title", QStringLiteral("Save"));
        const QString name = str(a, "name");
        const QString filter = str(a, "filter");
        const QByteArray text = str(a, "text").toUtf8();
        QPointer<PluginRuntime> self(this);
        QTimer::singleShot(0, this, [self, promise, title, name, filter, text] {
            if (self.isNull() || !self->running()) {
                return;
            }
            const QString file = QFileDialog::getSaveFileName(self->host_->window ? self->host_->window() : nullptr, title, name, filter);
            if (self.isNull() || !self->running()) {
                return;
            }
            bool saved = false;
            if (!file.isEmpty()) {
                QSaveFile f(file);
                saved = f.open(QIODevice::WriteOnly) && f.write(text) >= 0 && f.commit();
            }
            self->settle(promise, true, saved);
        });
        return QJsonValue();
    });

    def("location.current", [this, require](const QJsonObject&, QString* error) {
        if (!require(plugin::Permission::Location, "location.current", error)) {
            return QJsonValue();
        }
        const auto at = host_->position ? host_->position() : std::nullopt;
        return at ? QJsonValue(positionJson(*at)) : QJsonValue();
    });
    def("location.watch", [this, require](const QJsonObject& a, QString* error) {
        if (!require(plugin::Permission::Location, "location.watch", error)) {
            return QJsonValue();
        }
        const int handle = ++nextId_;
        positionListeners_[handle] = fnOf(a, "fn");
        emit listenersChanged();
        return QJsonValue(handle);
    });
    def("location.off", [this](const QJsonObject& a, QString*) {
        const auto it = positionListeners_.find(static_cast<int>(num(a, "id", 0)));
        if (it != positionListeners_.end()) {
            release(it->second);
            positionListeners_.erase(it);
            emit listenersChanged();
        }
        return QJsonValue();
    });

    def("bus.emit", [this](const QJsonObject& a, QString*) {
        if (bus_ != nullptr) {
            bus_->emitTopic(this, str(a, "topic"), a.value(QStringLiteral("data")));
        }
        return QJsonValue();
    });
    def("bus.on", [this](const QJsonObject& a, QString* error) {
        if (bus_ == nullptr) {
            *error = QStringLiteral("there is no bus");
            return QJsonValue();
        }
        const int handle = bus_->on(this, str(a, "topic"), fnOf(a, "fn"));
        busHandles_[handle] = handle;
        return QJsonValue(handle);
    });
    def("bus.off", [this](const QJsonObject& a, QString*) {
        const int handle = static_cast<int>(num(a, "id", 0));
        if (bus_ != nullptr && busHandles_.erase(handle) > 0) {
            bus_->off(this, handle);
        }
        return QJsonValue();
    });
    def("bus.provide", [this](const QJsonObject& a, QString* error) {
        if (bus_ == nullptr) {
            *error = QStringLiteral("there is no bus");
            return QJsonValue(false);
        }
        QString why;
        if (!bus_->provide(this, str(a, "name"), fnOf(a, "fn"), &why)) {
            addLog(QStringLiteral("error"), why);
            release(fnOf(a, "fn"));
            return QJsonValue(false);
        }
        return QJsonValue(true);
    });
    def("bus.call", [this, settleLater](const QJsonObject& a, QString*) {
        const int promise = static_cast<int>(num(a, "$promise", 0));
        const QString name = str(a, "name");
        if (bus_ == nullptr || !bus_->call(this, name, a.value(QStringLiteral("args")).toArray(), promise)) {
            settleLater(promise, false, QStringLiteral("No plugin provides the service \"%1\"").arg(name));
        }
        return QJsonValue();
    });
    def("bus.reply", [this](const QJsonObject& a, QString*) {
        if (bus_ != nullptr) {
            bus_->reply(static_cast<int>(num(a, "req", 0)), flag(a, "ok", false), a.value(QStringLiteral("value")));
        }
        return QJsonValue();
    });
    def("bus.services", [this](const QJsonObject&, QString*) {
        return QJsonValue(QJsonArray::fromStringList(bus_ != nullptr ? bus_->services() : QStringList()));
    });
}

void PluginRuntime::closeDevice(int id) {
    const auto it = devices_.find(id);
    if (it == devices_.end()) {
        return;
    }
    QPointer<QIODevice> io = it->second;
    devices_.erase(it);
    if (!io.isNull()) {
        io->disconnect(this);
        io->close();
        io->deleteLater();
    }
}

}
