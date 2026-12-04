#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <utility>

class QTimer;
class QVBoxLayout;

namespace sa::app {

class GisDocument;
struct GisLayer;

class OverlayItems : public QWidget {
    Q_OBJECT

public:
    OverlayItems(GisDocument* document, QWidget* parent = nullptr);

    std::function<void(std::uint64_t layer, std::size_t index)> open;
    std::function<std::optional<std::pair<double, double>>()> self;
    std::function<bool()> metric;

    void refreshSoon();

protected:
    void showEvent(QShowEvent* e) override;

private:
    enum class Category { Team, Markers, Shapes, RangeBearing };
    void rebuild();
    std::optional<Category> categoryOf(const GisLayer& layer) const;

    GisDocument* document_;
    QVBoxLayout* rows_ = nullptr;
    QTimer* timer_ = nullptr;
    std::set<int> expanded_;
};

}  // namespace sa::app
