#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "TacticalMarkers.h"

class QButtonGroup;
class QComboBox;
class QLineEdit;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

class PointDropperPane : public QWidget {
    Q_OBJECT

public:
    struct Dropped {
        std::uint64_t layer = 0;
        std::size_t index = 0;
        QString name;
        QString where;
        tactical::Affiliation affiliation = tactical::Affiliation::Unknown;
    };

    explicit PointDropperPane(QWidget* parent = nullptr);

    tactical::Affiliation affiliation() const { return affiliation_; }
    void setAffiliation(tactical::Affiliation affiliation);
    QString nextName(tactical::Affiliation affiliation);
    void addRecent(const Dropped& dropped);
    void removeRecent(std::uint64_t layer, std::size_t index);
    void clearRecent();

    std::function<void(double lat, double lon)> dropAt;
    std::function<std::optional<std::pair<double, double>>(const QString& text)> parse;
    std::function<void(const Dropped&)> edit;
    std::function<void(const Dropped&)> remove;

private:
    void rebuildRecent();

    tactical::Affiliation affiliation_ = tactical::Affiliation::Hostile;
    QButtonGroup* palette_ = nullptr;
    QComboBox* set_ = nullptr;
    QLineEdit* prefix_ = nullptr;
    QSpinBox* index_ = nullptr;
    QWidget* location_ = nullptr;
    QLineEdit* coordinate_ = nullptr;
    QToolButton* expand_ = nullptr;
    QVBoxLayout* recentRows_ = nullptr;
    std::vector<Dropped> recent_;
};

}  // namespace sa::app
