#include "DigitalPointer.h"
#include "Product.h"

#include <QAction>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

#include "Icons.h"
#include "MapGlyphs.h"
#include "MapRadial.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/geo/Format.h"
#include "sa/geo/Utm.h"
#include "sa/tak/Alerts.h"
#include "sa/tak/Proto.h"

namespace sa::app {
namespace {

const QColor kPlaced{0x2E, 0xB8, 0x2E};

QAction* make(QObject* parent, const QString& name, const QIcon& icon, const QString& tip, bool checkable) {
    auto* a = new QAction(name, parent);
    a->setIcon(icon);
    a->setIconText(name);
    a->setToolTip(tip);
    a->setCheckable(checkable);
    return a;
}

std::optional<tak::Event> eventOf(const QByteArray& bytes) {
    const std::string_view view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    if (!bytes.isEmpty() && static_cast<unsigned char>(bytes.front()) == 0xbf) {
        if (const auto mesh = tak::parseMesh(view)) {
            return tak::decodeEvent(*mesh, now);
        }
        return std::nullopt;
    }
    const qsizetype at = bytes.indexOf("<event");
    if (at < 0) {
        return std::nullopt;
    }
    return tak::parseEvent(view.substr(static_cast<std::size_t>(at)), now);
}

int indexOf(const std::string& uid) {
    const auto at = uid.rfind(".SPI");
    if (at == std::string::npos || at + 4 >= uid.size()) {
        return 0;
    }
    const char c = uid[at + 4];
    return c >= '1' && c <= '9' ? c - '0' : 0;
}

const char* kFormats[] = {"MGRS", "Deg", "DM", "DMS", "UTM"};

}  // namespace

DigitalPointer::DigitalPointer(PointerHooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    actMark = make(this, QStringLiteral("Mark"), icons::icon(QStringLiteral("close"), theme::kIconInk, theme::kText, theme::kAccent),
                   QStringLiteral("Mark a spot on your map with a red X. Right-click to clear it."), true);
    for (int i = 0; i < 3; ++i) {
        actPointer[static_cast<std::size_t>(i)] =
            make(this, QStringLiteral("DP%1").arg(i + 1), glyphs::pointerIcon(i + 1, theme::kIconInk),
                 QStringLiteral("Digital Pointer %1: click to enable or disable the DP, then click the map to point at something for "
                                "everyone. Right click to remove the DP.")
                     .arg(i + 1),
                 true);
    }
    actReds = make(this, QStringLiteral("Place Reds"), icons::icon(QStringLiteral("pin_drop"), theme::kDanger, theme::kDanger, theme::kDanger),
                   QStringLiteral("Click the map to place red markers"), true);
    actLocal = make(this, QStringLiteral("Local DP"), icons::icon(QStringLiteral("add_location"), theme::kIconInk, theme::kText, theme::kAccent),
                    QStringLiteral("Place Local DP: a digital pointer on this map only. Right click to remove it."), false);
    actRemove = make(this, QStringLiteral("Remove DPs"), icons::icon(QStringLiteral("delete"), theme::kDanger, theme::kDanger, theme::kDanger),
                     QStringLiteral("Remove every digital pointer from the map"), false);
    connect(actRemove, &QAction::triggered, this, &DigitalPointer::removeAll);
    connect(actMark, &QAction::triggered, this, [this](bool on) { on ? activate(Mode::Mark) : finish(); });
    for (int i = 0; i < 3; ++i) {
        connect(actPointer[static_cast<std::size_t>(i)], &QAction::triggered, this,
                [this, i](bool on) { on ? activate(static_cast<Mode>(static_cast<int>(Mode::Pointer1) + i)) : finish(); });
    }
    connect(actReds, &QAction::triggered, this, [this](bool on) { on ? activate(Mode::Reds) : finish(); });
    connect(actLocal, &QAction::triggered, this, &DigitalPointer::placeLocal);
    sendTimer_.setInterval(kSendMs);
    connect(&sendTimer_, &QTimer::timeout, this, &DigitalPointer::tick);
    sweepTimer_.setInterval(kSweepMs);
    connect(&sweepTimer_, &QTimer::timeout, this, &DigitalPointer::sweep);
    sweepTimer_.start();
}

DigitalPointer::~DigitalPointer() = default;

void DigitalPointer::attach(QAction* action, QToolButton* button) {
    if (button == nullptr) {
        return;
    }
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QToolButton::customContextMenuRequested, this, [this, action] {
        if (action == actMark) {
            clearMark();
        } else if (action == actLocal) {
            clearLocal();
        } else if (action == actReds) {
            if (mode_ == Mode::Reds) {
                finish();
            }
        } else {
            for (int i = 0; i < 3; ++i) {
                if (action == actPointer[static_cast<std::size_t>(i)]) {
                    removePointer(i + 1);
                }
            }
        }
    });
}

void DigitalPointer::activate(Mode mode) {
    const int token = ++token_;
    mode_ = mode;
    refreshIcons();
    QString prompt;
    switch (mode) {
    case Mode::Mark:
        prompt = QStringLiteral("Click the map to mark a spot with a red X");
        break;
    case Mode::Reds:
        prompt = QStringLiteral("Click the map to place red markers");
        break;
    case Mode::Pointer1:
    case Mode::Pointer2:
    case Mode::Pointer3:
        prompt = QStringLiteral("Click the map to point Digital Pointer %1").arg(static_cast<int>(mode) - static_cast<int>(Mode::Pointer1) + 1);
        break;
    case Mode::None:
        return;
    }
    if (hooks_.arm) {
        hooks_.arm(
            prompt,
            [this, token](double lat, double lon) {
                if (token == token_) {
                    clicked(lat, lon);
                }
            },
            [this, token] {
                if (token == token_) {
                    mode_ = Mode::None;
                    refreshIcons();
                }
            },
            // The tool cannot be put away while it is handling a click.
            [this, token] {
                QTimer::singleShot(0, this, [this, token] {
                    if (token == token_) {
                        removeActive();
                    }
                });
            });
    }
}

void DigitalPointer::finish() {
    ++token_;
    mode_ = Mode::None;
    refreshIcons();
    if (hooks_.disarm) {
        hooks_.disarm();
    }
}

void DigitalPointer::removeActive() {
    switch (mode_) {
    case Mode::Mark:
        clearMark();
        return;
    case Mode::Pointer1:
    case Mode::Pointer2:
    case Mode::Pointer3:
        removePointer(static_cast<int>(mode_) - static_cast<int>(Mode::Pointer1) + 1);
        return;
    case Mode::Reds:
        finish();
        return;
    case Mode::None:
        return;
    }
}

void DigitalPointer::removeAll() {
    for (int i = 1; i <= 3; ++i) {
        removePointer(i);
    }
    for (auto& [uid, r] : remote_) {
        r.hidden = true;
    }
    clearLocal();
}

void DigitalPointer::clicked(double lat, double lon) {
    switch (mode_) {
    case Mode::Mark:
        mark_ = std::make_pair(lat, lon);
        refresh();
        return;
    case Mode::Reds:
        if (hooks_.dropRed) {
            hooks_.dropRed(lat, lon, tactical::markerName(tactical::Affiliation::Hostile, QDateTime::currentDateTimeUtc()));
        }
        return;
    case Mode::Pointer1:
    case Mode::Pointer2:
    case Mode::Pointer3: {
        const int i = static_cast<int>(mode_) - static_cast<int>(Mode::Pointer1);
        pointers_[static_cast<std::size_t>(i)] = std::make_pair(lat, lon);
        send(i, {lat, lon}, false);
        if (!sendTimer_.isActive()) {
            sendTimer_.start();
        }
        refreshIcons();
        refresh();
        return;
    }
    case Mode::None:
        return;
    }
}

void DigitalPointer::send(int index, std::pair<double, double> at, bool remove) {
    if (!hooks_.send) {
        return;
    }
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    if (self.isEmpty()) {
        return;
    }
    QString callsign = hooks_.callsign ? hooks_.callsign() : QString();
    if (callsign.isEmpty()) {
        callsign = QStringLiteral(SA_PRODUCT_SHORT);
    }
    tak::Pointer p;
    p.uid = tak::pointerUid(self.toStdString(), index + 1);
    p.callsign = tak::pointerCallsign(callsign.toStdString(), index + 1);
    p.ownerUid = self.toStdString();
    p.lat = at.first;
    p.lon = at.second;
    hooks_.send(tak::pointerEvent(p, QDateTime::currentMSecsSinceEpoch(), remove).xml());
}

void DigitalPointer::tick() {
    bool any = false;
    for (int i = 0; i < 3; ++i) {
        if (const auto& at = pointers_[static_cast<std::size_t>(i)]) {
            send(i, *at, false);
            any = true;
        }
    }
    if (!any) {
        sendTimer_.stop();
    }
}

void DigitalPointer::removePointer(int index) {
    if (index < 1 || index > 3) {
        return;
    }
    auto& slot = pointers_[static_cast<std::size_t>(index - 1)];
    if (mode_ == static_cast<Mode>(static_cast<int>(Mode::Pointer1) + index - 1)) {
        finish();
    }
    if (slot) {
        const auto at = *slot;
        slot.reset();
        send(index - 1, at, true);
        QTimer::singleShot(1000, this, [this, index, at] {
            if (!pointers_[static_cast<std::size_t>(index - 1)]) {
                send(index - 1, at, true);
            }
        });
    }
    refreshIcons();
    refresh();
}

void DigitalPointer::clearMark() {
    if (mode_ == Mode::Mark) {
        finish();
    }
    mark_.reset();
    refresh();
}

void DigitalPointer::clearLocal() {
    local_.reset();
    refresh();
}

bool DigitalPointer::removable(std::size_t index) const { return index < shown_.size(); }

void DigitalPointer::removeAt(std::size_t index) {
    if (!removable(index)) {
        return;
    }
    const int code = shown_[index];
    if (code == -2) {
        if (const auto it = remote_.find(shownUids_[index]); it != remote_.end()) {
            it->second.hidden = true;
        }
        refresh();
    } else if (code >= 1) {
        removePointer(code);
    } else if (code == 0) {
        clearLocal();
    } else {
        clearMark();
    }
}

void DigitalPointer::refreshIcons() {
    const QSignalBlocker a(actMark);
    const QSignalBlocker b(actReds);
    actMark->setChecked(mode_ == Mode::Mark);
    actReds->setChecked(mode_ == Mode::Reds);
    for (int i = 0; i < 3; ++i) {
        QAction* act = actPointer[static_cast<std::size_t>(i)];
        const QSignalBlocker c(act);
        act->setChecked(mode_ == static_cast<Mode>(static_cast<int>(Mode::Pointer1) + i));
        act->setIcon(glyphs::pointerIcon(i + 1, pointers_[static_cast<std::size_t>(i)] ? kPlaced : theme::kIconInk));
    }
}

void DigitalPointer::received(const QByteArray& bytes) {
    if (!bytes.contains("b-m-p-s-p-i")) {
        return;
    }
    const auto event = eventOf(bytes);
    const auto p = event ? tak::pointerFrom(*event) : std::nullopt;
    if (!p) {
        return;
    }
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    if (!self.isEmpty() && p->uid.rfind(self.toStdString() + ".SPI", 0) == 0) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (p->stale <= p->time + 500 || p->stale <= now) {
        if (remote_.erase(p->uid) > 0) {
            refresh();
        }
        return;
    }
    Remote r;
    r.uid = p->uid;
    r.callsign = QString::fromStdString(p->callsign);
    r.ownerUid = QString::fromStdString(p->ownerUid);
    r.lat = p->lat;
    r.lon = p->lon;
    r.staleMs = p->stale;
    r.index = indexOf(p->uid);
    const auto before = remote_.find(p->uid);
    const bool fresh = before == remote_.end();
    // A removed pointer comes back once its owner moves it.
    r.hidden = !fresh && before->second.hidden && before->second.lat == r.lat && before->second.lon == r.lon;
    remote_[p->uid] = r;
    if (fresh && hooks_.log) {
        hooks_.log(QStringLiteral("Digital pointer %1 at %2, %3").arg(r.callsign).arg(r.lat, 0, 'f', 5).arg(r.lon, 0, 'f', 5));
    }
    refresh();
}

void DigitalPointer::sweep() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool gone = false;
    for (auto it = remote_.begin(); it != remote_.end();) {
        if (it->second.staleMs <= now) {
            it = remote_.erase(it);
            gone = true;
        } else {
            ++it;
        }
    }
    const bool own = pointers_[0] || pointers_[1] || pointers_[2];
    if (gone || own || !remote_.empty()) {
        refresh();
    }
}

void DigitalPointer::refresh() {
    if (!hooks_.show) {
        return;
    }
    std::vector<LivePoint> points;
    std::vector<LiveLine> lines;
    shown_.clear();
    shownUids_.clear();
    const auto line = [&lines](const QString& name, std::pair<double, double> from, std::pair<double, double> to) {
        LiveLine l;
        l.name = name;
        l.parts.push_back({{from.second, from.first}, {to.second, to.first}});
        lines.push_back(std::move(l));
    };
    const auto me = hooks_.selfPosition ? hooks_.selfPosition() : std::nullopt;
    QString callsign = hooks_.callsign ? hooks_.callsign() : QString();
    if (callsign.isEmpty()) {
        callsign = QStringLiteral(SA_PRODUCT_SHORT);
    }
    for (int i = 0; i < 3; ++i) {
        const auto& at = pointers_[static_cast<std::size_t>(i)];
        if (!at) {
            continue;
        }
        const QString name = QStringLiteral("%1.DP%2").arg(callsign).arg(i + 1);
        points.push_back(LivePoint{at->first, at->second, name, QStringLiteral("Digital Pointer %1").arg(i + 1), QStringLiteral("#FFFFFF"),
                                   QStringLiteral("dp:%1").arg(i + 1)});
        shown_.push_back(i + 1);
        shownUids_.emplace_back();
        if (me) {
            line(name, *me, *at);
        }
    }
    for (const auto& [uid, r] : remote_) {
        if (r.hidden) {
            continue;
        }
        points.push_back(LivePoint{r.lat, r.lon, r.callsign, QStringLiteral("Digital Pointer"), QStringLiteral("#FFFFFF"),
                                   QStringLiteral("dp:%1").arg(r.index)});
        shown_.push_back(-2);
        shownUids_.push_back(uid);
        if (const auto owner = hooks_.contactPosition ? hooks_.contactPosition(r.ownerUid) : std::nullopt) {
            line(r.callsign, *owner, {r.lat, r.lon});
        }
    }
    if (local_) {
        points.push_back(LivePoint{local_->first, local_->second, QStringLiteral("Digital Pointer"), QStringLiteral("Local DP"),
                                   QStringLiteral("#FFFFFF"), QStringLiteral("dp:0")});
        shown_.push_back(0);
    }
    if (mark_) {
        points.push_back(LivePoint{mark_->first, mark_->second, QStringLiteral("Red X"), QStringLiteral("Mark"), QStringLiteral("#FF1E1E"),
                                   QStringLiteral("red-x")});
        shown_.push_back(-1);
    }
    hooks_.show(points, lines);
}

void DigitalPointer::placeLocal() {
    QWidget* window = hooks_.window;
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, QStringLiteral("Place Local DP"), body);
    auto* tabs = new QHBoxLayout;
    tabs->setSpacing(0);
    auto* group = new QButtonGroup(dialog);
    for (int i = 0; i < 5; ++i) {
        auto* t = new QToolButton;
        t->setText(QString::fromLatin1(kFormats[i]));
        t->setCheckable(true);
        t->setObjectName(QStringLiteral("CoordTab"));
        t->setMinimumWidth(60);
        t->setCursor(Qt::PointingHandCursor);
        group->addButton(t, i);
        tabs->addWidget(t);
    }
    tabs->addStretch(1);
    body->addSpacing(6);
    body->addLayout(tabs);
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(QStringLiteral("Location")));
    auto* first = new QLineEdit;
    auto* second = new QLineEdit;
    row->addWidget(first, 1);
    row->addWidget(second, 1);
    body->addSpacing(10);
    body->addLayout(row);
    auto* tools = new QHBoxLayout;
    tools->addStretch(1);
    auto* clear = new QToolButton;
    clear->setIcon(icons::icon(QStringLiteral("close")));
    clear->setToolTip(QStringLiteral("Clear"));
    auto* paste = new QToolButton;
    paste->setIcon(icons::icon(QStringLiteral("content_paste")));
    paste->setToolTip(QStringLiteral("Paste"));
    for (QToolButton* b : {clear, paste}) {
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        tools->addWidget(b);
    }
    body->addLayout(tools);
    body->addSpacing(8);
    auto* buttons = new QHBoxLayout;
    auto* ok = new QPushButton(QStringLiteral("OK"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    for (QPushButton* b : {ok, cancel}) {
        b->setObjectName(QStringLiteral("MapDialogButton"));
        b->setMinimumSize(150, 30);
        b->setAutoDefault(false);
        buttons->addWidget(b);
    }
    body->addLayout(buttons);
    dialog->setStyleSheet(QStringLiteral("QToolButton#CoordTab { background: transparent; border: none; border-bottom: 2px solid #3F3F46; "
                                         "padding: 4px 6px; color: #F1F1F1; }"
                                         "QToolButton#CoordTab:checked { border-bottom: 2px solid #2DDAFF; }"
                                         "QLineEdit[bad=\"true\"] { border: 1px solid #FF2D2D; }"));
    const auto parsedAs = [this, first, second](int id) -> std::optional<std::pair<double, double>> {
        if (!hooks_.parseCoordinate) {
            return std::nullopt;
        }
        const QString text = id == 1 ? first->text().trimmed() + QStringLiteral(", ") + second->text().trimmed() : first->text();
        return hooks_.parseCoordinate(text);
    };
    const auto parsed = [parsedAs, group] { return parsedAs(group->checkedId()); };
    auto previous = std::make_shared<int>(1);
    const auto validate = [parsed, ok, first, second] {
        const bool good = parsed().has_value();
        ok->setEnabled(good);
        for (QLineEdit* e : {first, second}) {
            e->setProperty("bad", !good);
            e->style()->unpolish(e);
            e->style()->polish(e);
        }
    };
    const auto show = [group, first, second, validate](std::optional<std::pair<double, double>> at) {
        const int id = group->checkedId();
        second->setVisible(id == 1);
        first->setPlaceholderText(id == 1 ? QStringLiteral("Latitude") : QString::fromLatin1(kFormats[std::max(0, id)]));
        second->setPlaceholderText(QStringLiteral("Longitude"));
        if (at) {
            const auto [lat, lon] = *at;
            switch (id) {
            case 0:
                first->setText(QString::fromStdString(geo::toMgrs(lat, lon)));
                break;
            case 1:
                first->setText(QString::number(lat, 'f', 6));
                second->setText(QString::number(lon, 'f', 6));
                break;
            case 2:
                first->setText(QString::fromStdString(geo::toDDM(lat, lon)));
                break;
            case 3:
                first->setText(QString::fromStdString(geo::toDMS(lat, lon)));
                break;
            default:
                first->setText(QString::fromStdString(geo::toUtmString(lat, lon)));
                break;
            }
        }
        validate();
    };
    group->button(1)->setChecked(true);
    show(local_);
    connect(group, &QButtonGroup::idClicked, dialog, [show, parsedAs, previous, first, second](int id) {
        const auto at = parsedAs(*previous);
        *previous = id;
        if (!at) {
            first->clear();
            second->clear();
        }
        show(at);
    });
    connect(first, &QLineEdit::textChanged, dialog, validate);
    connect(second, &QLineEdit::textChanged, dialog, validate);
    connect(clear, &QToolButton::clicked, dialog, [first, second] {
        first->clear();
        second->clear();
    });
    connect(paste, &QToolButton::clicked, dialog, [this, show, group, first] {
        const QString text = QGuiApplication::clipboard()->text().trimmed();
        if (group->checkedId() == 1 && hooks_.parseCoordinate) {
            if (const auto at = hooks_.parseCoordinate(text)) {
                show(at);
                return;
            }
        }
        first->setText(text);
    });
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->setFixedWidth(440);
    if (runCentred(window, dialog) == QDialog::Accepted) {
        if (const auto at = parsed()) {
            local_ = at;
            refresh();
            if (hooks_.goTo) {
                hooks_.goTo(at->first, at->second);
            }
        }
    }
    dialog->deleteLater();
}

}  // namespace sa::app
