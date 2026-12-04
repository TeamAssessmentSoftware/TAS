#pragma once

#include <QDialog>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;

namespace sa::app {

struct GisLayer;

struct CatalogEntry {
    QString id;
    QString name;
    QString type;
    QString category;
    QString description;
    QString templateUrl;
    int minZoom = 0;
    int maxZoom = 19;
    bool best = false;
    bool overlay = false;
};

const std::vector<CatalogEntry>& imageryCatalog();

std::optional<GisLayer> layerForEntry(const CatalogEntry& entry, QString* error = nullptr);

class ImageryCatalog : public QDialog {
    Q_OBJECT

public:
    explicit ImageryCatalog(QWidget* parent = nullptr);

    std::function<void(const CatalogEntry&)> onAdd;

private:
    void refill();
    void addCurrent();

    QLineEdit* search_ = nullptr;
    QComboBox* type_ = nullptr;
    QComboBox* category_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* count_ = nullptr;
};

}
