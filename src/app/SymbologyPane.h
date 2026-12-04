#pragma once

#include <QWidget>

#include <cstdint>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QVBoxLayout;

namespace sa::app {

class GisDocument;
class GisMap;

class ColourButton;

class SymbologyPane : public QWidget {
    Q_OBJECT

public:
    SymbologyPane(GisDocument* document, GisMap* map, QWidget* parent = nullptr);

    void showLayer(std::uint64_t id);

private:
    void load();
    void apply(bool reclassify);
    void refreshVisibility();
    void rebuildLegend();

    GisDocument* document_;
    GisMap* map_;
    std::uint64_t layer_ = 0;
    bool loading_ = false;

    QLabel* title_ = nullptr;
    QComboBox* renderer_ = nullptr;
    ColourButton* fill_ = nullptr;
    ColourButton* stroke_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* size_ = nullptr;
    QComboBox* shape_ = nullptr;
    QSlider* fillAlpha_ = nullptr;
    QComboBox* field_ = nullptr;
    QComboBox* ramp_ = nullptr;
    QComboBox* method_ = nullptr;
    QSpinBox* classes_ = nullptr;
    QWidget* classOptions_ = nullptr;
    QWidget* fieldRow_ = nullptr;
    QWidget* shapeRow_ = nullptr;
    QWidget* sizeRow_ = nullptr;
    QWidget* fillRow_ = nullptr;
    QWidget* rampRow_ = nullptr;
    QVBoxLayout* legend_ = nullptr;
    QComboBox* labelField_ = nullptr;
    QSpinBox* labelSize_ = nullptr;
    ColourButton* labelColour_ = nullptr;
    QCheckBox* labelHalo_ = nullptr;
    QSlider* opacity_ = nullptr;
};

}
