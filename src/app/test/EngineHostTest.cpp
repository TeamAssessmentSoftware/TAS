// The engine, from the host's side of MapFacade.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif


#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QSurfaceFormat>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <sqlite3.h>

#include "sa/map/MapFacade.h"
#include "sa/offline/PmTilesWriter.h"
#include "sa/offline/TilePlan.h"

namespace {

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using sa::map::ArchiveInfo;
using sa::map::CameraMotion;
using sa::map::CameraState;
using sa::map::GeoPoint;
using sa::map::LayerKind;
using sa::map::LayerOptions;
using sa::map::MapFacade;

// Yellowstone, where the 2D preview opens.
constexpr double kLat = 44.4280;
constexpr double kLon = -110.5885;

// The box every generated dataset covers.
constexpr double kWest = -112.0;
constexpr double kEast = -109.0;
constexpr double kSouth = 43.0;
constexpr double kNorth = 46.0;

QGuiApplication& application() {
    static int argc = 1;
    static char arg0[] = "sa_engine_host_test";
    static char* argv[] = {arg0, nullptr};
    static QGuiApplication* app = new QGuiApplication(argc, argv);
    return *app;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
}

void putLe(QByteArray& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.append(static_cast<char>((value >> (8 * i)) & 0xFFu));
    }
}

void putVarint(QByteArray& out, std::uint64_t value) {
    while (value >= 0x80u) {
        out.append(static_cast<char>((value & 0x7Fu) | 0x80u));
        value >>= 7;
    }
    out.append(static_cast<char>(value));
}

std::uint64_t pmtilesTileId(unsigned z, std::uint32_t x, std::uint32_t y) {
    std::uint64_t id = ((std::uint64_t{1} << (2 * z)) - 1) / 3;
    for (int a = static_cast<int>(z) - 1; a >= 0; --a) {
        const std::uint32_t s = std::uint32_t{1} << a;
        const std::uint32_t rx = s & x;
        const std::uint32_t ry = s & y;
        if (ry == 0) {
            if (rx != 0) {
                x = s - 1 - x;
                y = s - 1 - y;
            }
            std::swap(x, y);
        }
        id += ((std::uint64_t{3} * rx) ^ ry) << a;
    }
    return id;
}

struct TileXY {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

TileXY tileAt(unsigned z, double lat, double lon) {
    const double n = std::ldexp(1.0, static_cast<int>(z));
    const double phi = lat * std::numbers::pi / 180.0;
    const double y = (1.0 - std::log(std::tan(phi) + 1.0 / std::cos(phi)) / std::numbers::pi) / 2.0 * n;
    return {static_cast<std::uint32_t>((lon + 180.0) / 360.0 * n), static_cast<std::uint32_t>(y)};
}

double tileLon(unsigned z, double tx) { return tx / std::ldexp(1.0, static_cast<int>(z)) * 360.0 - 180.0; }

double tileLat(unsigned z, double ty) {
    const double n = std::ldexp(1.0, static_cast<int>(z));
    return std::atan(std::sinh(std::numbers::pi * (1.0 - 2.0 * ty / n))) * 180.0 / std::numbers::pi;
}

QByteArray png(const QImage& image) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    REQUIRE(buffer.open(QIODevice::WriteOnly));
    REQUIRE(image.save(&buffer, "PNG"));
    return bytes;
}

struct ArchiveTile {
    unsigned z = 0;
    TileXY at;
    QByteArray bytes;
};

std::string writeArchive(const QTemporaryDir& dir, std::vector<ArchiveTile> tiles, const QString& fileName,
                         const QByteArray& metadata = QByteArray("{}"), std::uint8_t tileType = 2) {
    REQUIRE_FALSE(tiles.empty());
    std::sort(tiles.begin(), tiles.end(), [](const ArchiveTile& a, const ArchiveTile& b) {
        return pmtilesTileId(a.z, a.at.x, a.at.y) < pmtilesTileId(b.z, b.at.x, b.at.y);
    });
    QByteArray directory;
    putVarint(directory, tiles.size());
    std::uint64_t last = 0;
    for (const ArchiveTile& t : tiles) {
        const std::uint64_t id = pmtilesTileId(t.z, t.at.x, t.at.y);
        putVarint(directory, id - last);
        last = id;
    }
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        putVarint(directory, 1);
    }
    for (const ArchiveTile& t : tiles) {
        putVarint(directory, static_cast<std::uint64_t>(t.bytes.size()));
    }
    std::uint64_t offset = 0;
    QByteArray data;
    for (const ArchiveTile& t : tiles) {
        putVarint(directory, offset + 1);
        offset += static_cast<std::uint64_t>(t.bytes.size());
        data += t.bytes;
    }

    unsigned minZ = 99;
    unsigned maxZ = 0;
    double west = 180.0;
    double east = -180.0;
    double south = 90.0;
    double north = -90.0;
    for (const ArchiveTile& t : tiles) {
        minZ = std::min(minZ, t.z);
        maxZ = std::max(maxZ, t.z);
        west = std::min(west, tileLon(t.z, t.at.x));
        east = std::max(east, tileLon(t.z, t.at.x + 1.0));
        north = std::max(north, tileLat(t.z, t.at.y));
        south = std::min(south, tileLat(t.z, t.at.y + 1.0));
    }
    auto e7 = [](double degrees) {
        return static_cast<std::uint64_t>(
            static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(degrees * 1e7))));
    };

    const std::uint64_t dirOffset = 127;
    const std::uint64_t metaOffset = dirOffset + static_cast<std::uint64_t>(directory.size());
    const std::uint64_t dataOffset = metaOffset + static_cast<std::uint64_t>(metadata.size());
    QByteArray file("PMTiles");
    putLe(file, 3, 1);
    putLe(file, dirOffset, 8);
    putLe(file, static_cast<std::uint64_t>(directory.size()), 8);
    putLe(file, metaOffset, 8);
    putLe(file, static_cast<std::uint64_t>(metadata.size()), 8);
    putLe(file, dataOffset, 8);
    putLe(file, 0, 8);
    putLe(file, dataOffset, 8);
    putLe(file, static_cast<std::uint64_t>(data.size()), 8);
    putLe(file, tiles.size(), 8);
    putLe(file, tiles.size(), 8);
    putLe(file, tiles.size(), 8);
    putLe(file, 1, 1);
    putLe(file, 1, 1);
    putLe(file, 1, 1);
    putLe(file, tileType, 1);
    putLe(file, minZ, 1);
    putLe(file, maxZ, 1);
    putLe(file, e7(west), 4);
    putLe(file, e7(south), 4);
    putLe(file, e7(east), 4);
    putLe(file, e7(north), 4);
    putLe(file, maxZ, 1);
    putLe(file, e7((west + east) / 2.0), 4);
    putLe(file, e7((south + north) / 2.0), 4);
    REQUIRE(file.size() == 127);
    file += directory;
    file += metadata;
    file += data;
    const QString path = dir.filePath(fileName);
    REQUIRE(writeFile(path, file));
    return path.toStdString();
}

std::string writeOneTileArchive(const QTemporaryDir& dir, unsigned z, double lat, double lon, const QColor& colour,
                                const QByteArray& metadata = QByteArray("{}"), std::uint8_t tileType = 2,
                                const QString& fileName = QStringLiteral("dem.pmtiles")) {
    QImage image(256, 256, QImage::Format_RGB32);
    image.fill(colour);
    return writeArchive(dir, {ArchiveTile{z, tileAt(z, lat, lon), png(image)}}, fileName, metadata, tileType);
}

std::string writeSolidImage(const QTemporaryDir& dir, const QColor& colour) {
    QImage image(256, 256, QImage::Format_RGB32);
    image.fill(colour);
    static int serial = 0;
    return writeArchive(dir, {ArchiveTile{0, TileXY{0, 0}, png(image)}},
                        QStringLiteral("solid-%1.pmtiles").arg(++serial));
}

QColor terrarium(double metres) {
    const int v = static_cast<int>(std::lround((metres + 32768.0) * 256.0));
    return QColor(v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF, 255);
}

std::string writeConstantGrid(const QTemporaryDir& dir, double metres) {
    std::vector<ArchiveTile> tiles;
    const QColor height = terrarium(metres);
    for (unsigned z = 0; z <= 10; ++z) {
        const TileXY nw = tileAt(z, kNorth, kWest);
        const TileXY se = tileAt(z, kSouth, kEast - 1e-9);
        for (std::uint32_t x = nw.x; x <= se.x; ++x) {
            for (std::uint32_t y = nw.y; y <= se.y; ++y) {
                QImage image(256, 256, QImage::Format_ARGB32);
                for (int row = 0; row < 256; ++row) {
                    const double lat = tileLat(z, y + (row + 0.5) / 256.0);
                    for (int col = 0; col < 256; ++col) {
                        const double lon = tileLon(z, x + (col + 0.5) / 256.0);
                        const bool inside = lat >= kSouth && lat <= kNorth && lon >= kWest && lon <= kEast;
                        image.setPixelColor(col, row, inside ? height : QColor(0, 0, 0, 0));
                    }
                }
                tiles.push_back(ArchiveTile{z, TileXY{x, y}, png(image)});
            }
        }
    }
    static int serial = 0;
    return writeArchive(dir, std::move(tiles), QStringLiteral("height-%1.pmtiles").arg(++serial));
}

LayerOptions terrariumOptions() {
    LayerOptions options;
    options.elevationEncoding = "terrarium";
    return options;
}

// Builds a Mapbox vector tile.

void putField(QByteArray& out, unsigned field, unsigned wireType) {
    putVarint(out, (static_cast<std::uint64_t>(field) << 3) | wireType);
}

void putUint(QByteArray& out, unsigned field, std::uint64_t value) {
    putField(out, field, 0);
    putVarint(out, value);
}

void putBytes(QByteArray& out, unsigned field, const QByteArray& bytes) {
    putField(out, field, 2);
    putVarint(out, static_cast<std::uint64_t>(bytes.size()));
    out += bytes;
}

std::uint64_t zigzag(std::int64_t v) {
    return (static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63);
}

// A property's value, as a tile's Value message holds one.
QByteArray mvtNumber(std::uint64_t value) {
    QByteArray out;
    putUint(out, 5, value);  // uint_value
    return out;
}

QByteArray mvtString(const QByteArray& value) {
    QByteArray out;
    putBytes(out, 1, value);  // string_value
    return out;
}

QByteArray mvtBool(bool value) {
    QByteArray out;
    putUint(out, 7, value ? 1u : 0u);  // bool_value
    return out;
}

// One rectangle in a tile, `south` to `north` and `west` to `east` in degrees, and its properties.
struct MvtRectangle {
    double south = 0.0;
    double west = 0.0;
    double north = 0.0;
    double east = 0.0;
    std::vector<std::pair<QByteArray, QByteArray>> properties;
};

// A tile of one layer holding `rectangles`.
QByteArray vectorTile(unsigned z, TileXY tile, const QByteArray& layerName, const std::vector<MvtRectangle>& rectangles) {
    constexpr int kExtent = 4096;
    const double n = std::ldexp(1.0, static_cast<int>(z));
    const auto x = [&](double lon) { return std::llround(((lon + 180.0) / 360.0 * n - tile.x) * kExtent); };
    const auto y = [&](double lat) {
        const double phi = lat * std::numbers::pi / 180.0;
        const double row = (1.0 - std::log(std::tan(phi) + 1.0 / std::cos(phi)) / std::numbers::pi) / 2.0 * n;
        return std::llround((row - tile.y) * kExtent);
    };

    QByteArray layer;
    putUint(layer, 15, 2);  // version
    putBytes(layer, 1, layerName);
    // Each property its own key and value.
    QByteArray keys;
    QByteArray values;
    std::uint64_t entry = 0;
    std::uint64_t id = 1;
    for (const MvtRectangle& r : rectangles) {
        // Clockwise with y growing downwards.
        const std::array<std::pair<long long, long long>, 4> ring{
            {{x(r.west), y(r.north)}, {x(r.east), y(r.north)}, {x(r.east), y(r.south)}, {x(r.west), y(r.south)}}};
        QByteArray geometry;
        long long cx = 0;
        long long cy = 0;
        const auto to = [&](const std::pair<long long, long long>& p) {
            putVarint(geometry, zigzag(p.first - cx));
            putVarint(geometry, zigzag(p.second - cy));
            cx = p.first;
            cy = p.second;
        };
        putVarint(geometry, (1u << 3) | 1u);  // MoveTo, one point
        to(ring[0]);
        putVarint(geometry, (3u << 3) | 2u);  // LineTo, three points
        to(ring[1]);
        to(ring[2]);
        to(ring[3]);
        putVarint(geometry, (1u << 3) | 7u);  // ClosePath

        QByteArray tags;
        for (const auto& [name, value] : r.properties) {
            putBytes(keys, 3, name);
            putBytes(values, 4, value);
            putVarint(tags, entry);  // its key
            putVarint(tags, entry);  // and its value
            ++entry;
        }
        QByteArray feature;
        putUint(feature, 1, id++);
        putBytes(feature, 2, tags);
        putUint(feature, 3, 3);  // Polygon
        putBytes(feature, 4, geometry);
        putBytes(layer, 2, feature);
    }
    layer += keys;
    layer += values;
    putUint(layer, 5, kExtent);

    QByteArray out;
    putBytes(out, 3, layer);
    return out;
}

// Serves tiles on this computer.
class TileServer {
public:
    TileServer() {
        application();  // sockets need the event loop that exists with it
        QObject::connect(&server_, &QTcpServer::newConnection, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { answer(socket); });
                if (socket->bytesAvailable() > 0) {
                    answer(socket);
                }
            }
        });
        REQUIRE(server_.listen(QHostAddress::LocalHost, 0));
    }

    TileServer(const TileServer&) = delete;
    TileServer& operator=(const TileServer&) = delete;

    // The response for a requested path.
    void put(const QString& path, const QByteArray& body) { tiles_.insert(path, body); }

    std::string url(const QString& path) const {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(server_.serverPort()).arg(path).toStdString();
    }

    // Requests answered with a tile.
    int served() const { return served_; }

private:
    void answer(QTcpSocket* socket) {
        const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
        socket->setProperty("request", request);
        if (!request.contains("\r\n\r\n") || socket->property("answered").toBool()) {
            return;  // the rest of the request is still to come, or it has its answer
        }
        socket->setProperty("answered", true);
        const QList<QByteArray> requestLine = request.left(request.indexOf("\r\n")).split(' ');
        const auto tile =
            requestLine.size() >= 2 ? tiles_.constFind(QString::fromLatin1(requestLine[1])) : tiles_.cend();
        if (tile == tiles_.cend()) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        } else {
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/vnd.mapbox-vector-tile\r\nContent-Length: " +
                          QByteArray::number(tile->size()) + "\r\nConnection: close\r\n\r\n" + *tile);
            ++served_;
        }
        socket->disconnectFromHost();
    }

    QHash<QString, QByteArray> tiles_;
    int served_ = 0;
    QTcpServer server_;  // last, so it and its sockets go before what they answer from
};

CameraState overhead(double rangeM) {
    CameraState s;
    s.focus = GeoPoint{kLat, kLon, std::nullopt};
    s.rangeM = rangeM;
    s.headingDeg = 0.0;
    s.pitchDeg = -90.0;
    return s;
}

// Red, allowing for whatever the terrain does to a color.
bool reddish(const QColor& c) {
    return c.red() > 60 && c.red() > 2 * c.green() && c.red() > 2 * c.blue();
}

// The stale mark
bool neutralGrey(const QColor& c) {
    return std::abs(c.red() - c.green()) < 24 && std::abs(c.green() - c.blue()) < 24 && c.red() > 90 &&
           c.red() < 200;
}

bool sameColour(const QColor& a, const QColor& b, int tolerance = 3) {
    return std::abs(a.red() - b.red()) <= tolerance && std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance;
}

// The lake's blue.
bool lakeBlue(const QColor& c) {
    return c.blue() > 150 && c.red() < 70 && c.green() < 100 && c.blue() > c.green() + 80;
}

std::string describe(const QColor& c) {
    return QStringLiteral("rgb(%1, %2, %3)").arg(c.red()).arg(c.green()).arg(c.blue()).toStdString();
}

// What EngineView does for the engine, without the widget.
class Host {
public:
    static constexpr int kSize = 512;

    // Hosts the engine off screen.
    explicit Host(std::unique_ptr<MapFacade> engine, int samples = 0) : engine_(std::move(engine)) {
        application();
        REQUIRE(engine_ != nullptr);

        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setProfile(QSurfaceFormat::CoreProfile);
        format.setVersion(4, 1);
        format.setDepthBufferSize(24);
        format.setStencilBufferSize(8);
        surface_.setFormat(format);
        surface_.create();
        context_.setFormat(format);
        REQUIRE(context_.create());
        REQUIRE(context_.makeCurrent(&surface_));
        REQUIRE(context_.format().profile() == QSurfaceFormat::CoreProfile);

        QOpenGLFramebufferObjectFormat fboFormat;
        fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        fboFormat.setSamples(samples);
        fbo_ = std::make_unique<QOpenGLFramebufferObject>(kSize, kSize, fboFormat);
        REQUIRE(fbo_->isValid());
        REQUIRE(fbo_->handle() != 0);

        fbo_->bind();
        engine_->initializeGraphics([](const char* name) {
            return reinterpret_cast<void*>(QOpenGLContext::currentContext()->getProcAddress(name));
        });
        engine_->resize(kSize, kSize, 1.0);
    }

    ~Host() {
        // Frees GL objects with their context current.
        context_.makeCurrent(&surface_);
        engine_.reset();
        fbo_.reset();
        context_.doneCurrent();
    }

    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    MapFacade& engine() { return *engine_; }

    void fill(const QColor& c) {
        fbo_->bind();
        QOpenGLFunctions* gl = context_.functions();
        gl->glClearColor(static_cast<float>(c.redF()), static_cast<float>(c.greenF()),
                         static_cast<float>(c.blueF()), 1.0f);
        gl->glClear(GL_COLOR_BUFFER_BIT);
    }

    void frame() {
        fbo_->bind();
        engine_->renderFrame(fbo_->handle());
        QOpenGLFunctions* gl = context_.functions();
        fbo_->bind();
        const GLboolean scissor = gl->glIsEnabled(GL_SCISSOR_TEST);
        gl->glDisable(GL_SCISSOR_TEST);
        gl->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
        gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        if (scissor == GL_TRUE) {
            gl->glEnable(GL_SCISSOR_TEST);
        }
    }

    // Frames until the engine stops asking for them.
    bool settle(int budgetMs = 90000) {
        QElapsedTimer clock;
        clock.start();
        int quiet = 0;
        while (clock.elapsed() < budgetMs) {
            frame();
            application().processEvents();
            quiet = engine_->wantsFrame() ? 0 : quiet + 1;
            if (quiet >= 5) {
                return true;
            }
            QThread::msleep(quiet > 0 ? 40 : 5);
        }
        return false;
    }

    QColor centre() { return at(kSize / 2, kSize / 2); }

    // The whole frame, for a test that looks along a line of it.
    QImage image() { return fbo_->toImage(); }

    // The color at a screen point, top-left origin, as a pointer names one.
    QColor at(int x, int y) {
        const QImage img = fbo_->toImage();
        return img.pixelColor(x, y);
    }

private:
    QGuiApplication& application_ = application();
    std::unique_ptr<MapFacade> engine_;
    QOffscreenSurface surface_;
    QOpenGLContext context_;
    std::unique_ptr<QOpenGLFramebufferObject> fbo_;
};

// After the last case, the engine's threads stop the way the application stops them.
class StopEngineThreads final : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;
    void testRunEnded(const Catch::TestRunStats&) override { sa::map::shutdownEngine(); }
};
CATCH_REGISTER_LISTENER(StopEngineThreads)

}  // namespace

TEST_CASE("the engine draws into the framebuffer the host gives it, not framebuffer 0") {
    Host host(sa::map::createMap());
    host.fill(Qt::magenta);
    // Checks that the readback works.
    REQUIRE(host.centre() == QColor(Qt::magenta));

    host.frame();
    INFO("centre after one frame: " << describe(host.centre()));
    CHECK(host.centre() != QColor(Qt::magenta));
}

TEST_CASE("an idle globe stops asking for frames") {
    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    CHECK(host.settle());
}

TEST_CASE("an imagery layer from a URI changes the ground under the camera") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string png = writeSolidImage(dir, QColor(230, 20, 20));

    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    const QColor before = host.centre();
    INFO("before the layer: " << describe(before));
    // The second control
    REQUIRE_FALSE(reddish(before));

    const auto layer = host.engine().addLayer(LayerKind::Imagery, "solid red", png);
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    const QColor after = host.centre();
    INFO("with the layer: " << describe(after));
    CHECK(reddish(after));

    host.engine().setLayerVisible(layer, false);
    REQUIRE(host.settle());
    INFO("hidden: " << describe(host.centre()));
    CHECK_FALSE(reddish(host.centre()));

    host.engine().setLayerVisible(layer, true);
    REQUIRE(host.settle());
    CHECK(reddish(host.centre()));

    host.engine().removeLayer(layer);
    REQUIRE(host.settle());
    INFO("removed: " << describe(host.centre()));
    CHECK_FALSE(reddish(host.centre()));
}

TEST_CASE("elevation is read where a layer covers the point and empty where none does") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);

    Host host(sa::map::createMap());
    const GeoPoint inside{kLat, kLon, std::nullopt};
    const GeoPoint outside{-33.8688, 151.2093, std::nullopt};  // Sydney has no layer nearby.

    // No elevation layer at all.
    CHECK_FALSE(host.engine().elevationAt(inside).metres.has_value());

    const auto layer = host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions());
    REQUIRE(layer.valid());

    const auto here = host.engine().elevationAt(inside);
    REQUIRE(here.metres.has_value());
    CHECK_THAT(*here.metres, WithinAbs(1234.0, 0.5));
    CHECK(here.resolutionM > 0.0);

    // Outside the layer's coverage.
    CHECK_FALSE(host.engine().elevationAt(outside).metres.has_value());

    host.engine().removeLayer(layer);
    CHECK_FALSE(host.engine().elevationAt(inside).metres.has_value());
}

TEST_CASE("the archive writer numbers tiles the way the PMTiles specification does") {
    // The specification's own examples.
    CHECK(pmtilesTileId(0, 0, 0) == 0);
    CHECK(pmtilesTileId(1, 0, 0) == 1);
    CHECK(pmtilesTileId(1, 0, 1) == 2);
    CHECK(pmtilesTileId(1, 1, 1) == 3);
    CHECK(pmtilesTileId(1, 1, 0) == 4);
    CHECK(pmtilesTileId(2, 0, 0) == 5);
}

TEST_CASE("a terrarium DEM archive reads as heights, and as nothing where it has no tile") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // 1234 m as terrarium.
    const std::string archive = writeOneTileArchive(dir, 8, kLat, kLon, QColor(132, 210, 0));

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });

    LayerOptions terrarium;
    terrarium.elevationEncoding = "terrarium";
    const auto layer = host.engine().addLayer(LayerKind::Elevation, "DEM archive", archive, terrarium);
    INFO("engine said: " << (said.empty() ? std::string("nothing") : said.back()));
    REQUIRE(layer.valid());

    const auto here = host.engine().elevationAt(GeoPoint{kLat, kLon, std::nullopt});
    REQUIRE(here.metres.has_value());
    CHECK_THAT(*here.metres, WithinAbs(1234.0, 0.5));

    // Two degrees west is the archive's neighbouring tile, which it does not hold.
    CHECK_FALSE(host.engine().elevationAt(GeoPoint{kLat, kLon - 2.0, std::nullopt}).metres.has_value());
}

TEST_CASE("an archive is described by its own header and metadata") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // The copyright sign as UTF-8 bytes, which is what a real attribution holds.
    const std::string path = writeOneTileArchive(dir, 8, kLat, kLon, QColor(230, 20, 20),
                                                 R"({"name":"Teton test","attribution":"© Test contributors"})", 2,
                                                 QStringLiteral("map.pmtiles"));
    std::string why;
    const auto info = sa::map::inspectArchive(path, why);
    INFO("refused: " << why);
    REQUIRE(info.has_value());
    CHECK(info->tiles == ArchiveInfo::Tiles::Png);
    CHECK(info->raster());
    CHECK(info->minZoom == 8);
    CHECK(info->maxZoom == 8);
    // The one tile's bounds, which hold the point it was cut around.
    CHECK(info->west < kLon);
    CHECK(info->east > kLon);
    CHECK(info->south < kLat);
    CHECK(info->north > kLat);
    CHECK_THAT(info->east - info->west, WithinAbs(360.0 / 256.0, 1e-6));  // a z8 tile is 1/256 of the world
    CHECK(info->attribution == "\xC2\xA9 Test contributors");
    CHECK(info->bytes == static_cast<std::uint64_t>(QFileInfo(QString::fromStdString(path)).size()));
}

TEST_CASE("a vector archive is described as vector, and a file that is not one is refused") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string vector =
        writeOneTileArchive(dir, 8, kLat, kLon, QColor(0, 0, 0), QByteArray("{}"), 1, QStringLiteral("vector.pmtiles"));
    std::string why;
    const auto info = sa::map::inspectArchive(vector, why);
    INFO("refused: " << why);
    REQUIRE(info.has_value());
    CHECK(info->tiles == ArchiveInfo::Tiles::Vector);
    CHECK_FALSE(info->raster());
    CHECK(info->attribution.empty());  // metadata that names none is not a refusal

    const QString notes = dir.filePath(QStringLiteral("notes.pmtiles"));
    REQUIRE(writeFile(notes, QByteArray("an extension is a claim, not a format")));
    why.clear();
    CHECK_FALSE(sa::map::inspectArchive(notes.toStdString(), why).has_value());
    CHECK_THAT(why, ContainsSubstring("not a PMTiles archive"));

    why.clear();
    CHECK_FALSE(sa::map::inspectArchive(dir.filePath(QStringLiteral("absent.pmtiles")).toStdString(), why).has_value());
    CHECK_THAT(why, ContainsSubstring("could not be opened"));
}

TEST_CASE("a raster archive draws as the basemap") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path =
        writeOneTileArchive(dir, 10, kLat, kLon, QColor(230, 20, 20), QByteArray("{}"), 2, QStringLiteral("map.pmtiles"));

    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(15000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    INFO("before the archive: " << describe(host.centre()));
    REQUIRE_FALSE(reddish(host.centre()));

    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "offline map", path, basemap).valid());
    REQUIRE(host.settle());
    INFO("with the archive: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
}

TEST_CASE("an area the downloader writes is described by its header and draws as the basemap") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path = dir.filePath(QStringLiteral("area.pmtiles")).toStdString();
    const sa::offline::Area area{kLat - 0.2, kLon - 0.3, kLat + 0.2, kLon + 0.3, {}};
    sa::offline::ArchiveSpec spec;
    spec.tileType = sa::offline::TileType::Unknown;
    spec.minZoom = 8;
    spec.maxZoom = 11;
    spec.bounds = area;
    spec.name = "Yellowstone area";
    spec.attribution = "Test tiles";
    sa::offline::PmTilesWriter writer;
    REQUIRE(writer.open(path, spec));
    QImage red(256, 256, QImage::Format_RGB32);
    red.fill(QColor(230, 20, 20));
    const QByteArray bytes = png(red);
    const std::string_view view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    writer.setTileType(sa::offline::sniffTileType(view));
    const auto plan = sa::offline::planTiles(area, 8, 11, "t/{z}/{x}/{y}");
    REQUIRE(plan.size() > 4);
    for (const auto& t : plan) {
        REQUIRE(writer.add(t.z, t.x, t.y, view));
    }
    const auto result = writer.finish();
    REQUIRE(result.has_value());
    CHECK(result->unique == 1);

    std::string why;
    const auto info = sa::map::inspectArchive(path, why);
    INFO("refused: " << why);
    REQUIRE(info.has_value());
    CHECK(info->tiles == ArchiveInfo::Tiles::Png);
    CHECK(info->minZoom == 8);
    CHECK(info->maxZoom == 11);
    CHECK_THAT(info->west, WithinAbs(area.minLon, 1e-6));
    CHECK_THAT(info->north, WithinAbs(area.maxLat, 1e-6));
    CHECK(info->attribution == "Test tiles");

    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(15000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "downloaded area", path, basemap).valid());
    REQUIRE(host.settle());
    INFO("with the archive: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
}

TEST_CASE("a later elevation layer wins where it has data, and the earlier one shows through elsewhere") {
    // The terrain archive goes on after the online elevation.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);  // 43-46 N, 112-109 W
    // 2000 m as terrarium.
    const std::string archive = writeOneTileArchive(dir, 10, kLat, kLon, QColor(135, 208, 0));

    Host host(sa::map::createMap());
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());
    LayerOptions terrarium;
    terrarium.elevationEncoding = "terrarium";
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "DEM archive", archive, terrarium).valid());

    const auto inArchive = host.engine().elevationAt(GeoPoint{kLat, kLon, std::nullopt});
    REQUIRE(inArchive.metres.has_value());
    CHECK_THAT(*inArchive.metres, WithinAbs(2000.0, 0.5));

    // 1.3 degrees west
    const auto beside = host.engine().elevationAt(GeoPoint{kLat, kLon - 1.3, std::nullopt});
    REQUIRE(beside.metres.has_value());
    CHECK_THAT(*beside.metres, WithinAbs(1234.0, 0.5));
}

TEST_CASE("a terrain archive shallower than the elevation under it gives way where more detail is wanted") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);
    const std::string archive = writeOneTileArchive(dir, 8, kLat, kLon, QColor(135, 208, 0));

    Host host(sa::map::createMap());
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());
    LayerOptions terrarium;
    terrarium.elevationEncoding = "terrarium";
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "coarse DEM archive", archive, terrarium).valid());

    const auto here = host.engine().elevationAt(GeoPoint{kLat, kLon, std::nullopt});
    REQUIRE(here.metres.has_value());
    CHECK_THAT(*here.metres, WithinAbs(1234.0, 0.5));
}

TEST_CASE("a layer the engine cannot use is refused, not half-added") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    Host host(sa::map::createMap());
    MapFacade& e = host.engine();
    // Every refusal says why.
    std::vector<std::string> said;
    e.setMessageHandler([&](const std::string& m) { said.push_back(m); });

    const std::string missing = dir.filePath(QStringLiteral("no-such-file.tif")).toStdString();
    CHECK_FALSE(e.addLayer(LayerKind::Imagery, "missing file", missing).valid());
    CHECK_FALSE(e.addLayer(LayerKind::Elevation, "missing file", missing).valid());
    CHECK_FALSE(e.addLayer(LayerKind::Feature, "features", missing).valid());

    // `.invalid` never resolves, and opening an XYZ layer reads no tile.
    const std::string basemap = "https://tiles.invalid/tile/{z}/{y}/{x}";
    const std::string dem = "https://tiles.invalid/{z}/{x}/{y}.webp";

    // A template needs a zoom limit.
    CHECK_FALSE(e.addLayer(LayerKind::Imagery, "no max zoom", basemap).valid());

    // An elevation template needs a known encoding.
    LayerOptions twelve;
    twelve.maxZoom = 12;
    CHECK_FALSE(e.addLayer(LayerKind::Elevation, "no encoding", dem, twelve).valid());
    LayerOptions lerc = twelve;
    lerc.elevationEncoding = "lerc";
    CHECK_FALSE(e.addLayer(LayerKind::Elevation, "unknown encoding", dem, lerc).valid());

    // A file named .mbtiles that is not an MBTiles database is refused.
    LayerOptions terrarium = twelve;
    terrarium.elevationEncoding = "terrarium";
    const QString mbtiles = dir.filePath(QStringLiteral("dem.mbtiles"));
    REQUIRE(writeFile(mbtiles, QByteArray("not a database")));
    CHECK_FALSE(e.addLayer(LayerKind::Elevation, "encoded mbtiles", mbtiles.toStdString(), terrarium).valid());

    REQUIRE(said.size() == 7);
    CHECK_THAT(said[3], ContainsSubstring("maxZoom"));
    CHECK_THAT(said[4], ContainsSubstring("elevationEncoding"));
    CHECK_THAT(said[5], ContainsSubstring("\"lerc\""));
    CHECK_THAT(said[6], ContainsSubstring("not an MBTiles archive"));

    // With what they need, the same templates are accepted, and say nothing.
    CHECK(e.addLayer(LayerKind::Elevation, "terrarium template", dem, terrarium).valid());
    LayerOptions fifteen;
    fifteen.maxZoom = 15;
    CHECK(e.addLayer(LayerKind::Imagery, "templated basemap", basemap, fifteen).valid());
    CHECK(said.size() == 7);
}

TEST_CASE("the camera reads back what was set") {
    Host host(sa::map::createMap());
    CameraState want;
    want.focus = GeoPoint{kLat, kLon, 0.0};
    want.rangeM = 25000.0;
    want.headingDeg = 30.0;
    want.pitchDeg = -45.0;

    host.engine().setCamera(want, CameraMotion::Instant);
    for (const bool afterAFrame : {false, true}) {
        if (afterAFrame) {
            host.frame();
        }
        INFO((afterAFrame ? "after the first frame" : "before any frame"));
        const CameraState got = host.engine().camera();
        CHECK_THAT(got.focus.lat, WithinAbs(want.focus.lat, 1e-6));
        CHECK_THAT(got.focus.lon, WithinAbs(want.focus.lon, 1e-6));
        CHECK_THAT(got.rangeM, WithinAbs(want.rangeM, 1e-3));
        CHECK_THAT(got.headingDeg, WithinAbs(want.headingDeg, 1e-6));
        CHECK_THAT(got.pitchDeg, WithinAbs(want.pitchDeg, 1e-6));
    }
}

TEST_CASE("an elevation grid is sampled in one batch, with holes as NaN") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);  // covers 43-46 N, 112-109 W

    Host host(sa::map::createMap());
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());

    // Wholly inside the layer.
    const auto inside = host.engine().elevationGrid(44.0, -111.0, 45.0, -110.0, 5, 250.0);
    REQUIRE(inside.n == 5);
    REQUIRE(inside.metres.size() == 25u);
    for (const float m : inside.metres) {
        CHECK_THAT(m, WithinAbs(1234.0, 0.5));
    }

    // Straddling its west edge at 112 W.
    const auto edge = host.engine().elevationGrid(44.0, -112.5, 45.0, -111.5, 4, 250.0);
    REQUIRE(edge.metres.size() == 16u);
    for (int row = 0; row < 4; ++row) {
        INFO("row " << row);
        CHECK(std::isnan(edge.metres[static_cast<std::size_t>(row * 4 + 0)]));
        CHECK(std::isnan(edge.metres[static_cast<std::size_t>(row * 4 + 1)]));
        CHECK_THAT(edge.metres[static_cast<std::size_t>(row * 4 + 2)], WithinAbs(1234.0, 0.5));
        CHECK_THAT(edge.metres[static_cast<std::size_t>(row * 4 + 3)], WithinAbs(1234.0, 0.5));
    }
}

TEST_CASE("a raster overlay drapes over the ground it names, and goes when cleared") {
    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE_FALSE(reddish(host.centre()));

    // A color to each quadrant, rows north first as the facade takes them.
    const QColor nw(230, 20, 20);
    const QColor ne(20, 20, 230);
    const QColor sw(20, 200, 20);
    const QColor se(230, 230, 20);
    sa::map::RasterOverlay overlay;
    overlay.south = kLat - 0.2;
    overlay.north = kLat + 0.2;
    overlay.west = kLon - 0.3;
    overlay.east = kLon + 0.3;
    overlay.width = 16;
    overlay.height = 16;
    overlay.rgba.resize(16u * 16u * 4u);
    for (int row = 0; row < 16; ++row) {
        for (int col = 0; col < 16; ++col) {
            const QColor& c = row < 8 ? (col < 8 ? nw : ne) : (col < 8 ? sw : se);
            std::uint8_t* px =
                overlay.rgba.data() + (static_cast<std::size_t>(row) * 16u + static_cast<std::size_t>(col)) * 4u;
            px[0] = static_cast<std::uint8_t>(c.red());
            px[1] = static_cast<std::uint8_t>(c.green());
            px[2] = static_cast<std::uint8_t>(c.blue());
            px[3] = 255;
        }
    }
    host.engine().setRasterOverlay(overlay);
    REQUIRE(host.settle());

    // Heading 0 puts north at the top and west on the left.
    constexpr int kInner = Host::kSize / 4;
    constexpr int kOuter = Host::kSize * 3 / 4;
    const QColor topLeft = host.at(kInner, kInner);
    const QColor topRight = host.at(kOuter, kInner);
    const QColor bottomLeft = host.at(kInner, kOuter);
    const QColor bottomRight = host.at(kOuter, kOuter);
    INFO("top " << describe(topLeft) << " " << describe(topRight) << ", bottom " << describe(bottomLeft) << " "
                << describe(bottomRight));
    CHECK(sameColour(topLeft, nw, 40));
    CHECK(sameColour(topRight, ne, 40));
    CHECK(sameColour(bottomLeft, sw, 40));
    CHECK(sameColour(bottomRight, se, 40));

    host.engine().setRasterOverlay(std::nullopt);
    REQUIRE(host.settle());
    INFO("cleared: " << describe(host.at(kInner, kInner)));
    CHECK_FALSE(sameColour(host.at(kInner, kInner), nw, 40));
}

TEST_CASE("a translucent drape lays its colour over the ground once, not twice") {
    // The viewshed's own green, at 84/255, over dark ground.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE(sameColour(host.centre(), dark, 8));

    sa::map::RasterOverlay overlay;
    overlay.south = kLat - 0.1;
    overlay.north = kLat + 0.1;
    overlay.west = kLon - 0.15;
    overlay.east = kLon + 0.15;
    overlay.width = 4;
    overlay.height = 4;
    overlay.rgba.clear();
    for (int i = 0; i < overlay.width * overlay.height; ++i) {
        overlay.rgba.insert(overlay.rgba.end(), {46, 204, 113, 84});
    }
    host.engine().setRasterOverlay(overlay);
    REQUIRE(host.settle());
    INFO("the viewshed green over dark ground: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(42, 94, 64), 8));
}

TEST_CASE("a viewshed is framed by its observer and its ring, and both go when cleared") {
    // Over dark ground.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    // The marks follow the terrain.
    const std::string grid = writeConstantGrid(dir, 1234.0);
    // Multisampled like the application.
    Host host(sa::map::createMap(), 4);
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    // 60 km out, the 30 degree view spans 16 km either side of the center.
    CameraState camera = overhead(60000.0);
    camera.focus.altM = 1234.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());

    // How green the center row is beyond 3 km.
    const auto greenestEast = [&host] {
        const QImage frame = host.image();
        int best = -255;
        for (int x = Host::kSize / 2 + 48; x < Host::kSize; ++x) {
            const QColor c = frame.pixelColor(x, Host::kSize / 2);
            best = std::max(best, c.green() - c.red());
        }
        return best;
    };
    INFO("before the marks: centre " << describe(host.centre()) << ", greenest east " << greenestEast());
    REQUIRE(greenestEast() < 20);

    sa::map::RasterOverlay drape;
    const double boxLat = 8000.0 / 111320.0;
    const double boxLon = 8000.0 / (111320.0 * std::cos(kLat * std::numbers::pi / 180.0));
    drape.south = kLat - boxLat;
    drape.north = kLat + boxLat;
    drape.west = kLon - boxLon;
    drape.east = kLon + boxLon;
    drape.width = 64;
    drape.height = 64;
    drape.rgba.assign(64u * 64u * 4u, 0);
    for (std::size_t row = 24; row < 40; ++row) {
        for (std::size_t col = 24; col < 40; ++col) {
            std::uint8_t* px = drape.rgba.data() + (row * 64u + col) * 4u;
            px[0] = 46;
            px[1] = 204;
            px[2] = 113;
            px[3] = 84;
        }
    }
    host.engine().setRasterOverlay(drape);

    sa::map::ViewshedMarks marks;
    marks.observer = GeoPoint{kLat, kLon, std::nullopt};
    marks.radiusM = 8000.0;
    host.engine().setViewshedMarks(marks);
    REQUIRE(host.settle());
    const QColor observer = host.centre();
    INFO("with the marks: observer " << describe(observer) << ", greenest east " << greenestEast());
    CHECK(observer.green() > observer.red() + 80);  // the disc's #10b981
    CHECK(greenestEast() > 40);                     // the ring, at 60 percent over the dark ground

    host.engine().setViewshedMarks(std::nullopt);
    host.engine().setRasterOverlay(std::nullopt);
    REQUIRE(host.settle());
    INFO("cleared: centre " << describe(host.centre()) << ", greenest east " << greenestEast());
    CHECK(sameColour(host.centre(), dark, 12));
    CHECK(greenestEast() < 20);
}

namespace {

// The building in the two cases below.
struct Footprint {
    double south = 0.0;
    double west = 0.0;
    double north = 0.0;
    double east = 0.0;
};

Footprint buildingFootprint() {
    const double halfLat = 200.0 / 111320.0;
    const double halfLon = 200.0 / (111320.0 * std::cos(kLat * std::numbers::pi / 180.0));
    return {kLat - halfLat, kLon - halfLon, kLat + halfLat, kLon + halfLon};
}

// Straight down from 2000 m over dark ground, a building layer read from `tiles`.
void expectBuildingRises(const QTemporaryDir& dir, const std::string& tiles) {
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(2000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE(sameColour(host.centre(), dark, 12));

    LayerOptions buildings;
    buildings.maxZoom = 14;
    REQUIRE(host.engine().addLayer(LayerKind::Buildings, "buildings", tiles, buildings).valid());
    REQUIRE(host.settle());
    // The roof color.
    const QColor roof(137, 142, 147);
    INFO("the centre with the building: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), roof, 30));

    // And raised to its height.
    const QImage frame = host.image();
    int roofPx = 0;
    for (int x = 0; x < Host::kSize; ++x) {
        if (sameColour(frame.pixelColor(x, Host::kSize / 2), roof, 30)) {
            ++roofPx;
        }
    }
    INFO("the roof across the middle row: " << roofPx << " px");
    CHECK(roofPx > 210);
    CHECK(roofPx < 240);
}

}  // namespace

TEST_CASE("buildings rise from a vector tile source to their own heights") {
    // The building written into every z14 tile around it as GeoJSON.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const Footprint b = buildingFootprint();
    const QByteArray building =
        QStringLiteral(R"({"type":"FeatureCollection","features":[{"type":"Feature",)"
                       R"("properties":{"render_height":300},"geometry":{"type":"Polygon","coordinates":)"
                       R"([[[%1,%2],[%3,%2],[%3,%4],[%1,%4],[%1,%2]]]}}]})")
            .arg(b.west, 0, 'f', 7)
            .arg(b.south, 0, 'f', 7)
            .arg(b.east, 0, 'f', 7)
            .arg(b.north, 0, 'f', 7)
            .toUtf8();
    const TileXY c = tileAt(14, kLat, kLon);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const QString folder = dir.filePath(QStringLiteral("b/14/%1").arg(static_cast<int>(c.x) + dx));
            REQUIRE(QDir().mkpath(folder));
            REQUIRE(writeFile(folder + QStringLiteral("/%1.json").arg(static_cast<int>(c.y) + dy), building));
        }
    }
    expectBuildingRises(dir, dir.filePath(QStringLiteral("b/{z}/{x}/{y}.json")).toStdString());
}

TEST_CASE("buildings rise from Mapbox Vector Tiles served the way OpenFreeMap serves them") {
    // The application's own source.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const Footprint b = buildingFootprint();
    TileServer server;
    const TileXY c = tileAt(14, kLat, kLon);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const TileXY t{static_cast<std::uint32_t>(static_cast<int>(c.x) + dx),
                           static_cast<std::uint32_t>(static_cast<int>(c.y) + dy)};
            server.put(QStringLiteral("/14/%1/%2.pbf").arg(t.x).arg(t.y),
                       vectorTile(14, t, QByteArrayLiteral("building"),
                                  {{b.south, b.west, b.north, b.east,
                                    {{QByteArrayLiteral("render_height"), mvtNumber(300)}}}}));
        }
    }
    expectBuildingRises(dir, server.url(QStringLiteral("/{z}/{x}/{y}.pbf")));
    CHECK(server.served() > 0);
}

TEST_CASE("building parts stand on what is under them, and an outline gives way to its parts") {
    // Three buildings seen from the south.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    const double metresPerDegreeLon = 111320.0 * std::cos(kLat * std::numbers::pi / 180.0);
    const auto rectangle = [&](double westM, double eastM, std::vector<std::pair<QByteArray, QByteArray>> properties) {
        return MvtRectangle{kLat + 100.0 / 111320.0, kLon + westM / metresPerDegreeLon, kLat + 500.0 / 111320.0,
                            kLon + eastM / metresPerDegreeLon, std::move(properties)};
    };
    const std::vector<MvtRectangle> buildings{
        rectangle(-555.0, -305.0, {{QByteArrayLiteral("render_height"), mvtNumber(300)}}),
        rectangle(-125.0, 125.0,
                  {{QByteArrayLiteral("render_height"), mvtNumber(300)}, {QByteArrayLiteral("hide_3d"), mvtBool(true)}}),
        rectangle(305.0, 555.0,
                  {{QByteArrayLiteral("render_min_height"), mvtNumber(250)},
                   {QByteArrayLiteral("render_height"), mvtNumber(300)}}),
    };
    TileServer server;
    const TileXY c = tileAt(14, kLat, kLon);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const TileXY t{static_cast<std::uint32_t>(static_cast<int>(c.x) + dx),
                           static_cast<std::uint32_t>(static_cast<int>(c.y) + dy)};
            server.put(QStringLiteral("/14/%1/%2.pbf").arg(t.x).arg(t.y),
                       vectorTile(14, t, QByteArrayLiteral("building"), buildings));
        }
    }

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    CameraState camera = overhead(3000.0);
    camera.pitchDeg = -30.0;
    camera.focus.altM = 0.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    LayerOptions options;
    options.maxZoom = 14;
    REQUIRE(host.engine()
                .addLayer(LayerKind::Buildings, "buildings", server.url(QStringLiteral("/{z}/{x}/{y}.pbf")), options)
                .valid());
    REQUIRE(host.settle());
    CHECK(server.served() > 0);

    // Where the south edge meets the ground on screen.
    const double mid = Host::kSize / 2.0;
    int edgeRow = -1;
    for (int y = Host::kSize - 1; y >= 0 && edgeRow < 0; --y) {
        const auto ground = host.engine().screenToGround(mid, y);
        if (ground && (ground->lat - kLat) * 111320.0 >= 100.0) {
            edgeRow = y;
        }
    }
    REQUIRE(edgeRow > 130);
    const auto columnAt = [&](double eastM) {
        for (int x = 0; x < Host::kSize; ++x) {
            const auto ground = host.engine().screenToGround(x, edgeRow);
            if (ground && (ground->lon - kLon) * metresPerDegreeLon >= eastM) {
                return x;
            }
        }
        return -1;
    };
    const int west = columnAt(-430.0);
    const int middle = columnAt(0.0);
    const int east = columnAt(430.0);
    INFO("edge row " << edgeRow << ", columns " << west << ", " << middle << ", " << east);
    REQUIRE(west >= 10);
    REQUIRE(middle >= 10);
    REQUIRE(east >= 10);
    REQUIRE(east < Host::kSize - 10);

    // The share of a band of rows, in a column and ten pixels either side of it, that is building.
    const QImage frame = host.image();
    const auto building = [&frame](int column, int fromRow, int toRow) {
        int hits = 0;
        int all = 0;
        for (int x = column - 10; x <= column + 10; x += 10) {
            for (int y = fromRow; y <= toRow; ++y) {
                const QColor px = frame.pixelColor(x, y);
                const bool grey = px.red() > 70 && std::abs(px.red() - px.green()) < 25 &&
                                  std::abs(px.green() - px.blue()) < 25;
                hits += grey ? 1 : 0;
                ++all;
            }
        }
        return static_cast<double>(hits) / all;
    };
    // Just above the edge.
    const double blockWall = building(west, edgeRow - 30, edgeRow - 8);
    const double outline = building(middle, edgeRow - 120, edgeRow - 8);
    const double underPart = building(east, edgeRow - 30, edgeRow - 8);
    const double part = building(east, edgeRow - 120, edgeRow - 90);
    INFO("block wall " << blockWall << ", outline " << outline << ", under the part " << underPart << ", the part "
                       << part);
    CHECK(blockWall > 0.6);
    CHECK(outline < 0.05);
    CHECK(underPart < 0.05);
    CHECK(part > 0.5);
}

TEST_CASE("the sky shows above the horizon while it is on, and goes when it is off") {
    // Near the ground and nearly level, the top of the view is sky.
    const double hoursUtc = QDateTime::currentDateTimeUtc().time().msecsSinceStartOfDay() / 3.6e6;
    const double midnight = std::fmod(540.0 - hoursUtc * 15.0, 360.0) - 180.0;
    INFO("looking at longitude " << midnight << ", where it is midnight now");
    Host host(sa::map::createMap());
    CameraState camera = overhead(20000.0);
    camera.focus.lon = midnight;
    camera.pitchDeg = -5.0;
    camera.focus.altM = 0.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());
    // Checks that the top of the view is sky.
    REQUIRE_FALSE(host.engine().screenToGround(Host::kSize / 2.0, 4.0).has_value());
    const QColor space(17, 17, 17);  // The clear color.
    INFO("the top of the view with no sky: " << describe(host.at(Host::kSize / 2, 4)));
    CHECK(sameColour(host.at(Host::kSize / 2, 4), space, 6));

    host.engine().setSkyVisible(true);
    REQUIRE(host.settle());
    const QColor sky = host.at(Host::kSize / 2, 4);
    INFO("with the sky: " << describe(sky));
    CHECK(sky.blue() > sky.red() + 20);
    CHECK(sky.blue() > 90);

    host.engine().setSkyVisible(false);
    REQUIRE(host.settle());
    INFO("switched off again: " << describe(host.at(Host::kSize / 2, 4)));
    CHECK(sameColour(host.at(Host::kSize / 2, 4), space, 6));
}

TEST_CASE("elevations at a batch of points are read in order and a hole is NaN") {
    // What an elevation profile reads along a line.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);
    Host host(sa::map::createMap());
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());

    const std::vector<GeoPoint> points{
        GeoPoint{kLat, kLon, std::nullopt},
        GeoPoint{-33.8688, 151.2093, std::nullopt},
        GeoPoint{kLat + 0.5, kLon - 0.5, std::nullopt},
    };
    const std::vector<double> heights = host.engine().elevationsAt(points, 100.0);
    REQUIRE(heights.size() == points.size());
    CHECK_THAT(heights[0], WithinAbs(1234.0, 0.5));
    CHECK(std::isnan(heights[1]));  // a hole, never sea level
    CHECK_THAT(heights[2], WithinAbs(1234.0, 0.5));

    CHECK(host.engine().elevationsAt({}, 100.0).empty());
}

TEST_CASE("a measure line is drawn over the ground and goes when cleared") {
    // Over dark ground, straight down from 20 km.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());

    // Counts purple columns and their runs.
    struct Purple {
        int columns = 0;
        int runs = 0;
    };
    const auto purple = [&host] {
        const QImage frame = host.image();
        Purple out;
        bool inRun = false;
        for (int x = 0; x < Host::kSize; ++x) {
            bool here = false;
            for (int dy = -3; dy <= 3; ++dy) {
                const QColor px = frame.pixelColor(x, Host::kSize / 2 + dy);
                here = here || (px.red() > px.green() + 40 && px.blue() > px.green() + 60);
            }
            out.columns += here ? 1 : 0;
            out.runs += (here && !inRun) ? 1 : 0;
            inRun = here;
        }
        return out;
    };
    REQUIRE(purple().columns == 0);

    // One point is not yet a line.
    host.engine().setMeasureLine(std::vector<GeoPoint>{GeoPoint{kLat, kLon, std::nullopt}});
    REQUIRE(host.settle());
    CHECK(purple().columns == 0);

    host.engine().setMeasureLine(std::vector<GeoPoint>{GeoPoint{kLat, kLon - 0.05, std::nullopt},
                                                       GeoPoint{kLat, kLon + 0.05, std::nullopt}});
    REQUIRE(host.settle());
    const Purple drawn = purple();
    INFO("purple columns: " << drawn.columns << " in " << drawn.runs << " runs");
    // 8 km of line at about 21 m a pixel crosses some 380 columns.
    CHECK(drawn.columns > 150);
    CHECK(drawn.runs > 10);

    host.engine().setMeasureLine(std::nullopt);
    REQUIRE(host.settle());
    CHECK(purple().columns == 0);
}

TEST_CASE("a measured area is filled over the ground and goes when cleared") {
    // Over dark ground, straight down from 20 km.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE(sameColour(host.centre(), dark, 8));

    const std::vector<GeoPoint> box{
        GeoPoint{kLat - 0.02, kLon - 0.03, std::nullopt},
        GeoPoint{kLat - 0.02, kLon + 0.03, std::nullopt},
        GeoPoint{kLat + 0.02, kLon + 0.03, std::nullopt},
        GeoPoint{kLat + 0.02, kLon - 0.03, std::nullopt},
    };
    host.engine().setMeasureArea(box);
    REQUIRE(host.settle());
    INFO("the middle of the area: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(59, 47, 71), 8));
    // Outside it, the ground is untouched.
    INFO("beside it: " << describe(host.at(8, Host::kSize / 2)));
    CHECK(sameColour(host.at(8, Host::kSize / 2), dark, 8));

    // Two points enclose nothing, and draw nothing.
    host.engine().setMeasureArea(std::vector<GeoPoint>{box[0], box[1]});
    REQUIRE(host.settle());
    CHECK(sameColour(host.centre(), dark, 8));

    host.engine().setMeasureArea(box);
    REQUIRE(host.settle());
    host.engine().setMeasureArea(std::nullopt);
    REQUIRE(host.settle());
    INFO("cleared: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), dark, 8));
}

// A style with one fill layer over one source-layer, and a background.
std::string writeStyle(const QTemporaryDir& dir, const QString& fileName, const QByteArray& body) {
    const QString path = dir.filePath(fileName);
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(body) == body.size());
    file.close();
    return path.toStdString();
}

QByteArray lakeStyle() {
    return QByteArrayLiteral(
        R"({"name":"test","sources":{"s":{"type":"vector","tiles":["http://unused/{z}/{x}/{y}.pbf"],"maxzoom":14}},
            "layers":[
              {"id":"bg","type":"background","paint":{"background-color":"#141414"}},
              {"id":"lakes","type":"fill","source-layer":"water_polygons",
               "filter":["==","kind","lake"],"paint":{"fill-color":"#1030c0"}},
              {"id":"rivers","type":"fill","source-layer":"water_polygons",
               "filter":["==","kind","river"],"paint":{"fill-color":"#c03010"}}]})");
}

TEST_CASE("a vector basemap is painted from tiles and a style, and its filters decide the colour") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string style = writeStyle(dir, QStringLiteral("lakes.json"), lakeStyle());

    // A lake covering the tiles under the camera, and nothing else in the layer.
    TileServer server;
    const TileXY c = tileAt(12, kLat, kLon);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const TileXY t{static_cast<std::uint32_t>(static_cast<int>(c.x) + dx),
                           static_cast<std::uint32_t>(static_cast<int>(c.y) + dy)};
            server.put(QStringLiteral("/12/%1/%2.pbf").arg(t.x).arg(t.y),
                       vectorTile(12, t, QByteArrayLiteral("water_polygons"),
                                  {{kLat - 1.0, kLon - 1.0, kLat + 1.0, kLon + 1.0,
                                    {{QByteArrayLiteral("kind"), mvtString(QByteArrayLiteral("lake"))}}}}));
        }
    }

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });

    LayerOptions options;
    options.basemap = true;
    options.stylePath = style;
    options.minZoom = 12;
    options.maxZoom = 12;
    const auto layer = host.engine().addLayer(LayerKind::VectorBasemap, "vector",
                                              server.url(QStringLiteral("/{z}/{x}/{y}.pbf")), options);
    INFO("engine said: " << (said.empty() ? std::string("nothing") : said.back()));
    REQUIRE(layer.valid());

    host.engine().setCamera(overhead(6000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    INFO("the painted basemap: " << describe(host.centre()));
    CHECK(server.served() > 0);
    // The lake's blue, not the background and not the river's red.
    CHECK(lakeBlue(host.centre()));

    host.engine().removeLayer(layer);
}

TEST_CASE("a vector archive opens as a basemap, which is what it could never do") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string style = writeStyle(dir, QStringLiteral("lakes.json"), lakeStyle());

    const TileXY c = tileAt(12, kLat, kLon);
    std::vector<ArchiveTile> tiles;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const TileXY t{static_cast<std::uint32_t>(static_cast<int>(c.x) + dx),
                           static_cast<std::uint32_t>(static_cast<int>(c.y) + dy)};
            tiles.push_back(ArchiveTile{12, t,
                                        vectorTile(12, t, QByteArrayLiteral("water_polygons"),
                                                   {{kLat - 1.0, kLon - 1.0, kLat + 1.0, kLon + 1.0,
                                                     {{QByteArrayLiteral("kind"), mvtString(QByteArrayLiteral("lake"))}}}})});
        }
    }
    // Tile type 1 is MVT.
    const std::string archive =
        writeArchive(dir, tiles, QStringLiteral("vector.pmtiles"), QByteArray("{}"), 1);

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });

    LayerOptions options;
    options.basemap = true;
    options.stylePath = style;
    const auto layer = host.engine().addLayer(LayerKind::VectorBasemap, "archive", archive, options);
    INFO("engine said: " << (said.empty() ? std::string("nothing") : said.back()));
    REQUIRE(layer.valid());

    host.engine().setCamera(overhead(6000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    INFO("the painted archive: " << describe(host.centre()));
    CHECK(lakeBlue(host.centre()));
}

TEST_CASE("a vector basemap says what it needs rather than drawing nothing") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });

    // No style at all.
    LayerOptions bare;
    CHECK_FALSE(host.engine().addLayer(LayerKind::VectorBasemap, "no style", "http://x/{z}/{x}/{y}.pbf", bare).valid());
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().find("style") != std::string::npos);

    // A style that is not one.
    LayerOptions broken;
    broken.stylePath = writeStyle(dir, QStringLiteral("broken.json"), QByteArrayLiteral("not a style"));
    said.clear();
    CHECK_FALSE(host.engine().addLayer(LayerKind::VectorBasemap, "broken", "http://x/{z}/{x}/{y}.pbf", broken).valid());
    CHECK_FALSE(said.empty());

    // A raster archive.
    LayerOptions raster;
    raster.stylePath = writeStyle(dir, QStringLiteral("lakes.json"), lakeStyle());
    const std::string images = writeOneTileArchive(dir, 8, kLat, kLon, QColor(20, 20, 20));
    said.clear();
    CHECK_FALSE(host.engine().addLayer(LayerKind::VectorBasemap, "raster", images, raster).valid());
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().find("images") != std::string::npos);
}

TEST_CASE("slope shades from a DEM archive on disk, with nothing to ask") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const TileXY t = tileAt(12, kLat, kLon);
    QImage dem(256, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int v = 1000 + 20 * x + 32768;
            dem.setPixelColor(x, y, QColor(v / 256, v % 256, 0));
        }
    }
    const std::string archive =
        writeArchive(dir, {ArchiveTile{12, t, png(dem)}}, QStringLiteral("slope-dem.pmtiles"));
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });

    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(4000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE(sameColour(host.centre(), dark, 12));

    LayerOptions slope;
    slope.elevationEncoding = "terrarium";
    const auto layer = host.engine().addLayer(LayerKind::SlopeAngle, "slope angle", archive, slope);
    INFO("engine said: " << (said.empty() ? std::string("nothing") : said.back()));
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    INFO("slope from the archive: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
    CHECK(sameColour(host.centre(), QColor(175, 40, 40), 16));

    host.engine().removeLayer(layer);
    REQUIRE(host.settle());
    CHECK(sameColour(host.centre(), dark, 12));

    const std::string vector =
        writeArchive(dir, {ArchiveTile{12, t, QByteArray("not an image")}}, QStringLiteral("slope-vector.pmtiles"),
                     QByteArray("{}"), 1);
    said.clear();
    CHECK_FALSE(host.engine().addLayer(LayerKind::SlopeAngle, "slope from vector", vector, slope).valid());
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().find("vector") != std::string::npos);
}

TEST_CASE("slope is shaded from terrarium tiles and drapes like imagery") {
    // One terrarium tile at z12 under the camera, rising 20 m per pixel to the east.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const TileXY t = tileAt(12, kLat, kLon);
    REQUIRE(QDir().mkpath(dir.filePath(QStringLiteral("12/%1").arg(t.x))));
    QImage dem(256, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int v = 1000 + 20 * x + 32768;
            dem.setPixelColor(x, y, QColor(v / 256, v % 256, 0));
        }
    }
    REQUIRE(dem.save(dir.filePath(QStringLiteral("12/%1/%2.png").arg(t.x).arg(t.y)), "PNG"));
    // A dark background that GDAL does not take for no data.
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(4000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    INFO("the ground before the slope: " << describe(host.centre()));
    REQUIRE(sameColour(host.centre(), dark, 12));  // the basemap really is beneath

    LayerOptions slope;
    slope.maxZoom = 12;
    slope.elevationEncoding = "terrarium";
    const std::string tiles = dir.filePath(QStringLiteral("{z}/{x}/{y}.png")).toStdString();
    const auto layer = host.engine().addLayer(LayerKind::SlopeAngle, "slope angle", tiles, slope);
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    INFO("slope over the dark basemap: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
    // And blended with what is beneath it, exactly.
    CHECK(sameColour(host.centre(), QColor(175, 40, 40), 16));

    // The same source refused without its encoding.
    LayerOptions bare;
    bare.maxZoom = 12;
    CHECK_FALSE(host.engine().addLayer(LayerKind::SlopeAspect, "no encoding", tiles, bare).valid());
}

TEST_CASE("slope drapes in the ramp colour over elevated terrain") {
    // The application always has elevation under the slope layer, and the case above has none.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const TileXY t = tileAt(12, kLat, kLon);
    REQUIRE(QDir().mkpath(dir.filePath(QStringLiteral("12/%1").arg(t.x))));
    QImage dem(256, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int v = 1000 + 20 * x + 32768;
            dem.setPixelColor(x, y, QColor(v / 256, v % 256, 0));
        }
    }
    REQUIRE(dem.save(dir.filePath(QStringLiteral("12/%1/%2.png").arg(t.x).arg(t.y)), "PNG"));
    const QColor dark(40, 40, 40);  // Pure black means no data to GDAL.
    const std::string base = writeSolidImage(dir, dark);
    const std::string grid = writeConstantGrid(dir, 1234.0);

    Host host(sa::map::createMap());
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    CameraState camera = overhead(4000.0);
    camera.focus.altM = 1234.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());
    INFO("the ground before the slope: " << describe(host.centre()));
    REQUIRE(sameColour(host.centre(), dark, 12));

    LayerOptions slope;
    slope.maxZoom = 12;
    slope.minZoom = 8;
    slope.elevationEncoding = "terrarium";
    const std::string tiles = dir.filePath(QStringLiteral("{z}/{x}/{y}.png")).toStdString();
    REQUIRE(host.engine().addLayer(LayerKind::SlopeAngle, "slope angle", tiles, slope).valid());
    REQUIRE(host.settle());
    INFO("slope over the dark basemap, on 1234 m of terrain: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
    CHECK(sameColour(host.centre(), QColor(175, 40, 40), 16));
}

namespace {

// The steep tile the cases above build.
std::string writeSteepSlopeTile(const QTemporaryDir& dir) {
    const TileXY t = tileAt(12, kLat, kLon);
    REQUIRE(QDir().mkpath(dir.filePath(QStringLiteral("12/%1").arg(t.x))));
    QImage dem(256, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int v = 1000 + 20 * x + 32768;
            dem.setPixelColor(x, y, QColor(v / 256, v % 256, 0));
        }
    }
    REQUIRE(dem.save(dir.filePath(QStringLiteral("12/%1/%2.png").arg(t.x).arg(t.y)), "PNG"));
    return dir.filePath(QStringLiteral("{z}/{x}/{y}.png")).toStdString();
}

}  // namespace

TEST_CASE("the colour-blind palette shades slope in its own colours") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string tiles = writeSteepSlopeTile(dir);
    const QColor dark(40, 40, 40);  // Pure black means no data to GDAL.
    const std::string base = writeSolidImage(dir, dark);

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(4000.0), CameraMotion::Instant);

    LayerOptions slope;
    slope.maxZoom = 12;
    slope.elevationEncoding = "terrarium";
    slope.colourBlind = true;
    REQUIRE(host.engine().addLayer(LayerKind::SlopeAngle, "slope angle", tiles, slope).valid());
    REQUIRE(host.settle());
    // Vermilion over the basemap.
    INFO("colour-blind slope over the dark basemap: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(152, 75, 14), 16));
}

TEST_CASE("the opacity of a slope layer lets the ground beneath show through") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string tiles = writeSteepSlopeTile(dir);
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(4000.0), CameraMotion::Instant);

    LayerOptions slope;
    slope.maxZoom = 12;
    slope.elevationEncoding = "terrarium";
    const auto layer = host.engine().addLayer(LayerKind::SlopeAngle, "slope angle", tiles, slope);
    REQUIRE(layer.valid());

    // Slope layers start at half opacity.
    host.engine().setLayerOpacity(layer, 0.5);
    REQUIRE(host.settle());
    INFO("at half opacity: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(107, 40, 40), 12));

    host.engine().setLayerOpacity(layer, 0.0);
    REQUIRE(host.settle());
    INFO("at none: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), dark, 12));

    host.engine().setLayerOpacity(layer, 1.0);
    REQUIRE(host.settle());
    INFO("at full: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(175, 40, 40), 16));
}

TEST_CASE("the receiver mark draws while connected, greys when stale, and goes when disconnected") {
    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    const QColor bare = host.centre();

    sa::map::OwnPositionMark mark;
    mark.position = GeoPoint{kLat, kLon, std::nullopt};
    host.engine().setOwnPosition(mark);
    REQUIRE(host.settle());
    const QColor live = host.centre();
    INFO("bare ground " << describe(bare) << ", live mark " << describe(live));
    CHECK(live.green() > 200);
    CHECK(live.blue() > 200);
    CHECK(live.red() < 130);

    // A quiet feed keeps the mark, grayed.
    mark.stale = true;
    host.engine().setOwnPosition(mark);
    REQUIRE(host.settle());
    const QColor stale = host.centre();
    INFO("stale mark " << describe(stale));
    CHECK(neutralGrey(stale));
    CHECK_FALSE(sameColour(stale, bare, 10));

    host.engine().setOwnPosition(std::nullopt);
    REQUIRE(host.settle());
    INFO("disconnected " << describe(host.centre()));
    CHECK(sameColour(host.centre(), bare));
}

TEST_CASE("an unchanged receiver mark leaves an idle map idle") {
    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    REQUIRE(host.settle());

    host.engine().setOwnPosition(std::nullopt);
    CHECK_FALSE(host.engine().wantsFrame());

    sa::map::OwnPositionMark mark;
    mark.position = GeoPoint{kLat, kLon, std::nullopt};
    host.engine().setOwnPosition(mark);
    CHECK(host.engine().wantsFrame());
    REQUIRE(host.settle());

    for (int tick = 0; tick < 3; ++tick) {
        host.engine().setOwnPosition(mark);
        CHECK_FALSE(host.engine().wantsFrame());
    }

    mark.stale = true;
    host.engine().setOwnPosition(mark);
    CHECK(host.engine().wantsFrame());
    REQUIRE(host.settle());

    host.engine().setOwnPosition(std::nullopt);
    CHECK(host.engine().wantsFrame());
    REQUIRE(host.settle());
    host.engine().setOwnPosition(std::nullopt);
    CHECK_FALSE(host.engine().wantsFrame());
}

TEST_CASE("the ground is measured true when the view is tilted over high ground") {
    // The application's case, where the scale bar measures its scale.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string grid = writeConstantGrid(dir, 1234.0);
    Host host(sa::map::createMap());

    const double mid = Host::kSize / 2.0;
    const double pixelAngle = 2.0 * std::tan(15.0 * std::numbers::pi / 180.0) / Host::kSize;
    const auto tenPixelsEastM = [&] {
        const auto a = host.engine().screenToGround(mid, mid);
        const auto b = host.engine().screenToGround(mid + 10.0, mid);
        REQUIRE(a.has_value());
        REQUIRE(b.has_value());
        return (b->lon - a->lon) * 111320.0 * std::cos(a->lat * std::numbers::pi / 180.0);
    };

    // The center ray meets the ground at the focus.
    const double onPlateauM = 10.0 * 15000.0 * pixelAngle;

    // Goes to a place with no height given.
    CameraState camera = overhead(15000.0);
    camera.pitchDeg = -55.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.engine().addLayer(LayerKind::Elevation, "constant 1234 m", grid, terrariumOptions()).valid());
    REQUIRE(host.settle());
    const double found = tenPixelsEastM();
    INFO("focused with no height, 10 px east is " << found << " m");
    CHECK_THAT(found, WithinRel(onPlateauM, 0.05));
    // And the place asked for is in the middle of the view.
    const auto middle = host.engine().screenToGround(mid, mid);
    REQUIRE(middle.has_value());
    CHECK_THAT((middle->lat - kLat) * 111320.0, WithinAbs(0.0, 60.0));
    const auto focusAltM = host.engine().camera().focus.altM;
    REQUIRE(focusAltM.has_value());
    CHECK_THAT(*focusAltM, WithinAbs(1234.0, 5.0));

    // Given the height, the same view.
    camera.focus.altM = 1234.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());
    const double onPlateau = tenPixelsEastM();
    INFO("focused on the plateau, 10 px east is " << onPlateau << " m");
    CHECK_THAT(onPlateau, WithinRel(onPlateauM, 0.05));

    // Given sea level on purpose, 1234 m under the plateau, the focus stays there.
    camera.focus.altM = 0.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());
    const double underPlateau = tenPixelsEastM();
    INFO("focused under the plateau, 10 px east is " << underPlateau << " m");
    CHECK_THAT(underPlateau,
               WithinRel(10.0 * (15000.0 - 1234.0 / std::sin(55.0 * std::numbers::pi / 180.0)) * pixelAngle, 0.05));
}

TEST_CASE("screenToGround finds the ground under the pointer and nothing in the sky") {
    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(60000.0), CameraMotion::Instant);
    REQUIRE(host.settle());

    const double mid = Host::kSize / 2.0;
    const auto centre = host.engine().screenToGround(mid, mid);
    REQUIRE(centre.has_value());
    CHECK_THAT(centre->lat, WithinAbs(kLat, 0.01));
    CHECK_THAT(centre->lon, WithinAbs(kLon, 0.01));

    // Off-center, because the center is the one point a flipped axis cannot move.
    const auto top = host.engine().screenToGround(mid, Host::kSize * 0.1);
    REQUIRE(top.has_value());
    CHECK(top->lat > centre->lat + 0.01);
    const auto left = host.engine().screenToGround(Host::kSize * 0.1, mid);
    REQUIRE(left.has_value());
    CHECK(left->lon < centre->lon - 0.01);

    // And to scale, which the direction checks cannot see.
    const auto quarter = host.engine().screenToGround(Host::kSize * 0.25, mid);
    const auto threeQuarters = host.engine().screenToGround(Host::kSize * 0.75, mid);
    REQUIRE(quarter.has_value());
    REQUIRE(threeQuarters.has_value());
    const double eastWestM = (threeQuarters->lon - quarter->lon) * 111320.0 * std::cos(kLat * std::numbers::pi / 180.0);
    INFO("the middle half of the row spans " << eastWestM << " m");
    CHECK_THAT(eastWestM, WithinRel(2.0 * 60000.0 * std::tan(15.0 * std::numbers::pi / 180.0) / 2.0, 0.03));

    // Sky has no ground position.
    CameraState horizon = overhead(2.0e6);
    horizon.pitchDeg = -12.0;
    host.engine().setCamera(horizon, CameraMotion::Instant);
    REQUIRE(host.settle());
    CHECK_FALSE(host.engine().screenToGround(mid, 2.0).has_value());
    CHECK(host.engine().screenToGround(mid, Host::kSize - 2.0).has_value());
}

TEST_CASE("imagery keeps north at the top and west on the left") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    constexpr unsigned z = 10;
    const TileXY t = tileAt(z, kLat, kLon);
    const double centreLat = tileLat(z, t.y + 0.5);
    const double centreLon = tileLon(z, t.x + 0.5);
    const QColor nw(230, 20, 20);
    const QColor ne(20, 20, 230);
    const QColor sw(20, 200, 20);
    const QColor se(230, 230, 20);
    QImage image(256, 256, QImage::Format_RGB32);
    for (int row = 0; row < 256; ++row) {
        for (int col = 0; col < 256; ++col) {
            image.setPixelColor(col, row, row < 128 ? (col < 128 ? nw : ne) : (col < 128 ? sw : se));
        }
    }
    const std::string path = writeArchive(dir, {ArchiveTile{z, t, png(image)}}, QStringLiteral("quadrants.pmtiles"));

    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "quadrants", path, basemap).valid());
    CameraState camera = overhead(30000.0);
    camera.focus = GeoPoint{centreLat, centreLon, 0.0};
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());

    constexpr int kInner = Host::kSize / 4;
    constexpr int kOuter = Host::kSize * 3 / 4;
    INFO("top " << describe(host.at(kInner, kInner)) << " " << describe(host.at(kOuter, kInner)) << ", bottom "
                << describe(host.at(kInner, kOuter)) << " " << describe(host.at(kOuter, kOuter)));
    CHECK(sameColour(host.at(kInner, kInner), nw, 30));
    CHECK(sameColour(host.at(kOuter, kInner), ne, 30));
    CHECK(sameColour(host.at(kInner, kOuter), sw, 30));
    CHECK(sameColour(host.at(kOuter, kOuter), se, 30));
}

namespace {

QByteArray glbBox(double halfWidthM, double heightM, const std::array<double, 4>& colour) {
    const auto w = static_cast<float>(halfWidthM);
    const auto h = static_cast<float>(heightM);
    const std::array<float, 24> positions{-w, 0, -w, w, 0, -w, w, 0, w, -w, 0, w,
                                          -w, h, -w, w, h, -w, w, h, w, -w, h, w};
    const std::array<std::uint16_t, 36> indices{0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                                1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    QByteArray bin(reinterpret_cast<const char*>(positions.data()), sizeof positions);
    bin.append(reinterpret_cast<const char*>(indices.data()), sizeof indices);
    while (bin.size() % 4 != 0) {
        bin.append('\0');
    }
    const QByteArray json =
        QStringLiteral(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
                       R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
                       R"("materials":[{"doubleSided":true,"pbrMetallicRoughness":{"baseColorFactor":[%1,%2,%3,%4],)"
                       R"("metallicFactor":0,"roughnessFactor":1}}],"buffers":[{"byteLength":%5}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":96,"target":34962},)"
                       R"({"buffer":0,"byteOffset":96,"byteLength":72,"target":34963}],)"
                       R"("accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC3",)"
                       R"("min":[%6,0,%6],"max":[%7,%8,%7]},)"
                       R"({"bufferView":1,"componentType":5123,"count":36,"type":"SCALAR"}]})")
            .arg(colour[0])
            .arg(colour[1])
            .arg(colour[2])
            .arg(colour[3])
            .arg(bin.size())
            .arg(-halfWidthM)
            .arg(halfWidthM)
            .arg(heightM)
            .toUtf8();
    QByteArray paddedJson = json;
    while (paddedJson.size() % 4 != 0) {
        paddedJson.append(' ');
    }
    QByteArray glb("glTF");
    putLe(glb, 2, 4);
    putLe(glb, static_cast<std::uint64_t>(12 + 8 + paddedJson.size() + 8 + bin.size()), 4);
    putLe(glb, static_cast<std::uint64_t>(paddedJson.size()), 4);
    glb.append("JSON");
    glb += paddedJson;
    putLe(glb, static_cast<std::uint64_t>(bin.size()), 4);
    glb.append("BIN", 3);
    glb.append('\0');
    glb += bin;
    return glb;
}

std::array<double, 16> enuToEcef(double latDeg, double lonDeg) {
    constexpr double a = 6378137.0;
    constexpr double f = 1.0 / 298.257223563;
    const double e2 = f * (2.0 - f);
    const double phi = latDeg * std::numbers::pi / 180.0;
    const double lambda = lonDeg * std::numbers::pi / 180.0;
    const double n = a / std::sqrt(1.0 - e2 * std::sin(phi) * std::sin(phi));
    const double x = n * std::cos(phi) * std::cos(lambda);
    const double y = n * std::cos(phi) * std::sin(lambda);
    const double z = n * (1.0 - e2) * std::sin(phi);
    return {-std::sin(lambda),
            std::cos(lambda),
            0.0,
            0.0,
            -std::sin(phi) * std::cos(lambda),
            -std::sin(phi) * std::sin(lambda),
            std::cos(phi),
            0.0,
            std::cos(phi) * std::cos(lambda),
            std::cos(phi) * std::sin(lambda),
            std::sin(phi),
            0.0,
            x,
            y,
            z,
            1.0};
}

}

TEST_CASE("a 3D Tiles tileset stands on the globe, and goes when removed") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    REQUIRE(writeFile(dir.filePath(QStringLiteral("box.glb")), glbBox(150.0, 1000.0, {0.9, 0.08, 0.08, 1.0})));
    const std::array<double, 16> transform = enuToEcef(kLat, kLon);
    QStringList numbers;
    for (const double v : transform) {
        numbers << QString::number(v, 'g', 17);
    }
    const QByteArray tileset =
        QStringLiteral(R"({"asset":{"version":"1.1"},"geometricError":400,"root":{"transform":[%1],)"
                       R"("boundingVolume":{"box":[0,0,500,150,0,0,0,150,0,0,0,500]},"geometricError":0,)"
                       R"("refine":"ADD","content":{"uri":"box.glb"}}})")
            .arg(numbers.join(QLatin1Char(',')))
            .toUtf8();
    const QString tilesetPath = dir.filePath(QStringLiteral("tileset.json"));
    REQUIRE(writeFile(tilesetPath, tileset));

    Host host(sa::map::createMap());
    std::vector<std::string> said;
    host.engine().setMessageHandler([&](const std::string& m) { said.push_back(m); });
    CameraState camera = overhead(3000.0);
    camera.focus.altM = 0.0;
    host.engine().setCamera(camera, CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE_FALSE(reddish(host.centre()));

    CHECK_FALSE(host.engine()
                    .addLayer(LayerKind::Tiles3D, "missing", dir.filePath(QStringLiteral("absent.json")).toStdString())
                    .valid());
    const auto layer = host.engine().addLayer(LayerKind::Tiles3D, "box", tilesetPath.toStdString());
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    INFO("engine said: " << (said.empty() ? std::string("nothing") : said.back()));
    INFO("the centre with the tileset: " << describe(host.centre()));
    CHECK(reddish(host.centre()));

    const QImage frame = host.image();
    int redPx = 0;
    for (int x = 0; x < Host::kSize; ++x) {
        if (reddish(frame.pixelColor(x, Host::kSize / 2))) {
            ++redPx;
        }
    }
    INFO("the box across the middle row: " << redPx << " px");
    CHECK(redPx > 130);
    CHECK(redPx < 156);

    host.engine().removeLayer(layer);
    REQUIRE(host.settle());
    CHECK_FALSE(reddish(host.centre()));
}

namespace {

void drag(MapFacade& e, unsigned button, unsigned modifiers, double fromX, double fromY, double toX, double toY) {
    sa::map::PointerEvent p;
    p.kind = sa::map::PointerEvent::Kind::Press;
    p.x = fromX;
    p.y = fromY;
    p.button = button;
    p.buttons = button;
    p.modifiers = modifiers;
    e.pointer(p);
    for (int i = 1; i <= 10; ++i) {
        p.kind = sa::map::PointerEvent::Kind::Move;
        p.x = fromX + (toX - fromX) * i / 10.0;
        p.y = fromY + (toY - fromY) * i / 10.0;
        p.button = sa::map::PointerEvent::None;
        e.pointer(p);
    }
    p.kind = sa::map::PointerEvent::Kind::Release;
    p.button = button;
    p.buttons = sa::map::PointerEvent::None;
    e.pointer(p);
}

}

TEST_CASE("the view turns and tilts by hand, whichever way a hand has to hand") {
    Host host(sa::map::createMap());
    CameraState start = overhead(20000.0);
    start.pitchDeg = -60.0;
    start.focus.altM = 0.0;
    host.engine().setCamera(start, CameraMotion::Instant);
    REQUIRE(host.settle());
    const double mid = Host::kSize / 2.0;

    using sa::map::PointerEvent;
    const std::array<std::pair<unsigned, unsigned>, 5> ways{{{PointerEvent::Middle, PointerEvent::NoModifier},
                                                             {PointerEvent::Right, PointerEvent::NoModifier},
                                                             {PointerEvent::Left, PointerEvent::Ctrl},
                                                             {PointerEvent::Left, PointerEvent::Shift},
                                                             {PointerEvent::Right, PointerEvent::Ctrl}}};
    for (const auto& [button, modifiers] : ways) {
        host.engine().setCamera(start, CameraMotion::Instant);
        host.frame();
        drag(host.engine(), button, modifiers, mid, mid, mid + 120.0, mid - 60.0);
        host.frame();
        const CameraState now = host.engine().camera();
        INFO("button " << button << " modifiers " << modifiers << ": heading " << now.headingDeg << ", pitch "
                       << now.pitchDeg);
        CHECK(std::abs(now.headingDeg - start.headingDeg) > 10.0);
        CHECK(std::abs(now.pitchDeg - start.pitchDeg) > 5.0);
        CHECK_THAT(now.rangeM, WithinRel(start.rangeM, 0.01));
    }
}

TEST_CASE("zooming out to the whole globe stands the view up, so the globe sits in the middle") {
    Host host(sa::map::createMap());
    CameraState start = overhead(45000.0);
    start.pitchDeg = -55.0;
    start.focus.altM = 0.0;
    host.engine().setCamera(start, CameraMotion::Instant);
    REQUIRE(host.settle());
    sa::map::PointerEvent wheel;
    wheel.kind = sa::map::PointerEvent::Kind::Wheel;
    wheel.x = Host::kSize / 2.0;
    wheel.y = Host::kSize / 2.0;
    wheel.wheelSteps = -1.0;
    for (int i = 0; i < 40; ++i) {
        host.engine().pointer(wheel);
        host.frame();
    }
    const CameraState out = host.engine().camera();
    INFO("range " << out.rangeM << ", pitch " << out.pitchDeg);
    REQUIRE(out.rangeM > 5.0e6);
    CHECK(out.pitchDeg < -85.0);
}

namespace {

sa::map::MapFeature boxFeature(double halfLat, double halfLon, sa::map::Rgba fill, sa::map::Rgba stroke) {
    sa::map::Geometry polygon;
    polygon.type = sa::map::GeometryType::Polygon;
    polygon.parts.push_back({GeoPoint{kLat - halfLat, kLon - halfLon, std::nullopt},
                             GeoPoint{kLat - halfLat, kLon + halfLon, std::nullopt},
                             GeoPoint{kLat + halfLat, kLon + halfLon, std::nullopt},
                             GeoPoint{kLat + halfLat, kLon - halfLon, std::nullopt}});
    sa::map::MapFeature feature;
    feature.geometries.push_back(polygon);
    feature.style.fill = fill;
    feature.style.stroke = stroke;
    feature.style.strokeWidthPx = 3.0;
    return feature;
}

}

TEST_CASE("a feature layer's polygon is filled over the ground, and hides, fades and goes on request") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE(sameColour(host.centre(), dark, 8));

    const auto layer = host.engine().addFeatureLayer(
        "boxes", {boxFeature(0.02, 0.03, sa::map::Rgba{0, 200, 0, 255}, sa::map::Rgba{255, 255, 0, 255})});
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    INFO("inside: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(0, 200, 0), 12));
    INFO("beside: " << describe(host.at(8, Host::kSize / 2)));
    CHECK(sameColour(host.at(8, Host::kSize / 2), dark, 8));

    host.engine().setLayerOpacity(layer, 0.5);
    REQUIRE(host.settle());
    INFO("half: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(20, 120, 20), 14));

    host.engine().setLayerOpacity(layer, 1.0);
    host.engine().setLayerVisible(layer, false);
    REQUIRE(host.settle());
    INFO("hidden: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), dark, 8));

    host.engine().setLayerVisible(layer, true);
    host.engine().setLayerFeatures(
        layer, {boxFeature(0.02, 0.03, sa::map::Rgba{0, 0, 220, 255}, sa::map::Rgba{255, 255, 0, 255})});
    REQUIRE(host.settle());
    INFO("replaced: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(0, 0, 220), 12));

    host.engine().removeLayer(layer);
    REQUIRE(host.settle());
    INFO("removed: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), dark, 8));
}

TEST_CASE("grid lines are labelled at the edge of the view, over the line they name") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string base = writeSolidImage(dir, QColor(40, 40, 40));
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    CHECK(host.engine().gridLabels().empty());

    host.engine().setGraticuleVisible(sa::map::Graticule::LatLon, true);
    REQUIRE(host.settle());
    const std::vector<sa::map::GridLabel> latLon = host.engine().gridLabels();
    REQUIRE_FALSE(latLon.empty());
    for (const sa::map::GridLabel& g : latLon) {
        INFO(g.text);
        CHECK_FALSE(g.utm);
        CHECK(g.at.x >= 0.0);
        CHECK(g.at.y >= 0.0);
        CHECK(g.at.x <= Host::kSize);
        CHECK(g.at.y <= Host::kSize);
    }
    const auto named = [&](const std::vector<sa::map::GridLabel>& labels, const std::string& text) {
        const auto it = std::find_if(labels.begin(), labels.end(),
                                     [&](const sa::map::GridLabel& g) { return g.text == text; });
        return it == labels.end() ? std::optional<sa::map::GridLabel>() : std::optional(*it);
    };
    const auto meridian = named(latLon, "110\xC2\xB0" "35\xE2\x80\xB2W");
    REQUIRE(meridian.has_value());
    CHECK(meridian->vertical);
    const auto onMeridian = host.engine().groundToScreen(GeoPoint{kLat, -(110.0 + 35.0 / 60.0), std::nullopt});
    REQUIRE(onMeridian.has_value());
    CHECK_THAT(meridian->at.x, WithinAbs(onMeridian->x, 3.0));
    CHECK(meridian->at.y < 2.0);
    const auto parallel = named(latLon, "44\xC2\xB0" "25\xE2\x80\xB2N");
    REQUIRE(parallel.has_value());
    CHECK_FALSE(parallel->vertical);
    const auto onParallel = host.engine().groundToScreen(GeoPoint{44.0 + 25.0 / 60.0, kLon, std::nullopt});
    REQUIRE(onParallel.has_value());
    CHECK_THAT(parallel->at.y, WithinAbs(onParallel->y, 3.0));
    CHECK(parallel->at.x < 2.0);

    host.engine().setGraticuleVisible(sa::map::Graticule::LatLon, false);
    host.engine().setGraticuleVisible(sa::map::Graticule::Utm, true);
    REQUIRE(host.settle());
    const std::vector<sa::map::GridLabel> utm = host.engine().gridLabels();
    REQUIRE_FALSE(utm.empty());
    bool easting = false;
    bool northing = false;
    for (const sa::map::GridLabel& g : utm) {
        INFO(g.text);
        CHECK(g.utm);
        easting = easting || (g.vertical && g.text.ends_with("0E"));
        northing = northing || (!g.vertical && g.text.ends_with("0N"));
    }
    CHECK(easting);
    CHECK(northing);
}

TEST_CASE("a marker stands at its point, a highlight outlines a shape, and the ground maps back to the screen") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());

    const auto centre = host.engine().groundToScreen(GeoPoint{kLat, kLon, std::nullopt});
    REQUIRE(centre.has_value());
    CHECK_THAT(centre->x, WithinAbs(Host::kSize / 2.0, 3.0));
    CHECK_THAT(centre->y, WithinAbs(Host::kSize / 2.0, 3.0));
    const auto east = host.engine().groundToScreen(GeoPoint{kLat, kLon + 0.02, std::nullopt});
    REQUIRE(east.has_value());
    CHECK(east->x > centre->x + 20.0);

    sa::map::MarkerImage image;
    image.width = 16;
    image.height = 16;
    image.rgba.assign(16 * 16 * 4, 0);
    for (std::size_t i = 0; i < 16 * 16; ++i) {
        image.rgba[i * 4] = 250;
        image.rgba[i * 4 + 3] = 255;
    }
    const int marker = host.engine().defineMarker(image);
    REQUIRE(marker >= 0);
    sa::map::Geometry point;
    point.type = sa::map::GeometryType::Point;
    point.parts.push_back({GeoPoint{kLat, kLon, std::nullopt}});
    sa::map::MapFeature feature;
    feature.geometries.push_back(point);
    feature.style.marker = marker;
    const auto layer = host.engine().addFeatureLayer("points", {feature});
    REQUIRE(host.settle());
    INFO("marker: " << describe(host.centre()));
    CHECK(reddish(host.centre()));

    host.engine().removeLayer(layer);
    sa::map::Geometry line;
    line.type = sa::map::GeometryType::Line;
    line.parts.push_back({GeoPoint{kLat, kLon - 0.05, std::nullopt}, GeoPoint{kLat, kLon + 0.05, std::nullopt}});
    host.engine().setHighlight({line});
    REQUIRE(host.settle());
    int cyan = 0;
    const QImage frame = host.image();
    for (int x = 0; x < Host::kSize; ++x) {
        for (int dy = -4; dy <= 4; ++dy) {
            const QColor px = frame.pixelColor(x, Host::kSize / 2 + dy);
            if (px.blue() > 180 && px.green() > 160 && px.red() < 120) {
                ++cyan;
                break;
            }
        }
    }
    INFO("cyan columns: " << cyan);
    CHECK(cyan > 150);

    host.engine().setHighlight({});
    REQUIRE(host.settle());
    CHECK(sameColour(host.centre(), dark, 8));
}

TEST_CASE("an image layer drapes its pixels over the box it names, and fades with its opacity") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QColor dark(40, 40, 40);
    const std::string base = writeSolidImage(dir, dark);
    Host host(sa::map::createMap());
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "dark", base, basemap).valid());
    host.engine().setCamera(overhead(20000.0), CameraMotion::Instant);
    REQUIRE(host.settle());

    sa::map::RasterOverlay image;
    image.width = 4;
    image.height = 4;
    image.west = kLon - 0.03;
    image.east = kLon + 0.03;
    image.south = kLat - 0.02;
    image.north = kLat + 0.02;
    image.rgba.assign(4 * 4 * 4, 0);
    for (std::size_t i = 0; i < 16; ++i) {
        image.rgba[i * 4 + 2] = 230;
        image.rgba[i * 4 + 3] = 255;
    }
    const auto layer = host.engine().addImageLayer("blue", image);
    REQUIRE(layer.valid());
    REQUIRE(host.settle());
    INFO("inside: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(0, 0, 230), 12));
    INFO("beside: " << describe(host.at(8, Host::kSize / 2)));
    CHECK(sameColour(host.at(8, Host::kSize / 2), dark, 8));

    host.engine().setLayerOpacity(layer, 0.5);
    REQUIRE(host.settle());
    INFO("half: " << describe(host.centre()));
    CHECK(sameColour(host.centre(), QColor(20, 20, 135), 14));

    host.engine().removeLayer(layer);
    REQUIRE(host.settle());
    CHECK(sameColour(host.centre(), dark, 8));
}

TEST_CASE("an MBTiles raster archive draws as the basemap and describes itself") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("map.mbtiles"));
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(path.toUtf8().constData(), &db) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db,
                         "CREATE TABLE metadata (name TEXT, value TEXT);"
                         "CREATE TABLE tiles (zoom_level INTEGER, tile_column INTEGER, tile_row INTEGER, tile_data BLOB);"
                         "INSERT INTO metadata VALUES ('format','png'),('minzoom','10'),('maxzoom','10'),"
                         "('attribution','Test data');",
                         nullptr, nullptr, nullptr) == SQLITE_OK);
    constexpr unsigned kZ = 10;
    const TileXY at = tileAt(kZ, kLat, kLon);
    QImage red(256, 256, QImage::Format_RGB32);
    red.fill(QColor(230, 20, 20));
    const QByteArray bytes = png(red);
    sqlite3_stmt* insert = nullptr;
    REQUIRE(sqlite3_prepare_v2(db, "INSERT INTO tiles VALUES (?, ?, ?, ?)", -1, &insert, nullptr) == SQLITE_OK);
    sqlite3_bind_int(insert, 1, static_cast<int>(kZ));
    sqlite3_bind_int64(insert, 2, at.x);
    sqlite3_bind_int64(insert, 3, (1u << kZ) - 1u - at.y);
    sqlite3_bind_blob(insert, 4, bytes.constData(), static_cast<int>(bytes.size()), SQLITE_TRANSIENT);
    REQUIRE(sqlite3_step(insert) == SQLITE_DONE);
    sqlite3_finalize(insert);
    sqlite3_close(db);

    std::string why;
    const auto info = sa::map::inspectArchive(path.toStdString(), why);
    INFO(why);
    REQUIRE(info.has_value());
    CHECK(info->raster());
    CHECK(info->maxZoom == 10);
    CHECK(info->attribution == "Test data");

    Host host(sa::map::createMap());
    host.engine().setCamera(overhead(15000.0), CameraMotion::Instant);
    REQUIRE(host.settle());
    REQUIRE_FALSE(reddish(host.centre()));
    LayerOptions basemap;
    basemap.basemap = true;
    REQUIRE(host.engine().addLayer(LayerKind::Imagery, "offline map", path.toStdString(), basemap).valid());
    REQUIRE(host.settle());
    INFO("with the archive: " << describe(host.centre()));
    CHECK(reddish(host.centre()));
}

TEST_CASE("the globe does not spin at the poles") {
    const double pole = GENERATE(90.0, -90.0);
    const bool dragging = GENERATE(false, true);
    Host host(sa::map::createMap());
    CameraState start = overhead(dragging ? 8.0e6 : 1.5e7);
    start.focus.lat = std::copysign(dragging ? 70.0 : 55.0, pole);
    start.focus.lon = -105.0;
    start.focus.altM = 0.0;
    start.headingDeg = 0.0;
    host.engine().setCamera(start, CameraMotion::Instant);
    host.frame();
    const double inner = std::copysign(84.0, pole);
    const auto angle = [&host, pole, inner] {
        const auto a = host.engine().groundToScreen(GeoPoint{pole, 0.0, 0.0});
        const auto b = host.engine().groundToScreen(GeoPoint{inner, 20.0, 0.0});
        REQUIRE(a);
        REQUIRE(b);
        return std::atan2(b->y - a->y, b->x - a->x) * 180.0 / std::numbers::pi;
    };
    const auto at = host.engine().groundToScreen(GeoPoint{std::copysign(88.0, pole), 60.0, 0.0});
    REQUIRE(at);
    sa::map::PointerEvent e;
    e.x = at->x;
    e.y = at->y;
    double before = angle();
    double worst = 0.0;
    const auto look = [&] {
        host.frame();
        const double now = angle();
        worst = std::max(worst, std::abs(std::remainder(now - before, 360.0)));
        before = now;
    };
    if (dragging) {
        e.kind = sa::map::PointerEvent::Kind::Press;
        e.button = sa::map::PointerEvent::Left;
        e.buttons = sa::map::PointerEvent::Left;
        host.engine().pointer(e);
        e.kind = sa::map::PointerEvent::Kind::Move;
        for (int i = 0; i < 120; ++i) {
            const double turn = i * 2.0 * std::numbers::pi / 60.0;
            e.x = at->x + 60.0 * std::sin(turn);
            e.y = at->y + 60.0 * (1.0 - std::cos(turn));
            host.engine().pointer(e);
            look();
        }
    } else {
        e.kind = sa::map::PointerEvent::Kind::Wheel;
        e.wheelSteps = 1.0;
        for (int i = 0; i < 10; ++i) {
            host.engine().pointer(e);
            look();
        }
    }
    const CameraState end = host.engine().camera();
    CHECK(std::abs(end.focus.lat - start.focus.lat) + std::abs(end.focus.lon - start.focus.lon) > 1.0);
    INFO("pole " << pole << ", dragging " << dragging << ", most turn in one step " << worst);
    CHECK(worst < 8.0);
}
