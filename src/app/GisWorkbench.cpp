#include "GisWorkbench.h"
#include "Hashtags.h"
#include "Product.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <numbers>

#include "AttributeTable.h"
#include "CoordinatePane.h"
#include "GeoprocessingPane.h"
#include "GisDocument.h"
#include "PrintLayout.h"
#include "GisLayerList.h"
#include "GisMap.h"
#include "GlobeView.h"
#include "IdentifyPane.h"
#include "ItemPane.h"
#include "Icons.h"
#include "Ribbon.h"
#include "SymbologyPane.h"
#include "Theme.h"
#include "WorkbenchKit.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Measure.h"
#include "sa/gis/Analysis.h"
#include "sa/gis/Geoprocess.h"
#include "sa/gis/VectorIO.h"

namespace sa::app {
namespace {

constexpr int kProjectVersion = 1;
constexpr int kLineOfSightSamples = 600;


QString vectorFilter() {
    QStringList all;
    QStringList each;
    for (const gis::VectorFormat& f : gis::vectorFormats()) {
        QStringList globs;
        for (const std::string& e : f.extensions) {
            globs << QStringLiteral("*.") + QString::fromStdString(e);
        }
        all << globs;
        each << QStringLiteral("%1 (%2)").arg(QString::fromStdString(f.name), globs.join(QLatin1Char(' ')));
    }
    return QStringLiteral("GIS data (%1);;%2;;All files (*)").arg(all.join(QLatin1Char(' ')), each.join(QStringLiteral(";;")));
}

[[maybe_unused]] map::Rgba rgbaOf(const QColor& c) {
    return map::Rgba{static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()),
                     static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())};
}


}

GisWorkbench::GisWorkbench(GlobeView* globe, QWidget* window, WorkbenchHost host, QObject* parent)
    : QObject(parent), globe_(globe), window_(window), host_(std::move(host)) {
    document_ = new GisDocument(this);
    map_ = new GisMap(document_, globe_, this);
    layerList_ = new GisLayerList(document_, map_);
    table_ = new AttributeTable(document_);
    symbology_ = new SymbologyPane(document_, map_);
    tools_ = new GeoprocessingPane(document_);
    identify_ = new IdentifyPane(document_);
    coordinates_ = new CoordinatePane;
    items_ = new ItemPane(document_);
    items_->onZoom = [this](std::uint64_t layer, std::size_t feature) {
        GisLayer* l = document_->layer(layer);
        if (l != nullptr && feature < l->data.features.size()) {
            const gis::Bounds b = gis::boundsOf(l->data.features[feature].geometry);
            globe_->frameBox(GlobeView::GroundBox{b.south, b.west, b.north, b.east});
        }
    };
    items_->onEditVertices = [this] {
        actEditVertices->setChecked(true);
        actEditVertices->trigger();
        actEditVertices->setChecked(true);
    };
    network_ = new QNetworkAccessManager(this);
    bookmarks_ = new QMenu(QStringLiteral("Bookmarks"));

    layerList_->onContextMenu = [this](std::uint64_t id, const QPoint& at) { layerMenu(id, at); };
    layerList_->onOpen = [this](std::uint64_t id) {
        symbology_->showLayer(id);
        host_.openTask(symbology_);
    };
    table_->onZoom = [this](std::uint64_t id, bool selected) { zoomToLayer(id, selected); };
    table_->onMessage = host_.notify;
    table_->onExport = [this](std::uint64_t id) { exportLayer(id); };
    table_->onStatistics = [this](std::uint64_t id) { showStatistics(id); };
    table_->onCalculate = [this](std::uint64_t id) { calculateField(id); };
    tools_->engine = &globe_->engine();
    tools_->viewBounds = [this] { return viewBounds(); };
    tools_->pickPoint = [this](const QString& prompt, std::function<void(const gis::Coord&)> done) {
        pickPoint(prompt, std::move(done));
    };
    tools_->onDone = [this](const ToolSpec& tool, ToolOutput out) { toolDone(tool, std::move(out)); };
    identify_->onZoom = [this](std::uint64_t layer, std::size_t feature) {
        GisLayer* l = document_->layer(layer);
        if (l != nullptr && feature < l->data.features.size()) {
            const gis::Bounds b = gis::boundsOf(l->data.features[feature].geometry);
            globe_->frameBox(GlobeView::GroundBox{b.south, b.west, b.north, b.east});
        }
    };
    coordinates_->pickPoint = [this](const QString& prompt, std::function<void(const gis::Coord&)> done) {
        pickPoint(prompt, std::move(done));
    };
    coordinates_->goTo = [this](double lat, double lon) { globe_->goTo(lat, lon); };
    coordinates_->addPoint = [this](double lat, double lon, const QString& name) { addPoint(lat, lon, name); };

    connect(document_, &GisDocument::selectionChanged, this, &GisWorkbench::refreshActions);
    connect(document_, &GisDocument::layersChanged, this, &GisWorkbench::refreshActions);
    connect(globe_, &GlobeView::toolChanged, this, [this](MapTool tool) {
        if (tool == MapTool::Custom) {
            return;
        }
        for (QAction* a : {actIdentify, actSelect, actLineOfSight, actEditVertices, actRoute}) {
            if (a != nullptr) {


                a->setChecked(false);
            }
        }
        for (auto& [kind, a] : actDraw) {
            a->setChecked(false);
        }
    });
    loadBookmarks(QJsonDocument::fromJson(QSettings().value(QStringLiteral("gis/bookmarks")).toByteArray()).array());
}

GisWorkbench::~GisWorkbench() {
    delete bookmarks_;
}

void GisWorkbench::buildActions() {
    actIdentify = makeAction(this, QStringLiteral("&Identify"), "info", QStringLiteral("Identify"),
                             QStringLiteral("Click a feature to read its attributes"), QStringLiteral("Ctrl+I"));
    actIdentify->setCheckable(true);
    connect(actIdentify, &QAction::triggered, this, [this] {
        host_.openTask(identify_);
        arm(actIdentify, std::make_shared<IdentifyInteraction>(document_, globe_, [this](const map::GeoPoint& at, std::vector<Hit> hits) {
                identify_->show(at, hits, globe_->metricUnits());
                host_.openTask(identify_);
            }));
    });
    actSelect = makeAction(this, QStringLiteral("&Select"), "arrow_selector_tool", QStringLiteral("Select"),
                           QStringLiteral("Select features: click one or drag a box; Shift adds, Ctrl toggles"),
                           QStringLiteral("S"));
    actSelect->setCheckable(true);
    connect(actSelect, &QAction::triggered, this,
            [this] { arm(actSelect, std::make_shared<SelectInteraction>(document_, globe_)); });
    actClearSelection = makeAction(this, QStringLiteral("&Clear Selection"), "deselect", QStringLiteral("Clear"),
                                   QStringLiteral("Clear the selection in every layer"), QStringLiteral("Ctrl+Shift+X"));
    connect(actClearSelection, &QAction::triggered, document_, &GisDocument::clearSelections);
    actZoomSelection = makeAction(this, QStringLiteral("&Zoom to Selection"), "zoom_out_map", QStringLiteral("Zoom To"),
                                  QStringLiteral("Zoom to the selected features"));
    connect(actZoomSelection, &QAction::triggered, this, [this] {
        gis::Bounds b;
        for (const GisLayer* l : document_->topFirst()) {
            for (std::size_t i : l->selection) {
                if (i < l->data.features.size()) {
                    b.include(gis::boundsOf(l->data.features[i].geometry));
                }
            }
        }
        if (b.valid()) {
            globe_->frameBox(GlobeView::GroundBox{b.south, b.west, b.north, b.east});
        }
    });
    actDeleteSelected = makeAction(this, QStringLiteral("&Delete Selected"), "delete", QStringLiteral("Delete"),
                                   QStringLiteral("Delete the selected features from drawn items"), QStringLiteral("Del"));
    connect(actDeleteSelected, &QAction::triggered, this, [this] {
        for (GisLayer* l : document_->topFirst()) {
            if (!l->editable || l->selection.empty()) {
                continue;
            }
            std::vector<gis::Feature> kept;
            for (std::size_t i = 0; i < l->data.features.size(); ++i) {
                if (!l->selected(i)) {
                    kept.push_back(std::move(l->data.features[i]));
                }
            }
            l->data.features = std::move(kept);
            l->selection.clear();
            document_->touch(l->id);
            emit document_->selectionChanged(l->id);
        }
    });

    actEditVertices = makeAction(this, QStringLiteral("Edit &Vertices"), "edit", QStringLiteral("Edit Vertices"),
                                 QStringLiteral("Move, add and remove the corners of the selected feature"),
                                 QStringLiteral("Ctrl+Shift+W"));
    actEditVertices->setCheckable(true);
    connect(actEditVertices, &QAction::triggered, this, [this] {
        for (GisLayer* l : document_->topFirst()) {
            if (l->selection.size() == 1 && !l->isRaster()) {
                arm(actEditVertices, std::make_shared<EditVerticesInteraction>(document_, globe_, l->id, l->selection.front()));
                return;
            }
        }
        actEditVertices->setChecked(false);
        host_.notify(QStringLiteral("Select one feature to edit its vertices."));
    });
    actAddData = makeAction(this, QStringLiteral("&Add Data…"), "file_open", QStringLiteral("Add Data"),
                            QStringLiteral("Open GeoJSON, KML/KMZ, GPX, Shapefile, GeoPackage, CSV, FlatGeobuf and more"),
                            QStringLiteral("Ctrl+Shift+O"));
    connect(actAddData, &QAction::triggered, this, &GisWorkbench::chooseAndOpen);
    actAddUrl = makeAction(this, QStringLiteral("Add Data from &URL…"), "language", QStringLiteral("From URL"),
                           QStringLiteral("Open GeoJSON, KML or GPX from a web address"));
    connect(actAddUrl, &QAction::triggered, this, &GisWorkbench::addFromUrl);
    actPaste = makeAction(this, QStringLiteral("&Paste Features"), "content_paste", QStringLiteral("Paste"),
                          QStringLiteral("Add GeoJSON, KML, GPX or coordinates from the clipboard"),
                          QStringLiteral("Ctrl+Shift+V"));
    connect(actPaste, &QAction::triggered, this, &GisWorkbench::pasteFeatures);
    actAddXyz = makeAction(this, QStringLiteral("Add &Tile Layer…"), "grid_on", QStringLiteral("XYZ Tiles"),
                           QStringLiteral("Add a {z}/{x}/{y} tile service over the basemap"));
    connect(actAddXyz, &QAction::triggered, this, &GisWorkbench::addXyz);
    actAddWms = makeAction(this, QStringLiteral("Add &WMS…"), "language", QStringLiteral("WMS"),
                           QStringLiteral("Add layers from an OGC Web Map Service"));
    connect(actAddWms, &QAction::triggered, this, &GisWorkbench::addWms);
    actExportLayer = makeAction(this, QStringLiteral("&Export Layer…"), "upload_file", QStringLiteral("Export Layer"),
                                QStringLiteral("Save the layer in the Contents pane to a file"), QStringLiteral("Ctrl+E"));
    connect(actExportLayer, &QAction::triggered, this, [this] {
        if (document_->active() != 0) {
            exportLayer(document_->active());
        } else {
            host_.notify(QStringLiteral("Choose a layer in Contents to export."));
        }
    });
    actExportImage = makeAction(this, QStringLiteral("Export Map &Image…"), "photo_camera", QStringLiteral("Map Image"),
                                QStringLiteral("Save the map as it is shown, as PNG or JPEG"), QStringLiteral("Ctrl+Shift+S"));
    connect(actExportImage, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getSaveFileName(window_, QStringLiteral("Export Map Image"),
                                                          QDir::home().filePath(QStringLiteral("map.png")),
                                                          QStringLiteral("PNG image (*.png);;JPEG image (*.jpg)"));
        if (!path.isEmpty() && exportImage(path)) {
            host_.notify(QStringLiteral("Saved the map to %1").arg(QDir::toNativeSeparators(path)));
        }
    });
    actPrintLayout = makeAction(this, QStringLiteral("&Print Layout…"), "print", QStringLiteral("Print Layout"),
                                QStringLiteral("Lay the map out on a page with a title, legend, scale bar and north arrow, and save it as PDF"),
                                QStringLiteral("Ctrl+P"));
    connect(actPrintLayout, &QAction::triggered, this, [this] {
        showPrintDialog(window_, globe_, document_, map_, [this](const QString& line) { host_.notify(line); });
    });
    actNewProject = makeAction(this, QStringLiteral("&New Project"), "note_add", QStringLiteral("New"),
                               QStringLiteral("Start an empty project"), QStringLiteral("Ctrl+N"));
    connect(actNewProject, &QAction::triggered, this, &GisWorkbench::newProject);
    actOpenProject = makeAction(this, QStringLiteral("&Open Project…"), "folder_open", QStringLiteral("Open"),
                                QStringLiteral("Open a project"), QStringLiteral("Ctrl+Shift+P"));
    connect(actOpenProject, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(window_, QStringLiteral("Open Project"), QDir::homePath(),
                                                          QStringLiteral("Project (*" SA_PROJECT_SUFFIX ");;All files (*)"));
        if (!path.isEmpty()) {
            openProject(path);
        }
    });
    actSaveProject = makeAction(this, QStringLiteral("&Save Project"), "save", QStringLiteral("Save"),
                                QStringLiteral("Save the project: layers, styles, view and bookmarks"), QStringLiteral("Ctrl+S"));
    actSaveProjectAs = makeAction(this, QStringLiteral("Save Project &As…"), "save_as", QStringLiteral("Save As"),
                                  QStringLiteral("Save the project under a new name"));
    const auto saveAs = [this] {
        const QString path = QFileDialog::getSaveFileName(
            window_, QStringLiteral("Save Project"),
            projectPath_.isEmpty() ? QDir::home().filePath(QStringLiteral("Untitled" SA_PROJECT_SUFFIX)) : projectPath_,
            QStringLiteral("Project (*" SA_PROJECT_SUFFIX ")"));
        if (!path.isEmpty()) {
            saveProject(path);
        }
    };
    connect(actSaveProject, &QAction::triggered, this, [this, saveAs] {
        if (projectPath_.isEmpty()) {
            saveAs();
        } else {
            saveProject(projectPath_);
        }
    });
    connect(actSaveProjectAs, &QAction::triggered, this, saveAs);

    actAttributeTable = makeAction(this, QStringLiteral("&Attribute Table"), "table", QStringLiteral("Attribute Table"),
                                   QStringLiteral("The fields of every feature in a layer"), QStringLiteral("Ctrl+T"));
    connect(actAttributeTable, &QAction::triggered, this, [this] {
        if (document_->active() != 0) {
            table_->showLayer(document_->active());
        }
        host_.showBottom(table_);
    });
    actSymbology = makeAction(this, QStringLiteral("S&ymbology"), "palette", QStringLiteral("Symbology"),
                              QStringLiteral("How the layer is drawn: colors, classes and labels"), QStringLiteral("Ctrl+Y"));
    connect(actSymbology, &QAction::triggered, this, [this] {
        symbology_->showLayer(document_->active());
        host_.openTask(symbology_);
    });
    actTools = makeAction(this, QStringLiteral("&Geoprocessing Tools"), "construction", QStringLiteral("Tools"),
                          QStringLiteral("Every analysis tool, searchable"), QStringLiteral("Ctrl+Shift+T"));
    connect(actTools, &QAction::triggered, this, [this] {
        tools_->showList();
        host_.openTask(tools_);
    });
    actCoordinates = makeAction(this, QStringLiteral("&Convert Coordinates"), "my_location", QStringLiteral("Coordinates"),
                                QStringLiteral("A point in DD, DMS, DDM, UTM, MGRS and any coordinate system"),
                                QStringLiteral("Ctrl+Shift+C"));
    connect(actCoordinates, &QAction::triggered, this, [this] { host_.openTask(coordinates_); });
    actLineOfSight = makeAction(this, QStringLiteral("&Line of Sight"), "visibility", QStringLiteral("Line of Sight"),
                                QStringLiteral("Can one point see another? Click the observer, then the target"),
                                QStringLiteral("Ctrl+Shift+L"));
    actLineOfSight->setCheckable(true);
    connect(actLineOfSight, &QAction::triggered, this, [this] {
        arm(actLineOfSight, std::make_shared<TwoPointInteraction>(
                                globe_, QStringLiteral("Line of Sight: click the observer"),
                                QStringLiteral("Line of Sight: click the target"),
                                [this](const gis::Coord& a, const gis::Coord& b) { lineOfSight(a, b); }));
    });
    actClearGraphics = makeAction(this, QStringLiteral("Clear &Graphics"), "layers_clear", QStringLiteral("Clear Sightlines"),
                                  QStringLiteral("Take lines of sight and other analysis graphics off the map"));
    connect(actClearGraphics, &QAction::triggered, this, [this] {
        graphics_.clear();
        globe_->engine().setOverlayPolylines({});
        globe_->update();
    });
    actAddBookmark = makeAction(this, QStringLiteral("&Add Bookmark…"), "bookmark_add", QStringLiteral("Bookmark"),
                                QStringLiteral("Remember this view by name"), QStringLiteral("Ctrl+B"));
    connect(actAddBookmark, &QAction::triggered, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(window_, QStringLiteral("Add Bookmark"), QStringLiteral("Name"),
                                                   QLineEdit::Normal,
                                                   QStringLiteral("View %1").arg(bookmarkList_.size() + 1), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty()) {
            return;
        }
        bookmarkList_.push_back(Bookmark{name, globe_->centreLat(), globe_->centreLon(), globe_->rangeM(),
                                         globe_->headingDeg(), globe_->pitchDeg()});
        refreshBookmarks();
    });

    struct DrawSpec {
        DrawKind kind;
        const char* icon;
        QString shortcut;
        QString tip;
    };
    const std::vector<DrawSpec> draws{
        {DrawKind::Point, "add_location_alt", QStringLiteral("Alt+1"), QStringLiteral("Place a marker")},
        {DrawKind::Line, "polyline", QStringLiteral("Alt+2"), QStringLiteral("Draw a line, a click at each bend")},
        {DrawKind::Polygon, "pentagon", QStringLiteral("Alt+3"), QStringLiteral("Draw an area, a click at each corner")},
        {DrawKind::Rectangle, "rectangle", QStringLiteral("Alt+4"), QStringLiteral("Draw a box from corner to corner")},
        {DrawKind::Circle, "circle", QStringLiteral("Alt+5"), QStringLiteral("Draw a circle from its center")},
        {DrawKind::Freehand, "gesture", QStringLiteral("Alt+6"), QStringLiteral("Draw a line by dragging")},
        {DrawKind::FreehandArea, "draw", QStringLiteral("Alt+7"), QStringLiteral("Draw an area by dragging")},
        {DrawKind::RangeRings, "adjust", QStringLiteral("Alt+8"), QStringLiteral("Rings at set distances around a point")},
        {DrawKind::BearingLine, "north", QStringLiteral("Alt+9"), QStringLiteral("A line with its true bearing and length")},
        {DrawKind::Sector, "donut_small", QString(), QStringLiteral("A wedge between two bearings")},
    };
    for (const DrawSpec& d : draws) {
        QAction* a = makeAction(this, drawKindName(d.kind), d.icon, drawKindName(d.kind), d.tip, d.shortcut);
        a->setCheckable(true);
        const DrawKind kind = d.kind;
        connect(a, &QAction::triggered, this, [this, a, kind] {
            arm(a, std::make_shared<DrawInteraction>(globe_, kind, [this](DrawKind k, gis::Geometry g, double m) {
                    drawn(k, std::move(g), m);
                }));
        });
        actDraw[d.kind] = a;
    }

    buildFieldActions();

    struct Quick {
        const char* id;
        const char* icon;
        QString name;
    };
    for (const Quick& q : std::initializer_list<Quick>{
             {"buffer", "adjust", QStringLiteral("Buffer")},
             {"clip", "content_cut", QStringLiteral("Clip")},
             {"dissolve", "merge", QStringLiteral("Dissolve")},
             {"intersect", "join_inner", QStringLiteral("Intersect")},
             {"spatialjoin", "hub", QStringLiteral("Spatial Join")},
             {"contours", "waves", QStringLiteral("Contours")},
             {"hillshade", "landslide", QStringLiteral("Hillshade")},
             {"slope", "trending_up", QStringLiteral("Slope")},
             {"aspect", "explore", QStringLiteral("Aspect")},
             {"tint", "gradient", QStringLiteral("Elevation Tint")},
             {"zonal", "bar_chart", QStringLiteral("Zonal Stats")},
             {"cutfill", "stack", QStringLiteral("Cut and Fill")},
             {"density", "heat", QStringLiteral("Heat Map")},
             {"idw", "blur_on", QStringLiteral("Interpolate")},
             {"grid", "grid_view", QStringLiteral("Grid")},
             {"rings", "adjust", QStringLiteral("Range Rings")},
             {"selattr", "filter_alt", QStringLiteral("By Attributes")},
             {"selloc", "ads_click", QStringLiteral("By Location")},
             {"convexhull", "pentagon", QStringLiteral("Convex Hull")},
             {"thiessen", "hexagon", QStringLiteral("Thiessen")},
             {"summary", "query_stats", QStringLiteral("Statistics")},
         }) {
        const ToolSpec* spec = findTool(QString::fromLatin1(q.id));
        QAction* a = makeAction(this, q.name, q.icon, q.name, spec != nullptr ? spec->description : q.name);
        const QString id = QString::fromLatin1(q.id);
        connect(a, &QAction::triggered, this, [this, id] {
            tools_->openTool(id);
            host_.openTask(tools_);
        });
        actQuick[id] = a;
    }
    refreshActions();
    refreshBookmarks();
}

void GisWorkbench::fillDrawTab(Ribbon* ribbon) {
    RibbonGroup* features = ribbon->addGroup(QStringLiteral("Features"));
    features->add(actDraw[DrawKind::Point]);
    features->add(actDraw[DrawKind::Line]);
    features->add(actDraw[DrawKind::Polygon]);
    features->add(actRoute);
    RibbonGroup* shapes = ribbon->addGroup(QStringLiteral("Shapes"));
    shapes->add(actDraw[DrawKind::Rectangle]);
    shapes->add(actDraw[DrawKind::Circle]);
    shapes->add(actDraw[DrawKind::Buffer]);
    shapes->add(actDraw[DrawKind::Freehand]);
    shapes->add(actDraw[DrawKind::FreehandArea]);
    shapes->add(actDraw[DrawKind::Highlight]);
    RibbonGroup* colour = ribbon->addGroup(QStringLiteral("Style"));
    colour->addMenu(QStringLiteral("Color"), QStringLiteral("palette"), QStringLiteral("The color new items are drawn in"),
                    colourMenu());
    colour->add(actNewLayer);
    RibbonGroup* edit = ribbon->addGroup(QStringLiteral("Edit"));
    edit->add(actSelect);
    edit->add(actProperties);
    edit->add(actEditVertices);
    edit->add(actDeleteSelected);
}

QMenu* GisWorkbench::colourMenu() {
    if (colours_ != nullptr) {
        return colours_;
    }
    auto* palette = new QMenu(QStringLiteral("Color"), window_);
    colours_ = palette;
    auto* group = new QActionGroup(palette);
    const QString current = QSettings().value(QStringLiteral("draw/colour"), QStringLiteral("#EF4444")).toString();
    for (const auto& [name, hex] : std::initializer_list<std::pair<const char*, const char*>>{
             {"Orange", "#F97316"}, {"Red", "#EF4444"}, {"Yellow", "#FACC15"}, {"Green", "#22C55E"},
             {"Cyan", "#22D3EE"}, {"Blue", "#3B82F6"}, {"Purple", "#A855F7"}, {"Pink", "#EC4899"},
             {"White", "#F2F3F5"}, {"Black", "#111111"}}) {
        QPixmap chip(16, 16);
        chip.fill(Qt::transparent);
        QPainter p(&chip);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(QString::fromLatin1(hex)));
        p.setPen(QPen(theme::kBorder, 1));
        p.drawEllipse(QRectF(1.5, 1.5, 13, 13));
        p.end();
        QAction* a = palette->addAction(QIcon(chip), QString::fromLatin1(name));
        a->setCheckable(true);
        a->setChecked(QString::fromLatin1(hex).compare(current, Qt::CaseInsensitive) == 0);
        group->addAction(a);
        const QString value = QString::fromLatin1(hex);
        connect(a, &QAction::triggered, this, [value] { QSettings().setValue(QStringLiteral("draw/colour"), value); });
    }
    return palette;
}

void GisWorkbench::fillBearingsGroup(Ribbon* ribbon) {
    RibbonGroup* bearings = ribbon->addGroup(QStringLiteral("Bearings"));
    bearings->add(actDraw[DrawKind::RangeRings]);
    bearings->add(actDraw[DrawKind::Sector]);
    bearings->add(actDraw[DrawKind::BearingLine]);
    bearings->add(actBearingDistance);
    bearings->add(actHeadingLine);
}

void GisWorkbench::fillFieldGroup(Ribbon* ribbon) {
    RibbonGroup* field = ribbon->addGroup(QStringLiteral("Field"));
    field->add(actSetLocation);
    field->add(actRecordTrack);
    field->add(actPhotos);
    field->add(actAveraged);
}

void GisWorkbench::fillSarTab(Ribbon* ribbon) {
    RibbonGroup* sar = ribbon->addGroup(QStringLiteral("Search & Rescue"));
    sar->add(actDraw[DrawKind::AssignmentLine]);
    sar->add(actDraw[DrawKind::AssignmentArea]);
    sar->add(actDraw[DrawKind::Clue]);
    sar->add(actSearchPeriod);
    RibbonGroup* weather = ribbon->addGroup(QStringLiteral("Weather"));
    weather->add(actDraw[DrawKind::ScentCone]);
    weather->add(actWindPlot);
}

void GisWorkbench::fillAnalysisTab(Ribbon* ribbon) {
    RibbonGroup* terrain = ribbon->addGroup(QStringLiteral("Terrain"));
    terrain->add(actQuick[QStringLiteral("contours")]);
    terrain->add(actQuick[QStringLiteral("hillshade")]);
    terrain->add(actQuick[QStringLiteral("slope")]);
    terrain->add(actQuick[QStringLiteral("aspect")]);
    terrain->add(actQuick[QStringLiteral("tint")]);
    terrain->add(actQuick[QStringLiteral("zonal")]);
    terrain->add(actQuick[QStringLiteral("cutfill")]);
    RibbonGroup* geoprocessing = ribbon->addGroup(QStringLiteral("Geoprocessing"));
    geoprocessing->add(actTools);
    geoprocessing->add(actQuick[QStringLiteral("buffer")]);
    geoprocessing->add(actQuick[QStringLiteral("clip")]);
    geoprocessing->add(actQuick[QStringLiteral("dissolve")]);
    geoprocessing->add(actQuick[QStringLiteral("intersect")]);
    geoprocessing->add(actQuick[QStringLiteral("spatialjoin")]);
    geoprocessing->add(actQuick[QStringLiteral("convexhull")]);
    RibbonGroup* density = ribbon->addGroup(QStringLiteral("Patterns"));
    density->add(actQuick[QStringLiteral("density")]);
    density->add(actQuick[QStringLiteral("idw")]);
    density->add(actQuick[QStringLiteral("thiessen")]);
    density->add(actQuick[QStringLiteral("grid")]);
}

void GisWorkbench::fillDataTab(Ribbon* ribbon) {
    RibbonGroup* add = ribbon->addGroup(QStringLiteral("Add"));
    add->add(actAddData);
    add->add(actAddUrl);
    add->add(actPaste);
    RibbonGroup* services = ribbon->addGroup(QStringLiteral("Services"));
    services->add(actAddXyz);
    services->add(actAddWms);
    services->add(actWfs);
    RibbonGroup* table = ribbon->addGroup(QStringLiteral("Table"));
    table->add(actAttributeTable);
    table->add(actSymbology);
    table->add(actQuick[QStringLiteral("summary")]);
    RibbonGroup* selection = ribbon->addGroup(QStringLiteral("Selection"));
    selection->add(actQuick[QStringLiteral("selattr")]);
    selection->add(actQuick[QStringLiteral("selloc")]);
    selection->add(actClearSelection);
    selection->add(actZoomSelection);
    RibbonGroup* out = ribbon->addGroup(QStringLiteral("Export"));
    out->add(actExportLayer);
    out->add(actExportImage);
    out->add(actPrintLayout);
}

void GisWorkbench::fillFileMenu(QMenu* menu) {
    menu->addAction(actNewProject);
    menu->addAction(actOpenProject);
    menu->addAction(actSaveProject);
    menu->addAction(actSaveProjectAs);
    menu->addSeparator();
    menu->addAction(actAddData);
    menu->addAction(actAddUrl);
    menu->addAction(actExportLayer);
    menu->addAction(actExportImage);
    menu->addAction(actPrintLayout);
    menu->addSeparator();

}

void GisWorkbench::refreshActions() {
    if (actClearSelection == nullptr) {
        return;
    }
    bool any = false;
    bool editable = false;
    for (const GisLayer* l : document_->topFirst()) {
        any = any || !l->selection.empty();
        editable = editable || (l->editable && !l->selection.empty());
    }
    actClearSelection->setEnabled(any);
    actZoomSelection->setEnabled(any);
    actDeleteSelected->setEnabled(editable);
}

void GisWorkbench::arm(QAction* action, std::shared_ptr<MapInteraction> interaction) {
    if (!action->isChecked() && action->isCheckable()) {
        globe_->setInteraction(nullptr);
        return;
    }
    for (QAction* a : {actIdentify, actSelect, actLineOfSight, actEditVertices, actRoute}) {
        if (a != action) {
            a->setChecked(false);
        }
    }
    for (auto& [kind, a] : actDraw) {
        if (a != action) {
            a->setChecked(false);
        }
    }
    globe_->setInteraction(std::move(interaction));
    action->setChecked(true);
}

void GisWorkbench::pickPoint(const QString& prompt, std::function<void(const gis::Coord&)> done) {
    globe_->setInteraction(std::make_shared<PickPointInteraction>(prompt, std::move(done)));
}

void GisWorkbench::addPoint(double lat, double lon, const QString& name) {
    GisLayer* items = document_->itemsLayer(gis::GeomType::Point, true);
    gis::Feature f;
    f.id = items->data.nextId();
    f.geometry = gis::Geometry::point(lon, lat);
    f.values = {name.toStdString(), std::string(),
                QSettings().value(QStringLiteral("draw/colour"), QStringLiteral("#EF4444")).toString().toStdString(),
                nowIso().toStdString()};
    f.values.resize(items->data.fields.size());
    items->data.features.push_back(std::move(f));
    document_->touch(items->id);
    document_->setSelection(items->id, {items->data.features.size() - 1});
}

void GisWorkbench::drawn(DrawKind kind, gis::Geometry geometry, double measure) {
    const QString colour = QSettings().value(QStringLiteral("draw/colour"), QStringLiteral("#EF4444")).toString();
    const bool metric = globe_->metricUnits();
    if (drawnSpecial(kind, geometry, measure)) {
        return;
    }
    if (kind == DrawKind::RangeRings) {
        bool ok = false;
        const QString radii = QInputDialog::getText(
            window_, QStringLiteral("Range Rings"),
            metric ? QStringLiteral("Radii in kilometers, separated by commas") : QStringLiteral("Radii in miles, separated by commas"),
            QLineEdit::Normal, QSettings().value(QStringLiteral("draw/rings"), QStringLiteral("0.5, 1, 2, 3")).toString(), &ok);
        if (!ok) {
            return;
        }
        QSettings().setValue(QStringLiteral("draw/rings"), radii);
        std::vector<double> metres;
        for (const QString& part : radii.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const double v = part.trimmed().toDouble();
            if (v > 0.0) {
                metres.push_back(v * (metric ? 1000.0 : 1609.344));
            }
        }
        const gis::Coord c = geometry.paths.front().front();
        gis::FeatureSet rings = gis::rangeRings(c.lon, c.lat, metres, 128, "Range rings");
        const int label = rings.addField("label", gis::FieldType::String);
        for (gis::Feature& f : rings.features) {
            f.values.resize(rings.fields.size());
            f.values[static_cast<std::size_t>(label)] =
                geo::formatDistance(*gis::toNumber(f.values[0]), metric);
        }
        LayerStyle style = defaultStyle(gis::GeomType::Line, 0);
        style.symbol.stroke = parseColour(colour, style.symbol.stroke);
        style.symbol.width = 2.0;
        style.labelField = QStringLiteral("label");
        addLayerFrom(std::move(rings), QString(), style);
        return;
    }
    gis::GeomType type = geometry.type;
    GisLayer* items = targetFor(type);
    const std::size_t n = items->data.features.size() + 1;
    QString name;
    QString description;
    switch (kind) {
        case DrawKind::Point:
            name = QStringLiteral("Point %1").arg(n);
            break;
        case DrawKind::Line:
        case DrawKind::Freehand:
            name = QStringLiteral("Line %1").arg(n);
            description = QString::fromStdString(geo::formatDistance(measure, metric));
            break;
        case DrawKind::BearingLine: {
            const long deg = std::lround(std::fmod(measure + 360.0, 360.0)) % 360;
            name = QStringLiteral("Bearing %1°").arg(deg, 3, 10, QLatin1Char('0'));
            description = QStringLiteral("%1° true, %2").arg(deg).arg(QString::fromStdString(geo::formatDistance(gis::lengthM(geometry), metric)));
            break;
        }
        case DrawKind::Circle:
            name = QStringLiteral("Circle %1").arg(n);
            description = QStringLiteral("radius %1").arg(QString::fromStdString(geo::formatDistance(measure, metric)));
            break;
        case DrawKind::Sector:
            name = QStringLiteral("Sector %1").arg(n);
            description = QStringLiteral("radius %1").arg(QString::fromStdString(geo::formatDistance(measure, metric)));
            break;
        default:
            name = QStringLiteral("Area %1").arg(n);
            description = QString::fromStdString(geo::formatArea(gis::areaSqM(geometry), metric));
            break;
    }
    description = hashtags::withSticky(description);
    addItem(items, std::move(geometry), name, description, colour);
    host_.log(QStringLiteral("Drew %1%2").arg(name, description.isEmpty() ? QString() : QStringLiteral(" — ") + description));
}


void GisWorkbench::addLayerFrom(gis::FeatureSet set, const QString& source, std::optional<LayerStyle> style) {
    GisLayer layer;
    layer.name = QString::fromStdString(set.name);
    layer.source = source;
    layer.style = style ? *style : defaultStyle(set.geomType, document_->topFirst().size());
    layer.data = std::move(set);
    const std::uint64_t id = document_->add(std::move(layer));
    table_->showLayer(id);
}

bool GisWorkbench::openVector(const QString& path) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const gis::ReadResult r = gis::readVector(QDir::toNativeSeparators(path).toStdString());
    QApplication::restoreOverrideCursor();
    for (const std::string& note : r.notes) {
        host_.log(QString::fromStdString(note));
    }
    if (r.layers.empty()) {
        host_.notify(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(r.error)));
        return false;
    }
    gis::Bounds all;
    for (const gis::FeatureSet& set : r.layers) {
        all.include(set.bounds());
        std::size_t count = set.features.size();
        addLayerFrom(set, path);
        host_.log(QStringLiteral("Added %1: %2 %3 features").arg(QString::fromStdString(set.name)).arg(count).arg(
            QString::fromLatin1(gis::geomTypeName(set.geomType)).toLower()));
    }
    if (all.valid()) {
        globe_->frameBox(GlobeView::GroundBox{all.south, all.west, all.north, all.east});
    }
    QSettings().setValue(QStringLiteral("gis/lastDir"), QFileInfo(path).absolutePath());
    return true;
}

void GisWorkbench::chooseAndOpen() {
    const QStringList paths = QFileDialog::getOpenFileNames(
        window_, QStringLiteral("Add Data"), QSettings().value(QStringLiteral("gis/lastDir"), QDir::homePath()).toString(),
        vectorFilter());
    for (const QString& p : paths) {
        openVector(p);
    }
}

void GisWorkbench::addFromUrl() {
    bool ok = false;
    const QString url = QInputDialog::getText(window_, QStringLiteral("Add Data from URL"),
                                              QStringLiteral("Address of a GeoJSON, KML or GPX file"), QLineEdit::Normal,
                                              QString(), &ok)
                            .trimmed();
    if (!ok || url.isEmpty()) {
        return;
    }
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    QNetworkReply* reply = network_->get(request);
    host_.notify(QStringLiteral("Fetching %1…").arg(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            host_.notify(QStringLiteral("Could not fetch %1: %2").arg(url, reply->errorString()));
            return;
        }
        const QByteArray body = reply->readAll();
        const QString name = QUrl(url).fileName().isEmpty() ? QStringLiteral("web.geojson") : QUrl(url).fileName();
        const gis::ReadResult r = gis::readVectorText(body.toStdString(), name.toStdString());
        if (r.layers.empty()) {
            host_.notify(QStringLiteral("%1: %2").arg(name, QString::fromStdString(r.error)));
            return;
        }
        gis::Bounds all;
        for (const gis::FeatureSet& set : r.layers) {
            all.include(set.bounds());
            addLayerFrom(set, QString());
        }
        if (all.valid()) {
            globe_->frameBox(GlobeView::GroundBox{all.south, all.west, all.north, all.east});
        }
    });
}

void GisWorkbench::pasteFeatures() {
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    if (text.isEmpty()) {
        host_.notify(QStringLiteral("The clipboard is empty."));
        return;
    }
    gis::ReadResult r = gis::readVectorText(text.toStdString(), std::string());
    if (r.layers.empty()) {
        gis::FeatureSet pts;
        pts.name = "Pasted points";
        pts.geomType = gis::GeomType::Point;
        pts.fields = {gis::Field{"name", gis::FieldType::String}};
        std::int64_t id = 1;
        for (const QString& line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (const auto c = geo::parseCoordinate(line.trimmed().toStdString())) {
                pts.features.push_back(gis::Feature{id, gis::Geometry::point(c->lon, c->lat), {line.trimmed().toStdString()}});
                ++id;
            }
        }
        if (pts.features.empty()) {
            host_.notify(QStringLiteral("The clipboard holds no features or coordinates this program can read."));
            return;
        }
        r.layers.push_back(std::move(pts));
    }
    gis::Bounds all;
    for (const gis::FeatureSet& set : r.layers) {
        all.include(set.bounds());
        addLayerFrom(set, QString());
    }
    if (all.valid()) {
        globe_->frameBox(GlobeView::GroundBox{all.south, all.west, all.north, all.east});
    }
}

void GisWorkbench::addXyz() {
    bool ok = false;
    const QString url = QInputDialog::getText(window_, QStringLiteral("Add Tile Layer"),
                                              QStringLiteral("URL template with {z}, {x} and {y}"), QLineEdit::Normal,
                                              QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png"), &ok)
                            .trimmed();
    if (!ok || !url.contains(QLatin1String("{z}"))) {
        if (ok) {
            host_.notify(QStringLiteral("A tile layer's address needs {z}, {x} and {y}."));
        }
        return;
    }
    const int maxZoom = QInputDialog::getInt(window_, QStringLiteral("Add Tile Layer"), QStringLiteral("Deepest zoom the server has"),
                                             19, 1, 24, 1, &ok);
    if (!ok) {
        return;
    }
    GisLayer layer;
    layer.name = QUrl(url).host().isEmpty() ? QStringLiteral("Tile layer") : QUrl(url).host();
    layer.service = ServiceInfo{QStringLiteral("xyz"), url, QString(), maxZoom};
    document_->add(std::move(layer));
}

void GisWorkbench::addWms() {
    bool ok = false;
    const QString url = QInputDialog::getText(window_, QStringLiteral("Add WMS"), QStringLiteral("Service address"),
                                              QLineEdit::Normal, QString(), &ok)
                            .trimmed();
    if (!ok || url.isEmpty()) {
        return;
    }
    QUrl capabilities(url);
    QUrlQuery query(capabilities);
    query.removeAllQueryItems(QStringLiteral("request"));
    query.removeAllQueryItems(QStringLiteral("REQUEST"));
    query.addQueryItem(QStringLiteral("SERVICE"), QStringLiteral("WMS"));
    query.addQueryItem(QStringLiteral("REQUEST"), QStringLiteral("GetCapabilities"));
    capabilities.setQuery(query);
    QNetworkReply* reply = network_->get(QNetworkRequest(capabilities));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        QStringList names;
        QStringList titles;
        if (reply->error() == QNetworkReply::NoError) {
            const QString xml = QString::fromUtf8(reply->readAll());
            static const QRegularExpression layerRe(QStringLiteral("<Layer[^>]*>\\s*<Name>([^<]+)</Name>\\s*<Title>([^<]*)</Title>"));
            for (auto it = layerRe.globalMatch(xml); it.hasNext();) {
                const auto m = it.next();
                names << m.captured(1).trimmed();
                titles << QStringLiteral("%1  —  %2").arg(m.captured(1).trimmed(), m.captured(2).trimmed());
            }
        }
        QString chosen;
        bool picked = false;
        if (!titles.isEmpty()) {
            const QString pick = QInputDialog::getItem(window_, QStringLiteral("Add WMS"), QStringLiteral("Layer"), titles, 0, false, &picked);
            if (!picked) {
                return;
            }
            chosen = names.value(titles.indexOf(pick));
        } else {
            chosen = QInputDialog::getText(window_, QStringLiteral("Add WMS"),
                                           QStringLiteral("The service did not list its layers; type a layer name"),
                                           QLineEdit::Normal, QString(), &picked)
                         .trimmed();
            if (!picked || chosen.isEmpty()) {
                return;
            }
        }
        GisLayer layer;
        layer.name = chosen;
        layer.service = ServiceInfo{QStringLiteral("wms"), url, chosen, 18};
        document_->add(std::move(layer));
    });
}

void GisWorkbench::exportLayer(std::uint64_t id) {
    GisLayer* l = document_->layer(id);
    if (l == nullptr || l->isRaster()) {
        host_.notify(QStringLiteral("Only feature layers can be exported to a file."));
        return;
    }
    QString selectedFilter;
    const QString path = QFileDialog::getSaveFileName(
        window_, QStringLiteral("Export %1").arg(l->name),
        QDir(QSettings().value(QStringLiteral("gis/lastDir"), QDir::homePath()).toString()).filePath(l->name + QStringLiteral(".geojson")),
        QStringLiteral("GeoJSON (*.geojson);;KML (*.kml);;GPX (*.gpx);;Shapefile (*.shp);;GeoPackage (*.gpkg);;"
                       "CSV (*.csv);;FlatGeobuf (*.fgb);;GML (*.gml);;DXF (*.dxf)"),
        &selectedFilter);
    if (path.isEmpty()) {
        return;
    }
    gis::FeatureSet out = l->data;
    if (!l->selection.empty() &&
        QMessageBox::question(window_, QStringLiteral("Export"),
                              QStringLiteral("Export only the %1 selected features?").arg(l->selection.size())) == QMessageBox::Yes) {
        out.features.clear();
        for (std::size_t i : l->selection) {
            out.features.push_back(l->data.features[i]);
        }
    }
    std::string error;
    if (!gis::writeVector(QDir::toNativeSeparators(path).toStdString(), out, error)) {
        host_.notify(QStringLiteral("Export failed: %1").arg(QString::fromStdString(error)));
        return;
    }
    host_.notify(QStringLiteral("Exported %1 features to %2").arg(out.features.size()).arg(QDir::toNativeSeparators(path)));
}

bool GisWorkbench::exportImage(const QString& path) {
    const QImage image = globe_->grabMap();
    if (image.isNull() || !image.save(path)) {
        host_.notify(QStringLiteral("The map image could not be saved."));
        return false;
    }
    return true;
}

void GisWorkbench::showStatistics(std::uint64_t id) {
    tools_->openTool(QStringLiteral("summary"));
    document_->setActive(id);
    host_.openTask(tools_);
}

void GisWorkbench::calculateField(std::uint64_t id) {
    GisLayer* l = document_->layer(id);
    if (l == nullptr) {
        return;
    }
    QStringList fields;
    for (const gis::Field& f : l->data.fields) {
        fields << QString::fromStdString(f.name);
    }
    fields << QStringLiteral("(new field)");
    bool ok = false;
    QString target = QInputDialog::getItem(window_, QStringLiteral("Calculate Field"), QStringLiteral("Field to set"), fields, 0,
                                           false, &ok);
    if (!ok) {
        return;
    }
    if (target == fields.last()) {
        target = QInputDialog::getText(window_, QStringLiteral("Calculate Field"), QStringLiteral("New field name"),
                                       QLineEdit::Normal, QStringLiteral("value"), &ok)
                     .trimmed();
        if (!ok || target.isEmpty()) {
            return;
        }
    }
    const QString expression = QInputDialog::getText(
        window_, QStringLiteral("Calculate Field"),
        QStringLiteral("SQL expression over the fields, for example  pop / area_km2  or  upper(name)\n"
                       "or a measure:  $area_km2  $area_acres  $length_km  $length_mi  $perimeter_km  $x  $y"),
        QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
    if (!ok || expression.isEmpty()) {
        return;
    }
    std::vector<gis::Value> values;
    gis::FieldType type = gis::FieldType::Real;
    if (expression.startsWith(QLatin1Char('$'))) {
        const QString m = expression.mid(1).toLower();
        for (const gis::Feature& f : l->data.features) {
            double v = 0.0;
            const auto c = gis::centroid(f.geometry);
            if (m == QLatin1String("area_km2")) {
                v = gis::areaSqM(f.geometry) / 1.0e6;
            } else if (m == QLatin1String("area_acres")) {
                v = gis::areaSqM(f.geometry) / 4046.8564224;
            } else if (m == QLatin1String("area_m2")) {
                v = gis::areaSqM(f.geometry);
            } else if (m == QLatin1String("length_km")) {
                v = (l->data.geomType == gis::GeomType::Polygon ? gis::perimeterM(f.geometry) : gis::lengthM(f.geometry)) / 1000.0;
            } else if (m == QLatin1String("length_mi")) {
                v = (l->data.geomType == gis::GeomType::Polygon ? gis::perimeterM(f.geometry) : gis::lengthM(f.geometry)) / 1609.344;
            } else if (m == QLatin1String("perimeter_km")) {
                v = gis::perimeterM(f.geometry) / 1000.0;
            } else if (m == QLatin1String("x")) {
                v = c ? c->lon : 0.0;
            } else if (m == QLatin1String("y")) {
                v = c ? c->lat : 0.0;
            } else {
                host_.notify(QStringLiteral("Unknown measure %1").arg(expression));
                return;
            }
            values.emplace_back(v);
        }
    } else {
        std::string error;
        if (!gis::evaluateExpression(l->data, expression.toStdString(), values, error)) {
            host_.notify(QStringLiteral("Calculate Field: %1").arg(QString::fromStdString(error)));
            return;
        }
        type = gis::FieldType::String;
        bool allNumbers = !values.empty();
        bool allIntegers = true;
        for (const gis::Value& v : values) {
            if (gis::isNull(v)) {
                continue;
            }
            allNumbers = allNumbers && !std::holds_alternative<std::string>(v);
            allIntegers = allIntegers && std::holds_alternative<std::int64_t>(v);
        }
        if (allNumbers) {
            type = allIntegers ? gis::FieldType::Integer : gis::FieldType::Real;
        }
    }
    int field = l->data.fieldIndex(target.toStdString());
    if (field < 0) {
        field = l->data.addField(target.toStdString(), type);
    }
    for (std::size_t i = 0; i < l->data.features.size() && i < values.size(); ++i) {
        l->data.features[i].values.resize(l->data.fields.size());
        l->data.features[i].values[static_cast<std::size_t>(field)] = values[i];
    }
    document_->touch(l->id);
    table_->showLayer(l->id);
    host_.notify(QStringLiteral("Calculated %1 for %2 features").arg(target).arg(values.size()));
}

void GisWorkbench::lineOfSight(const gis::Coord& a, const gis::Coord& b) {
    const GlobeView::ViewshedSettings settings = globe_->viewshedSettings();
    const map::MapFacade* engine = &globe_->engine();
    QPointer<GisWorkbench> self(this);
    const bool metric = globe_->metricUnits();
    host_.notify(QStringLiteral("Line of Sight: reading the ground…"));
    QThreadPool::globalInstance()->start([self, engine, a, b, settings, metric] {
        std::vector<map::GeoPoint> pts;
        pts.reserve(kLineOfSightSamples + 1);
        for (int i = 0; i <= kLineOfSightSamples; ++i) {
            const double t = static_cast<double>(i) / kLineOfSightSamples;
            pts.push_back(map::GeoPoint{a.lat + (b.lat - a.lat) * t, a.lon + (b.lon - a.lon) * t, std::nullopt});
        }
        const double total = gis::lengthM(gis::Geometry::line(gis::Path{a, b}));
        const std::vector<double> h = engine->elevationsAt(pts, std::max(total / kLineOfSightSamples, 5.0));
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, pts, h, total, settings, metric] {
                if (!self || h.size() != pts.size() || std::isnan(h.front())) {
                    if (self) {
                        self->host_.notify(QStringLiteral("Line of Sight: no elevation there."));
                    }
                    return;
                }
                const double radius = 6371000.0 * (settings.radio ? 4.0 / 3.0 : 1.0);
                const double eye = h.front() + settings.observerM;
                double maxSlope = -std::numeric_limits<double>::infinity();
                std::vector<bool> seen(h.size(), true);
                std::optional<double> firstBlock;
                for (std::size_t i = 1; i < h.size(); ++i) {
                    const double d = total * static_cast<double>(i) / static_cast<double>(h.size() - 1);
                    const double ground = (std::isnan(h[i]) ? h[i - 1] : h[i]) - d * d / (2.0 * radius);
                    const double target = i + 1 == h.size() ? ground + settings.targetM : ground;
                    const double slope = (target - eye) / d;
                    seen[i] = slope >= maxSlope;
                    if (!seen[i] && !firstBlock) {
                        firstBlock = d;
                    }
                    maxSlope = std::max(maxSlope, (ground - eye) / d);
                }
                const bool visible = seen.back();
                std::vector<map::GeoPoint> run{pts.front()};
                bool state = true;
                for (std::size_t i = 1; i < pts.size(); ++i) {
                    run.push_back(pts[i]);
                    if (seen[i] != state || i + 1 == pts.size()) {
                        self->graphics_.emplace_back(run, state ? map::Rgba{34, 197, 94, 255} : map::Rgba{239, 68, 68, 255});
                        run = {pts[i]};
                        state = seen[i];
                    }
                }
                self->globe_->engine().setOverlayPolylines(self->graphics_);
                self->globe_->update();
                QString text = QStringLiteral("Line of Sight: target %1 over %2")
                                   .arg(visible ? QStringLiteral("VISIBLE") : QStringLiteral("HIDDEN"),
                                        QString::fromStdString(geo::formatDistance(total, metric)));
                if (firstBlock && !visible) {
                    text += QStringLiteral(" — first blocked %1 out").arg(QString::fromStdString(geo::formatDistance(*firstBlock, metric)));
                }
                self->host_.notify(text);
                self->host_.log(text);
            },
            Qt::QueuedConnection);
    });
}

void GisWorkbench::addRaster(const RasterOutput& raster) {
    GisLayer layer;
    layer.name = raster.name;
    RasterInfo info;
    info.image.width = raster.image.width;
    info.image.height = raster.image.height;
    info.image.rgba = raster.image.rgba;
    const double halfX = (raster.grid.east - raster.grid.west) / std::max(raster.grid.width - 1, 1) / 2.0;
    const double halfY = (raster.grid.north - raster.grid.south) / std::max(raster.grid.height - 1, 1) / 2.0;
    info.image.west = raster.grid.west - halfX;
    info.image.east = raster.grid.east + halfX;
    info.image.south = raster.grid.south - halfY;
    info.image.north = raster.grid.north + halfY;
    info.units = raster.units;
    info.ramp = raster.ramp;
    info.lo = raster.lo;
    info.hi = raster.hi;
    layer.raster = std::move(info);
    layer.opacity = raster.opacity;
    document_->add(std::move(layer));
}

void GisWorkbench::toolDone(const ToolSpec& tool, ToolOutput output) {
    for (std::size_t i = 0; i < output.layers.size(); ++i) {
        gis::FeatureSet& set = output.layers[i];
        if (set.features.empty()) {
            host_.notify(QStringLiteral("%1 produced no features.").arg(tool.name));
            continue;
        }
        std::optional<LayerStyle> style;
        if (i < output.styles.size()) {
            style = output.styles[i];
        }
        addLayerFrom(std::move(set), QString(), style);
    }
    for (const RasterOutput& r : output.rasters) {
        addRaster(r);
    }
    if (!output.selections.empty()) {
        for (const auto& [key, selection] : output.selections) {
            const std::uint64_t target = output.selectionLayers.count(key) != 0 ? output.selectionLayers.at(key) : 0;
            if (target != 0) {
                document_->setSelection(target, selection);
                table_->showLayer(target);
            }
        }
    }
    host_.log(QStringLiteral("%1 finished%2").arg(tool.name, output.report.isEmpty() ? QString() : QStringLiteral(": ") + output.report.simplified()));
}

void GisWorkbench::layerMenu(std::uint64_t id, const QPoint& at) {
    GisLayer* l = document_->layer(id);
    if (l == nullptr) {
        return;
    }
    QMenu menu(window_);
    menu.addAction(icons::icon(QStringLiteral("zoom_out_map")), QStringLiteral("Zoom to Layer"), this, [this, id] { zoomToLayer(id, false); });
    if (!l->isRaster()) {
        if (!l->selection.empty()) {
            menu.addAction(icons::icon(QStringLiteral("center_focus_strong")), QStringLiteral("Zoom to Selection"), this,
                           [this, id] { zoomToLayer(id, true); });
        }
        menu.addAction(icons::icon(QStringLiteral("table")), QStringLiteral("Attribute Table"), this, [this, id] {
            table_->showLayer(id);
            host_.showBottom(table_);
        });
        menu.addAction(icons::icon(QStringLiteral("palette")), QStringLiteral("Symbology…"), this, [this, id] {
            symbology_->showLayer(id);
            host_.openTask(symbology_);
        });
        QMenu* labels = menu.addMenu(icons::icon(QStringLiteral("label")), QStringLiteral("Label Features"));
        labels->addAction(QStringLiteral("No labels"), this, [this, id] {
            if (GisLayer* layer = document_->layer(id)) {
                layer->style.labelField.clear();
                document_->touchStyle(id);
            }
        });
        for (const gis::Field& f : l->data.fields) {
            const QString name = QString::fromStdString(f.name);
            QAction* a = labels->addAction(name, this, [this, id, name] {
                if (GisLayer* layer = document_->layer(id)) {
                    layer->style.labelField = name;
                    document_->touchStyle(id);
                }
            });
            a->setCheckable(true);
            a->setChecked(l->style.labelField == name);
        }
        menu.addAction(icons::icon(QStringLiteral("select_all")), QStringLiteral("Select All"), this, [this, id] {
            if (GisLayer* layer = document_->layer(id)) {
                std::vector<std::size_t> all(layer->data.features.size());
                for (std::size_t i = 0; i < all.size(); ++i) {
                    all[i] = i;
                }
                document_->setSelection(id, all);
            }
        });
        menu.addAction(icons::icon(QStringLiteral("upload_file")), QStringLiteral("Export…"), this, [this, id] { exportLayer(id); });
    }
    QMenu* opacity = menu.addMenu(icons::icon(QStringLiteral("opacity")), QStringLiteral("Opacity"));
    for (int p : {100, 85, 70, 50, 30, 15}) {
        QAction* a = opacity->addAction(QStringLiteral("%1%").arg(p), this, [this, id, p] { document_->setOpacity(id, p / 100.0); });
        a->setCheckable(true);
        a->setChecked(std::lround(l->opacity * 100.0) == p);
    }
    menu.addSeparator();
    menu.addAction(icons::icon(QStringLiteral("arrow_upward")), QStringLiteral("Move Up"), this, [this, id] { document_->move(id, 1); });
    menu.addAction(icons::icon(QStringLiteral("arrow_downward")), QStringLiteral("Move Down"), this, [this, id] { document_->move(id, -1); });
    menu.addAction(icons::icon(QStringLiteral("edit")), QStringLiteral("Rename…"), this, [this, id] {
        GisLayer* layer = document_->layer(id);
        bool ok = false;
        const QString name = QInputDialog::getText(window_, QStringLiteral("Rename Layer"), QStringLiteral("Name"),
                                                   QLineEdit::Normal, layer->name, &ok);
        if (ok) {
            document_->rename(id, name);
        }
    });
    menu.addSeparator();
    menu.addAction(icons::icon(QStringLiteral("delete")), QStringLiteral("Remove"), this, [this, id] { document_->remove(id); });
    menu.exec(at);
}

void GisWorkbench::zoomToLayer(std::uint64_t id, bool selectedOnly) {
    GisLayer* l = document_->layer(id);
    if (l == nullptr) {
        return;
    }
    gis::Bounds b;
    if (l->raster) {
        b.include(l->raster->image.west, l->raster->image.south);
        b.include(l->raster->image.east, l->raster->image.north);
    } else if (selectedOnly) {
        for (std::size_t i : l->selection) {
            if (i < l->data.features.size()) {
                b.include(gis::boundsOf(l->data.features[i].geometry));
            }
        }
    } else {
        b = l->data.bounds();
    }
    if (b.valid()) {
        globe_->frameBox(GlobeView::GroundBox{b.south, b.west, b.north, b.east});
    }
}

bool GisWorkbench::styleActive(const QString& spec) {
    GisLayer* l = document_->layer(document_->active());
    const QStringList parts = spec.split(QLatin1Char(':'));
    if (l == nullptr || parts.isEmpty()) {
        return false;
    }
    const QString kind = parts.value(0).toLower();
    if (kind == QLatin1String("graduated")) {
        l->style.renderer = RendererKind::Graduated;
        l->style.ramp = parts.value(2, QStringLiteral("Yellow-Orange-Red"));
    } else if (kind == QLatin1String("categories")) {
        l->style.renderer = RendererKind::Categories;
        l->style.ramp = parts.value(2, QStringLiteral("Categorical"));
    } else if (kind == QLatin1String("single")) {
        l->style.renderer = RendererKind::Single;
    } else if (kind == QLatin1String("labels")) {
        l->style.labelField = parts.value(1);
        document_->touchStyle(l->id);
        return true;
    } else {
        return false;
    }
    l->style.field = parts.value(1);
    reclassify(*l);
    document_->touchStyle(l->id);
    return true;
}

std::optional<gis::Bounds> GisWorkbench::viewBounds() const {
    const auto box = globe_->viewBox();
    if (!box) {
        return std::nullopt;
    }
    gis::Bounds b;
    b.include(box->west, box->south);
    b.include(box->east, box->north);
    return b;
}

void GisWorkbench::searchPlace(const QString& text, QWidget* anchor) {
    QUrl url(QStringLiteral("https://nominatim.openstreetmap.org/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), text);
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("jsonv2"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("8"));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    QNetworkReply* reply = network_->get(request);
    host_.notify(QStringLiteral("Searching for %1…").arg(text));
    QPointer<QWidget> where(anchor);
    connect(reply, &QNetworkReply::finished, this, [this, reply, text, where] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            host_.notify(QStringLiteral("Place search failed: %1").arg(reply->errorString()));
            return;
        }
        const QJsonArray results = QJsonDocument::fromJson(reply->readAll()).array();
        if (results.isEmpty()) {
            host_.notify(QStringLiteral("No place called %1 was found.").arg(text));
            return;
        }
        QMenu menu(window_);
        for (const QJsonValue& v : results) {
            const QJsonObject o = v.toObject();
            const double lat = o.value(QStringLiteral("lat")).toString().toDouble();
            const double lon = o.value(QStringLiteral("lon")).toString().toDouble();
            const QJsonArray bb = o.value(QStringLiteral("boundingbox")).toArray();
            QString label = o.value(QStringLiteral("display_name")).toString();
            if (label.size() > 90) {
                label = label.left(88) + QStringLiteral("…");
            }
            menu.addAction(icons::icon(QStringLiteral("location_on")), label, this, [this, lat, lon, bb, o] {
                if (bb.size() == 4) {
                    const double s = bb.at(0).toString().toDouble();
                    const double n = bb.at(1).toString().toDouble();
                    const double w = bb.at(2).toString().toDouble();
                    const double e = bb.at(3).toString().toDouble();
                    if (n - s < 20.0 && e - w < 40.0 && n > s && e > w) {
                        globe_->frameBox(GlobeView::GroundBox{s, w, n, e});
                    } else {
                        globe_->goTo(lat, lon);
                    }
                } else {
                    globe_->goTo(lat, lon);
                }
                host_.log(QStringLiteral("Went to %1").arg(o.value(QStringLiteral("display_name")).toString()));
            });
        }
        menu.addSeparator();
        menu.addAction(QStringLiteral("Results from OpenStreetMap Nominatim"))->setEnabled(false);
        const QPoint at = where ? where->mapToGlobal(QPoint(0, where->height())) : QCursor::pos();
        menu.exec(at);
    });
}

bool GisWorkbench::runTool(const QString& id, const std::map<QString, QVariant>& values) {
    (void)values;
    tools_->openTool(id);
    host_.openTask(tools_);
    return findTool(id) != nullptr;
}

void GisWorkbench::newProject() {
    if (!document_->topFirst().empty() &&
        QMessageBox::question(window_, QStringLiteral("New Project"),
                              QStringLiteral("Close the layers in this project? Files on disk are not changed.")) != QMessageBox::Yes) {
        return;
    }
    document_->clear();
    graphics_.clear();
    globe_->engine().setOverlayPolylines({});
    projectPath_.clear();
    emit projectChanged(QString());
}

QJsonObject GisWorkbench::projectJson(const QString& path) const {
    QJsonObject root;
    root[QStringLiteral("saProject")] = kProjectVersion;
    root[QStringLiteral("saved")] = nowIso();
    QJsonObject camera;
    camera[QStringLiteral("lat")] = globe_->centreLat();
    camera[QStringLiteral("lon")] = globe_->centreLon();
    camera[QStringLiteral("range")] = globe_->rangeM();
    camera[QStringLiteral("heading")] = globe_->headingDeg();
    camera[QStringLiteral("pitch")] = globe_->pitchDeg();
    root[QStringLiteral("camera")] = camera;
    root[QStringLiteral("basemap")] = globe_->basemapId();
    if (host_.saveShell) {
        root[QStringLiteral("shell")] = host_.saveShell();
    }
    QJsonObject gis = document_->toJson(false);
    const QDir dir = QFileInfo(path).absoluteDir();
    QJsonArray layers = gis.value(QStringLiteral("layers")).toArray();
    for (QJsonValueRef v : layers) {
        QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("source"))) {
            o[QStringLiteral("source")] = dir.relativeFilePath(o.value(QStringLiteral("source")).toString());
            v = o;
        }
    }
    gis[QStringLiteral("layers")] = layers;
    root[QStringLiteral("gis")] = gis;
    root[QStringLiteral("bookmarks")] = bookmarkJson();
    return root;
}

void GisWorkbench::applyProject(const QJsonObject& root, const QString& dir) {
    document_->clear();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    document_->fromJson(root.value(QStringLiteral("gis")).toObject(), dir);
    QApplication::restoreOverrideCursor();
    if (root.contains(QStringLiteral("bookmarks"))) {
        loadBookmarks(root.value(QStringLiteral("bookmarks")).toArray());
        refreshBookmarks();
    }
    const QString basemap = root.value(QStringLiteral("basemap")).toString();
    if (!basemap.isEmpty()) {
        globe_->setBasemap(basemap);
    }
    if (host_.restoreShell && root.contains(QStringLiteral("shell"))) {
        host_.restoreShell(root.value(QStringLiteral("shell")).toObject());
    }
    const QJsonObject c = root.value(QStringLiteral("camera")).toObject();
    if (!c.isEmpty()) {
        globe_->restoreCamera(c.value(QStringLiteral("lat")).toDouble(), c.value(QStringLiteral("lon")).toDouble(),
                              c.value(QStringLiteral("range")).toDouble(12000.0), c.value(QStringLiteral("heading")).toDouble(),
                              c.value(QStringLiteral("pitch")).toDouble(-90.0));
    }
}

bool GisWorkbench::saveProject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        host_.notify(QStringLiteral("The project could not be saved: %1").arg(file.errorString()));
        return false;
    }
    file.write(QJsonDocument(projectJson(path)).toJson(QJsonDocument::Indented));
    projectPath_ = path;
    emit projectChanged(path);
    host_.notify(QStringLiteral("Saved %1").arg(QFileInfo(path).fileName()));
    return true;
}

bool GisWorkbench::openProject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        host_.notify(QStringLiteral("The project could not be opened: %1").arg(file.errorString()));
        return false;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (!root.contains(QStringLiteral("saProject"))) {
        host_.notify(QStringLiteral("%1 is not a project file.").arg(QFileInfo(path).fileName()));
        return false;
    }
    applyProject(root, QFileInfo(path).absolutePath());
    projectPath_ = path;
    emit projectChanged(path);
    host_.notify(QStringLiteral("Opened %1").arg(QFileInfo(path).fileName()));
    return true;
}

QString GisWorkbench::sessionPath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral("session" SA_PROJECT_SUFFIX));
}

void GisWorkbench::saveSession() {
    QJsonObject root = projectJson(sessionPath());
    root.remove(QStringLiteral("camera"));
    root.remove(QStringLiteral("basemap"));
    root[QStringLiteral("project")] = projectPath_;
    QFile file(sessionPath());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    }
}

void GisWorkbench::restoreSession() {
    QFile file(sessionPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (!root.contains(QStringLiteral("saProject"))) {
        return;
    }
    document_->fromJson(root.value(QStringLiteral("gis")).toObject(), QFileInfo(sessionPath()).absolutePath());
    projectPath_ = root.value(QStringLiteral("project")).toString();
    if (!projectPath_.isEmpty()) {
        emit projectChanged(projectPath_);
    }
}

void GisWorkbench::loadBookmarks(const QJsonArray& list) {
    bookmarkList_.clear();
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        bookmarkList_.push_back(Bookmark{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("lat")).toDouble(),
                                         o.value(QStringLiteral("lon")).toDouble(), o.value(QStringLiteral("range")).toDouble(10000.0),
                                         o.value(QStringLiteral("heading")).toDouble(), o.value(QStringLiteral("pitch")).toDouble(-90.0)});
    }
}

QJsonArray GisWorkbench::bookmarkJson() const {
    QJsonArray list;
    for (const Bookmark& b : bookmarkList_) {
        QJsonObject o;
        o[QStringLiteral("name")] = b.name;
        o[QStringLiteral("lat")] = b.lat;
        o[QStringLiteral("lon")] = b.lon;
        o[QStringLiteral("range")] = b.range;
        o[QStringLiteral("heading")] = b.heading;
        o[QStringLiteral("pitch")] = b.pitch;
        list.append(o);
    }
    return list;
}

void GisWorkbench::refreshBookmarks() {
    QSettings().setValue(QStringLiteral("gis/bookmarks"), QJsonDocument(bookmarkJson()).toJson(QJsonDocument::Compact));
    bookmarks_->clear();
    if (actAddBookmark != nullptr) {
        bookmarks_->addAction(actAddBookmark);
    }
    if (bookmarkList_.empty()) {
        bookmarks_->addAction(QStringLiteral("No bookmarks yet"))->setEnabled(false);
        return;
    }
    bookmarks_->addSeparator();
    for (std::size_t i = 0; i < bookmarkList_.size(); ++i) {
        const Bookmark b = bookmarkList_[i];
        bookmarks_->addAction(icons::icon(QStringLiteral("bookmark")), b.name, this, [this, b] {
            globe_->restoreCamera(b.lat, b.lon, b.range, b.heading, b.pitch);
        });
    }
    bookmarks_->addSeparator();
    QMenu* remove = bookmarks_->addMenu(QStringLiteral("Remove"));
    for (std::size_t i = 0; i < bookmarkList_.size(); ++i) {
        remove->addAction(bookmarkList_[i].name, this, [this, i] {
            if (i < bookmarkList_.size()) {
                bookmarkList_.erase(bookmarkList_.begin() + static_cast<std::ptrdiff_t>(i));
                refreshBookmarks();
            }
        });
    }
}

}
