#pragma once

#include <QWidget>

#include <cstdint>
#include <functional>

class QVBoxLayout;
class QLabel;

namespace sa::app {

class GisDocument;
class GisMap;

class GisLayerList : public QWidget {
    Q_OBJECT

public:
    GisLayerList(GisDocument* document, GisMap* map, QWidget* parent = nullptr);

    std::function<void(std::uint64_t id, const QPoint& globalPos)> onContextMenu;
    std::function<void(std::uint64_t id)> onOpen;

    void rebuild();

private:
    GisDocument* document_;
    GisMap* map_;
    QVBoxLayout* rows_ = nullptr;
    QLabel* empty_ = nullptr;
};

}
