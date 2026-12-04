#include "CasevacPane.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

QSpinBox* count() {
    auto* box = new QSpinBox;
    box->setRange(0, 99);
    box->setFixedWidth(70);
    return box;
}

QLabel* gold(const QString& text) {
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("CasevacGold"));
    l->setFont(theme::ui(13));
    return l;
}

QString qs(const std::string& s) { return QString::fromStdString(s); }

const char* const kDirections[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};

}  // namespace

QWidget* CasevacPane::section(QVBoxLayout* column, int line, const QString& title, QWidget* body, QPushButton** header) {
    auto* row = new QWidget;
    auto* r = new QHBoxLayout(row);
    r->setContentsMargins(0, 0, 0, 0);
    r->setSpacing(6);
    auto* number = gold(QStringLiteral("%1:").arg(line));
    number->setFixedWidth(22);
    auto* button = new QPushButton(title);
    button->setObjectName(QStringLiteral("CasevacLine"));
    button->setCheckable(body != nullptr);
    button->setFocusPolicy(Qt::TabFocus);
    r->addWidget(number);
    r->addWidget(button, 1);
    column->addWidget(row);
    if (body != nullptr) {
        body->setVisible(false);
        auto* wrap = new QWidget;
        auto* w = new QHBoxLayout(wrap);
        w->setContentsMargins(28, 0, 0, 4);
        w->addWidget(body);
        column->addWidget(wrap);
        wrap->setVisible(false);
        connect(button, &QPushButton::toggled, wrap, [wrap, body](bool on) {
            wrap->setVisible(on);
            body->setVisible(on);
        });
    }
    if (header != nullptr) {
        *header = button;
    }
    return row;
}

CasevacPane::CasevacPane(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 6, 8, 8);
    column->setSpacing(5);

    title_ = new QLabel;
    title_->setObjectName(QStringLiteral("CasevacTitle"));
    title_->setAlignment(Qt::AlignCenter);
    title_->setFont(theme::ui(17));
    column->addWidget(title_);

    auto* one = new QWidget;
    auto* oneRow = new QHBoxLayout(one);
    oneRow->setContentsMargins(0, 0, 0, 0);
    oneRow->setSpacing(6);
    auto* oneLabel = gold(QStringLiteral("1:"));
    oneLabel->setFixedWidth(22);
    location_ = new QPushButton;
    location_->setObjectName(QStringLiteral("CasevacLine"));
    location_->setToolTip(QStringLiteral("Line 1: location of the pick-up site. Click to go there."));
    oneRow->addWidget(oneLabel);
    oneRow->addWidget(location_, 1);
    column->addWidget(one);
    connect(location_, &QPushButton::clicked, this, [this] {
        if (goTo) {
            goTo(current());
        }
    });

    auto* two = new QWidget;
    auto* twoRow = new QHBoxLayout(two);
    twoRow->setContentsMargins(0, 0, 0, 0);
    twoRow->setSpacing(6);
    auto* twoLabel = gold(QStringLiteral("2:"));
    twoLabel->setFixedWidth(22);
    callsign_ = new QLineEdit;
    callsign_->setPlaceholderText(QStringLiteral("Callsign"));
    callsign_->setToolTip(QStringLiteral("Line 2: radio frequency, callsign and suffix"));
    freq_ = new QLineEdit;
    freq_->setPlaceholderText(QStringLiteral("Freq"));
    freq_->setFixedWidth(70);
    twoRow->addWidget(twoLabel);
    twoRow->addWidget(callsign_, 1);
    twoRow->addWidget(freq_);
    column->addWidget(two);

    auto* precedence = new QWidget;
    auto* pg = new QGridLayout(precedence);
    pg->setContentsMargins(0, 0, 0, 0);
    urgent_ = count();
    priority_ = count();
    routine_ = count();
    pg->addWidget(gold(QStringLiteral("A - Urgent")), 0, 0);
    pg->addWidget(urgent_, 0, 1);
    pg->addWidget(gold(QStringLiteral("B - Priority")), 1, 0);
    pg->addWidget(priority_, 1, 1);
    pg->addWidget(gold(QStringLiteral("C - Routine")), 2, 0);
    pg->addWidget(routine_, 2, 1);
    section(column, 3, QStringLiteral("Patients by Precedence"), precedence, &precedenceHeader_);

    auto* equipment = new QWidget;
    auto* eq = new QVBoxLayout(equipment);
    eq->setContentsMargins(0, 0, 0, 0);
    equipNone_ = new QCheckBox(QStringLiteral("A - None"));
    hoist_ = new QCheckBox(QStringLiteral("B - Hoist"));
    extraction_ = new QCheckBox(QStringLiteral("C - Extraction Equipment"));
    ventilator_ = new QCheckBox(QStringLiteral("D - Ventilator"));
    equipOther_ = new QCheckBox(QStringLiteral("Other (Specify)"));
    equipDetail_ = new QLineEdit;
    equipDetail_->setPlaceholderText(QStringLiteral("Other equipment"));
    for (QWidget* w : std::initializer_list<QWidget*>{equipNone_, hoist_, extraction_, ventilator_, equipOther_, equipDetail_}) {
        eq->addWidget(w);
    }
    section(column, 4, QStringLiteral("A - None"), equipment, &equipmentHeader_);

    auto* types = new QWidget;
    auto* tg = new QGridLayout(types);
    tg->setContentsMargins(0, 0, 0, 0);
    litter_ = count();
    ambulatory_ = count();
    tg->addWidget(gold(QStringLiteral("L - Litter")), 0, 0);
    tg->addWidget(litter_, 0, 1);
    tg->addWidget(gold(QStringLiteral("A - Ambulatory")), 1, 0);
    tg->addWidget(ambulatory_, 1, 1);
    section(column, 5, QStringLiteral("Patients by Type"), types, &typeHeader_);

    auto* six = new QWidget;
    auto* sixRow = new QHBoxLayout(six);
    sixRow->setContentsMargins(0, 0, 0, 0);
    sixRow->setSpacing(6);
    auto* sixLabel = gold(QStringLiteral("6:"));
    sixLabel->setFixedWidth(22);
    security_ = new QComboBox;
    for (int i = 0; i < 4; ++i) {
        security_->addItem(QString::fromLatin1(tak::securityLabel(i).data()));
    }
    security_->setToolTip(QStringLiteral("Line 6: security at the pick-up site"));
    sixRow->addWidget(sixLabel);
    sixRow->addWidget(security_, 1);
    column->addWidget(six);

    auto* marking = new QWidget;
    auto* mk = new QVBoxLayout(marking);
    mk->setContentsMargins(0, 0, 0, 0);
    auto* markingGroup = new QButtonGroup(this);
    for (int i = 0; i < 5; ++i) {
        marking_[i] = new QRadioButton(QString::fromLatin1(tak::markingLabel(i).data()) + (i == 4 ? QStringLiteral(" (Specify)") : QString()));
        markingGroup->addButton(marking_[i], i);
        mk->addWidget(marking_[i]);
    }
    markingOther_ = new QLineEdit;
    markingOther_->setPlaceholderText(QStringLiteral("Other marking"));
    mk->addWidget(markingOther_);
    section(column, 7, QStringLiteral("D - None"), marking, &markingHeader_);

    auto* nationality = new QWidget;
    auto* ng = new QGridLayout(nationality);
    ng->setContentsMargins(0, 0, 0, 0);
    const char* const nations[] = {"A - Coalition Military", "B - Coalition Civilian", "C - Noncoalition Forces",
                                   "D - Noncoalition Citizen", "E - Opposing Force or Detainees", "F - Child"};
    for (int i = 0; i < 6; ++i) {
        nationality_[i] = count();
        ng->addWidget(gold(QString::fromLatin1(nations[i])), i, 0);
        ng->addWidget(nationality_[i], i, 1);
    }
    section(column, 8, QStringLiteral("Patients by Nationality"), nationality, &nationalityHeader_);

    auto* terrain = new QWidget;
    auto* tr = new QVBoxLayout(terrain);
    tr->setContentsMargins(0, 0, 0, 0);
    terrainNone_ = new QCheckBox(QStringLiteral("None"));
    auto* slopeRow = new QHBoxLayout;
    slope_ = new QCheckBox(QStringLiteral("Sloping terrain to the"));
    slopeDir_ = new QComboBox;
    for (const char* d : kDirections) {
        slopeDir_->addItem(QString::fromLatin1(d));
    }
    slopeRow->addWidget(slope_);
    slopeRow->addWidget(slopeDir_);
    slopeRow->addStretch(1);
    rough_ = new QCheckBox(QStringLiteral("Rough terrain"));
    loose_ = new QCheckBox(QStringLiteral("Loose sand/dirt"));
    terrainOther_ = new QCheckBox(QStringLiteral("Other (Specify)"));
    terrainDetail_ = new QLineEdit;
    terrainDetail_->setPlaceholderText(QStringLiteral("Other terrain features"));
    tr->addWidget(terrainNone_);
    tr->addLayout(slopeRow);
    for (QWidget* w : std::initializer_list<QWidget*>{rough_, loose_, terrainOther_, terrainDetail_}) {
        tr->addWidget(w);
    }
    section(column, 9, QStringLiteral("None"), terrain, &terrainHeader_);

    column->addSpacing(6);
    column->addWidget(gold(QStringLiteral("Remarks")));
    remarks_ = new QPlainTextEdit;
    remarks_->setPlaceholderText(QStringLiteral("Remarks"));
    remarks_->setFixedHeight(56);
    column->addWidget(remarks_);

    auto* zHead = new QHBoxLayout;
    auto* zTitle = new QPushButton(QStringLiteral("ZMIST"));
    zTitle->setObjectName(QStringLiteral("CasevacSection"));
    zTitle->setCheckable(true);
    zTitle->setFocusPolicy(Qt::TabFocus);
    zmistCount_ = gold(QStringLiteral("(0)"));
    auto* addZ = new QPushButton(QStringLiteral("Add"));
    addZ->setFixedWidth(52);
    zHead->addWidget(zTitle);
    zHead->addWidget(zmistCount_);
    zHead->addStretch(1);
    zHead->addWidget(addZ);
    column->addLayout(zHead);
    zmistBody_ = new QWidget;
    zmistRows_ = new QVBoxLayout(zmistBody_);
    zmistRows_->setContentsMargins(0, 0, 0, 0);
    zmistBody_->hide();
    column->addWidget(zmistBody_);
    connect(zTitle, &QPushButton::toggled, zmistBody_, &QWidget::setVisible);
    connect(addZ, &QPushButton::clicked, this, [this, zTitle] {
        data_ = current();
        data_.zmist.push_back(tak::Zmist{QStringLiteral("ZMIST %1").arg(data_.zmist.size() + 1).toStdString(), {}, {}, {}, {}, {}});
        rebuildZmist();
        zTitle->setChecked(true);
        emitChanged();
    });

    auto* hTitle = new QPushButton(QStringLiteral("HLZ Brief"));
    hTitle->setObjectName(QStringLiteral("CasevacSection"));
    hTitle->setCheckable(true);
    hTitle->setFocusPolicy(Qt::TabFocus);
    column->addWidget(hTitle);
    auto* hlz = new QWidget;
    auto* hf = new QFormLayout(hlz);
    hf->setContentsMargins(0, 0, 0, 0);
    auto* zoneRow = new QHBoxLayout;
    zone_ = new QLabel(QStringLiteral("Not set"));
    auto* pick = new QPushButton(icons::icon(QStringLiteral("my_location")), QString());
    pick->setToolTip(QStringLiteral("Click the landing zone on the map"));
    auto* clearZone = new QPushButton(icons::icon(QStringLiteral("delete"), theme::kDanger, theme::kDanger, theme::kDanger), QString());
    clearZone->setToolTip(QStringLiteral("Clear the landing zone"));
    zoneRow->addWidget(zone_, 1);
    zoneRow->addWidget(pick);
    zoneRow->addWidget(clearZone);
    hf->addRow(gold(QStringLiteral("LZ Location:")), zoneRow);
    markedBy_ = new QLineEdit;
    obstacles_ = new QLineEdit;
    winds_ = new QLineEdit;
    friendlies_ = new QLineEdit;
    enemy_ = new QLineEdit;
    hlzRemarks_ = new QLineEdit;
    hf->addRow(gold(QStringLiteral("Marked By:")), markedBy_);
    hf->addRow(gold(QStringLiteral("Obstacles:")), obstacles_);
    hf->addRow(gold(QStringLiteral("Winds are from:")), winds_);
    hf->addRow(gold(QStringLiteral("Friendlies at HLZ:")), friendlies_);
    hf->addRow(gold(QStringLiteral("Enemies at HLZ:")), enemy_);
    hf->addRow(gold(QStringLiteral("Remarks:")), hlzRemarks_);
    hlz->hide();
    column->addWidget(hlz);
    connect(hTitle, &QPushButton::toggled, hlz, &QWidget::setVisible);
    connect(pick, &QPushButton::clicked, this, [this] {
        if (!pickZone) {
            return;
        }
        pickZone([this](double lat, double lon) {
            data_ = current();
            data_.zone = std::make_pair(lat, lon);
            zone_->setText(formatLocation ? formatLocation(lat, lon) : QStringLiteral("%1, %2").arg(lat).arg(lon));
            emitChanged();
        });
    });
    connect(clearZone, &QPushButton::clicked, this, [this] {
        data_ = current();
        data_.zone.reset();
        zone_->setText(QStringLiteral("Not set"));
        emitChanged();
    });

    column->addStretch(1);
    sendButton_ = new QPushButton(icons::icon(QStringLiteral("send")), QStringLiteral("Send"));
    sendButton_->setObjectName(QStringLiteral("CasevacSend"));
    sendButton_->setToolTip(QStringLiteral("Send this CASEVAC request to everyone connected"));
    column->addWidget(sendButton_);
    connect(sendButton_, &QPushButton::clicked, this, [this] {
        if (send) {
            send(current());
        }
    });

    const auto wire = [this](auto* w, auto signal) { connect(w, signal, this, [this] { emitChanged(); }); };
    for (QLineEdit* e : {callsign_, freq_, equipDetail_, markingOther_, terrainDetail_, markedBy_, obstacles_, winds_, friendlies_, enemy_, hlzRemarks_}) {
        wire(e, &QLineEdit::editingFinished);
    }
    for (QSpinBox* b : {urgent_, priority_, routine_, litter_, ambulatory_}) {
        wire(b, QOverload<int>::of(&QSpinBox::valueChanged));
    }
    for (QSpinBox* b : nationality_) {
        wire(b, QOverload<int>::of(&QSpinBox::valueChanged));
    }
    for (QCheckBox* c : {hoist_, extraction_, ventilator_, equipOther_, slope_, rough_, loose_, terrainOther_}) {
        wire(c, &QCheckBox::toggled);
    }
    connect(equipNone_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !loading_) {
            for (QCheckBox* c : {hoist_, extraction_, ventilator_, equipOther_}) {
                const QSignalBlocker quiet(c);
                c->setChecked(false);
            }
        }
        emitChanged();
    });
    connect(terrainNone_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !loading_) {
            for (QCheckBox* c : {slope_, rough_, loose_, terrainOther_}) {
                const QSignalBlocker quiet(c);
                c->setChecked(false);
            }
        }
        emitChanged();
    });
    wire(security_, QOverload<int>::of(&QComboBox::currentIndexChanged));
    wire(slopeDir_, QOverload<int>::of(&QComboBox::currentIndexChanged));
    wire(markingGroup, &QButtonGroup::idClicked);
    wire(remarks_, &QPlainTextEdit::textChanged);
}

void CasevacPane::edit(const tak::Casevac& c, bool mine) {
    loading_ = true;
    data_ = c;
    uid_ = qs(c.uid);
    title_->setText(qs(c.title));
    location_->setText(formatLocation ? formatLocation(c.lat, c.lon) : QStringLiteral("%1, %2").arg(c.lat).arg(c.lon));
    callsign_->setText(qs(c.callsignLine));
    freq_->setText(c.freq == "0.0" ? QString() : qs(c.freq));
    urgent_->setValue(c.urgent);
    priority_->setValue(c.priority);
    routine_->setValue(c.routine);
    equipNone_->setChecked(c.equipmentNone);
    hoist_->setChecked(c.hoist);
    extraction_->setChecked(c.extraction);
    ventilator_->setChecked(c.ventilator);
    equipOther_->setChecked(c.equipmentOther);
    equipDetail_->setText(qs(c.equipmentDetail));
    litter_->setValue(c.litter);
    ambulatory_->setValue(c.ambulatory);
    security_->setCurrentIndex(std::clamp(c.security, 0, 3));
    marking_[std::clamp(c.hlzMarking, 0, 4)]->setChecked(true);
    markingOther_->setText(qs(c.hlzOther));
    const int counts[] = {c.usMilitary, c.usCivilian, c.nonUsMilitary, c.nonUsCivilian, c.epw, c.child};
    for (int i = 0; i < 6; ++i) {
        nationality_[i]->setValue(counts[i]);
    }
    terrainNone_->setChecked(c.terrainNone);
    slope_->setChecked(c.terrainSlope);
    slopeDir_->setCurrentText(qs(c.terrainSlopeDir));
    rough_->setChecked(c.terrainRough);
    loose_->setChecked(c.terrainLoose);
    terrainOther_->setChecked(c.terrainOther);
    terrainDetail_->setText(qs(c.terrainOtherDetail));
    remarks_->setPlainText(qs(c.remarks));
    zone_->setText(c.zone ? (formatLocation ? formatLocation(c.zone->first, c.zone->second) : QStringLiteral("%1, %2").arg(c.zone->first).arg(c.zone->second))
                          : QStringLiteral("Not set"));
    markedBy_->setText(qs(c.markedBy));
    obstacles_->setText(c.obstacles == "None" ? QString() : qs(c.obstacles));
    winds_->setText(qs(c.windsFrom));
    friendlies_->setText(qs(c.friendlies));
    enemy_->setText(qs(c.enemy));
    hlzRemarks_->setText(qs(c.hlzRemarks));
    rebuildZmist();
    sendButton_->setText(mine ? QStringLiteral("Send") : QStringLiteral("Send Update"));
    loading_ = false;
    refreshHeaders();
}

tak::Casevac CasevacPane::current() const {
    tak::Casevac c = data_;
    c.callsignLine = callsign_->text().trimmed().toStdString();
    c.freq = freq_->text().trimmed().isEmpty() ? "0.0" : freq_->text().trimmed().toStdString();
    c.urgent = urgent_->value();
    c.priority = priority_->value();
    c.routine = routine_->value();
    c.hoist = hoist_->isChecked();
    c.extraction = extraction_->isChecked();
    c.ventilator = ventilator_->isChecked();
    c.equipmentOther = equipOther_->isChecked();
    c.equipmentDetail = equipDetail_->text().trimmed().toStdString();
    c.equipmentNone = !(c.hoist || c.extraction || c.ventilator || c.equipmentOther);
    c.litter = litter_->value();
    c.ambulatory = ambulatory_->value();
    c.security = security_->currentIndex();
    for (int i = 0; i < 5; ++i) {
        if (marking_[i]->isChecked()) {
            c.hlzMarking = i;
        }
    }
    c.hlzOther = markingOther_->text().trimmed().toStdString();
    c.usMilitary = nationality_[0]->value();
    c.usCivilian = nationality_[1]->value();
    c.nonUsMilitary = nationality_[2]->value();
    c.nonUsCivilian = nationality_[3]->value();
    c.epw = nationality_[4]->value();
    c.child = nationality_[5]->value();
    c.terrainSlope = slope_->isChecked();
    c.terrainSlopeDir = slopeDir_->currentText().toStdString();
    c.terrainRough = rough_->isChecked();
    c.terrainLoose = loose_->isChecked();
    c.terrainOther = terrainOther_->isChecked();
    c.terrainOtherDetail = terrainDetail_->text().trimmed().toStdString();
    c.terrainNone = !(c.terrainSlope || c.terrainRough || c.terrainLoose || c.terrainOther);
    c.remarks = remarks_->toPlainText().trimmed().toStdString();
    c.markedBy = markedBy_->text().trimmed().toStdString();
    c.obstacles = obstacles_->text().trimmed().isEmpty() ? "None" : obstacles_->text().trimmed().toStdString();
    c.windsFrom = winds_->text().trimmed().toStdString();
    c.friendlies = friendlies_->text().trimmed().toStdString();
    c.enemy = enemy_->text().trimmed().toStdString();
    c.hlzRemarks = hlzRemarks_->text().trimmed().toStdString();
    for (int i = 0; i < zmistRows_->count(); ++i) {
        QWidget* row = zmistRows_->itemAt(i)->widget();
        if (row == nullptr || static_cast<std::size_t>(i) >= c.zmist.size()) {
            continue;
        }
        const auto fields = row->findChildren<QLineEdit*>();
        if (fields.size() == 5) {
            c.zmist[static_cast<std::size_t>(i)].z = fields[0]->text().toStdString();
            c.zmist[static_cast<std::size_t>(i)].m = fields[1]->text().toStdString();
            c.zmist[static_cast<std::size_t>(i)].i = fields[2]->text().toStdString();
            c.zmist[static_cast<std::size_t>(i)].s = fields[3]->text().toStdString();
            c.zmist[static_cast<std::size_t>(i)].t = fields[4]->text().toStdString();
        }
    }
    return c;
}

void CasevacPane::refreshHeaders() {
    const tak::Casevac c = current();
    const int precedence = c.urgent + c.priority + c.routine;
    precedenceHeader_->setText(precedence == 0 ? QStringLiteral("Patients by Precedence")
                                               : QStringLiteral("A-%1  B-%2  C-%3").arg(c.urgent).arg(c.priority).arg(c.routine));
    QStringList equipment;
    if (c.hoist) equipment << QStringLiteral("B - Hoist");
    if (c.extraction) equipment << QStringLiteral("C - Extraction");
    if (c.ventilator) equipment << QStringLiteral("D - Ventilator");
    if (c.equipmentOther) equipment << (c.equipmentDetail.empty() ? QStringLiteral("Other") : qs(c.equipmentDetail));
    equipmentHeader_->setText(equipment.isEmpty() ? QStringLiteral("A - None") : equipment.join(QStringLiteral(", ")));
    typeHeader_->setText(c.litter + c.ambulatory == 0 ? QStringLiteral("Patients by Type")
                                                      : QStringLiteral("L-%1  A-%2").arg(c.litter).arg(c.ambulatory));
    markingHeader_->setText(c.hlzMarking == 4 && !c.hlzOther.empty() ? QStringLiteral("E - %1").arg(qs(c.hlzOther))
                                                                    : QString::fromLatin1(tak::markingLabel(c.hlzMarking).data()));
    const int nations = c.usMilitary + c.usCivilian + c.nonUsMilitary + c.nonUsCivilian + c.epw + c.child;
    nationalityHeader_->setText(nations == 0 ? QStringLiteral("Patients by Nationality")
                                             : QStringLiteral("A-%1 B-%2 C-%3 D-%4 E-%5 F-%6")
                                                   .arg(c.usMilitary)
                                                   .arg(c.usCivilian)
                                                   .arg(c.nonUsMilitary)
                                                   .arg(c.nonUsCivilian)
                                                   .arg(c.epw)
                                                   .arg(c.child));
    QStringList terrain;
    if (c.terrainSlope) terrain << QStringLiteral("Slope %1").arg(qs(c.terrainSlopeDir));
    if (c.terrainRough) terrain << QStringLiteral("Rough");
    if (c.terrainLoose) terrain << QStringLiteral("Loose");
    if (c.terrainOther) terrain << (c.terrainOtherDetail.empty() ? QStringLiteral("Other") : qs(c.terrainOtherDetail));
    terrainHeader_->setText(terrain.isEmpty() ? QStringLiteral("None") : terrain.join(QStringLiteral(", ")));
    zmistCount_->setText(QStringLiteral("(%1)").arg(c.zmist.size()));
}

void CasevacPane::emitChanged() {
    if (loading_) {
        return;
    }
    refreshHeaders();
    data_ = current();
    if (changed) {
        changed(data_);
    }
}

void CasevacPane::rebuildZmist() {
    while (QLayoutItem* item = zmistRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    for (std::size_t n = 0; n < data_.zmist.size(); ++n) {
        const tak::Zmist& z = data_.zmist[n];
        auto* row = new QWidget;
        auto* f = new QFormLayout(row);
        f->setContentsMargins(0, 4, 0, 4);
        auto* head = new QHBoxLayout;
        head->addWidget(gold(qs(z.title)));
        head->addStretch(1);
        auto* remove = new QPushButton(icons::icon(QStringLiteral("delete"), theme::kDanger, theme::kDanger, theme::kDanger), QString());
        remove->setToolTip(QStringLiteral("Remove this ZMIST"));
        head->addWidget(remove);
        f->addRow(head);
        const std::pair<const char*, const std::string*> fields[] = {
            {"Z - Zap number", &z.z}, {"M - Mechanism of injury", &z.m}, {"I - Injury sustained", &z.i},
            {"S - Symptoms and signs", &z.s}, {"T - Treatment given", &z.t}};
        for (const auto& [label, value] : fields) {
            auto* edit = new QLineEdit(qs(*value));
            connect(edit, &QLineEdit::editingFinished, this, [this] { emitChanged(); });
            f->addRow(gold(QString::fromLatin1(label)), edit);
        }
        connect(remove, &QPushButton::clicked, this, [this, n] {
            data_ = current();
            if (n < data_.zmist.size()) {
                data_.zmist.erase(data_.zmist.begin() + static_cast<std::ptrdiff_t>(n));
            }
            rebuildZmist();
            emitChanged();
        });
        zmistRows_->addWidget(row);
    }
    zmistCount_->setText(QStringLiteral("(%1)").arg(data_.zmist.size()));
}

}  // namespace sa::app
