#pragma once

#include <QAbstractTableModel>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QSortFilterProxyModel;
class QTableView;
class QToolButton;

namespace sa::app {

class GisDocument;
struct GisLayer;

class AttributeModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit AttributeModel(GisDocument* document, QObject* parent = nullptr);

    void setLayer(std::uint64_t id);
    std::uint64_t layerId() const { return layer_; }
    void setRows(std::vector<std::size_t> rows);
    void showAll();
    std::size_t featureAt(int row) const;
    int rowOf(std::size_t feature) const;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    void reset();

private:
    GisLayer* layer() const;

    GisDocument* document_;
    std::uint64_t layer_ = 0;
    std::vector<std::size_t> rows_;
    bool filtered_ = false;
};

class AttributeTable : public QWidget {
    Q_OBJECT

public:
    explicit AttributeTable(GisDocument* document, QWidget* parent = nullptr);

    void showLayer(std::uint64_t id);
    std::uint64_t layerId() const;

    std::function<void(std::uint64_t id, bool selectedOnly)> onZoom;
    std::function<void(const QString& line)> onMessage;
    std::function<void(std::uint64_t id)> onExport;
    std::function<void(std::uint64_t id)> onStatistics;
    std::function<void(std::uint64_t id)> onCalculate;

private:
    void refreshLayers();
    void refreshCount();
    void pullSelection();
    void pushSelection();
    void applyFilter();
    void addField();
    void deleteSelected();

    GisDocument* document_;
    AttributeModel* model_ = nullptr;
    QSortFilterProxyModel* proxy_ = nullptr;
    QComboBox* layers_ = nullptr;
    QTableView* view_ = nullptr;
    QLabel* count_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QToolButton* selectedOnly_ = nullptr;
    QToolButton* delete_ = nullptr;
    bool syncing_ = false;
};

}
