#pragma once

#include <QWidget>

#include <functional>
#include <vector>

#include "GisInteractions.h"

class QLabel;
class QTreeWidget;

namespace sa::app {

class GisDocument;

class IdentifyPane : public QWidget {
    Q_OBJECT

public:
    explicit IdentifyPane(GisDocument* document, QWidget* parent = nullptr);

    void show(const map::GeoPoint& at, const std::vector<Hit>& hits, bool metric);

    std::function<void(std::uint64_t layer, std::size_t feature)> onZoom;

private:
    GisDocument* document_;
    QLabel* where_ = nullptr;
    QTreeWidget* tree_ = nullptr;
};

}
