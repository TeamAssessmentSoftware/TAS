#pragma once

#include <QWidget>

#include <cstdint>
#include <functional>

class QLabel;
class QFormLayout;
class QVBoxLayout;

namespace sa::app {

class GisDocument;
struct GisLayer;

class ItemPane : public QWidget {
    Q_OBJECT

public:
    explicit ItemPane(GisDocument* document, QWidget* parent = nullptr);

    void showFeature(std::uint64_t layer, std::size_t feature);
    void follow();

    std::function<void(std::uint64_t layer, std::size_t feature)> onZoom;
    std::function<void()> onEditVertices;
    bool metric = false;

private:
    void rebuild();
    void setValue(std::size_t field, const QString& text);
    GisLayer* layer() const;

    GisDocument* document_;
    std::uint64_t layer_ = 0;
    std::size_t feature_ = 0;
    bool writing_ = false;
    QLabel* title_ = nullptr;
    QLabel* detail_ = nullptr;
    QWidget* formHost_ = nullptr;
    QFormLayout* form_ = nullptr;
    QLabel* photo_ = nullptr;
    QWidget* actions_ = nullptr;
    QLabel* empty_ = nullptr;
};

}
