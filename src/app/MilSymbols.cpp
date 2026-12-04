#include "MilSymbols.h"

#include <QCache>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QSvgRenderer>

#include <quickjs.h>

#include <cmath>

namespace sa::app::milsymbols {
namespace {

constexpr const char* kBridge = R"JS(
globalThis.__symbol = function (sidc, size, options) {
  var o = JSON.parse(options);
  o.size = size;
  var s = new ms.Symbol(sidc, o);
  var a = s.getAnchor();
  var z = s.getSize();
  return JSON.stringify({ svg: s.asSVG(), w: z.width, h: z.height, ax: a.x, ay: a.y, valid: s.isValid() });
};
)JS";

struct Drawn {
    QString svg;
    QSizeF size;
    QPointF anchor;
    bool valid = false;
};

class Engine {
public:
    Engine() {
        QFile file(QStringLiteral(":/milsym/milsymbol.js"));
        if (!file.open(QIODevice::ReadOnly)) {
            return;
        }
        const QByteArray source = file.readAll();
        rt_ = JS_NewRuntime();
        JS_SetMemoryLimit(rt_, 256u << 20);
        ctx_ = JS_NewContext(rt_);
        JSValue lib = JS_Eval(ctx_, source.constData(), static_cast<std::size_t>(source.size()), "milsymbol.js", JS_EVAL_TYPE_GLOBAL);
        const bool libOk = !JS_IsException(lib);
        JS_FreeValue(ctx_, lib);
        JSValue bridge = JS_Eval(ctx_, kBridge, std::strlen(kBridge), "bridge.js", JS_EVAL_TYPE_GLOBAL);
        const bool bridgeOk = !JS_IsException(bridge);
        JS_FreeValue(ctx_, bridge);
        if (!libOk || !bridgeOk) {
            JSValue error = JS_GetException(ctx_);
            JS_FreeValue(ctx_, error);
            return;
        }
        JSValue global = JS_GetGlobalObject(ctx_);
        fn_ = JS_GetPropertyStr(ctx_, global, "__symbol");
        JS_FreeValue(ctx_, global);
        ready_ = JS_IsFunction(ctx_, fn_);
    }

    ~Engine() {
        if (ctx_ != nullptr) {
            JS_FreeValue(ctx_, fn_);
            JS_FreeContext(ctx_);
        }
        if (rt_ != nullptr) {
            JS_FreeRuntime(rt_);
        }
    }

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool ready() const { return ready_; }

    Drawn draw(const QString& sidc, double size, const QByteArray& options) {
        Drawn out;
        if (!ready_) {
            return out;
        }
        const QByteArray code = sidc.toUtf8();
        JSValue args[3] = {JS_NewStringLen(ctx_, code.constData(), static_cast<std::size_t>(code.size())), JS_NewFloat64(ctx_, size),
                           JS_NewStringLen(ctx_, options.constData(), static_cast<std::size_t>(options.size()))};
        JSValue result = JS_Call(ctx_, fn_, JS_UNDEFINED, 3, args);
        for (JSValue& arg : args) {
            JS_FreeValue(ctx_, arg);
        }
        if (JS_IsException(result)) {
            JSValue error = JS_GetException(ctx_);
            JS_FreeValue(ctx_, error);
            return out;
        }
        std::size_t length = 0;
        const char* text = JS_ToCStringLen(ctx_, &length, result);
        if (text != nullptr) {
            const QJsonObject json = QJsonDocument::fromJson(QByteArray(text, static_cast<qsizetype>(length))).object();
            out.svg = json.value(QStringLiteral("svg")).toString();
            out.size = QSizeF(json.value(QStringLiteral("w")).toDouble(), json.value(QStringLiteral("h")).toDouble());
            out.anchor = QPointF(json.value(QStringLiteral("ax")).toDouble(), json.value(QStringLiteral("ay")).toDouble());
            out.valid = json.value(QStringLiteral("valid")).toBool();
            JS_FreeCString(ctx_, text);
        }
        JS_FreeValue(ctx_, result);
        return out;
    }

private:
    JSRuntime* rt_ = nullptr;
    JSContext* ctx_ = nullptr;
    JSValue fn_ = JS_UNDEFINED;
    bool ready_ = false;
};

QMutex& lock() {
    static QMutex mutex;
    return mutex;
}

Engine& engine() {
    static Engine instance;
    return instance;
}

QByteArray optionsJson(const milsym::Symbol& symbol) {
    QJsonObject o;
    for (const auto& [name, value] : milsym::renderOptions(symbol)) {
        o.insert(QString::fromStdString(name), QString::fromStdString(value));
    }
    o.insert(QStringLiteral("outlineWidth"), 3);
    o.insert(QStringLiteral("outlineColor"), QStringLiteral("rgba(255,255,255,0.85)"));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QString cacheKey(const milsym::Symbol& symbol, double size, double dpr) {
    QString key = QString::fromStdString(symbol.sidc) + QLatin1Char('|') + QString::number(size) + QLatin1Char('|') + QString::number(dpr);
    for (const auto& m : symbol.modifiers) {
        key += QLatin1Char('|') + QString::fromStdString(m.code) + QLatin1Char('=') + QString::fromStdString(m.value);
    }
    return key;
}

}

bool available() {
    QMutexLocker guard(&lock());
    return engine().ready();
}

QString svg(const milsym::Symbol& symbol, double size) {
    QMutexLocker guard(&lock());
    return engine().draw(QString::fromStdString(symbol.sidc), size, optionsJson(symbol)).svg;
}

Rendered render(const milsym::Symbol& symbol, double size, double devicePixelRatio) {
    static QCache<QString, Rendered> cache(512);
    const QString key = cacheKey(symbol, size, devicePixelRatio);
    QMutexLocker guard(&lock());
    if (const Rendered* hit = cache.object(key)) {
        return *hit;
    }
    const Drawn drawn = engine().draw(QString::fromStdString(symbol.sidc), size, optionsJson(symbol));
    Rendered out;
    out.valid = drawn.valid;
    if (drawn.svg.isEmpty() || drawn.size.isEmpty()) {
        return out;
    }
    QSvgRenderer renderer(drawn.svg.toUtf8());
    const QSize pixels(static_cast<int>(std::ceil(drawn.size.width() * devicePixelRatio)),
                       static_cast<int>(std::ceil(drawn.size.height() * devicePixelRatio)));
    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(pixels)));
    }
    image.setDevicePixelRatio(devicePixelRatio);
    out.image = image;
    out.anchor = drawn.anchor;
    cache.insert(key, new Rendered(out));
    return out;
}

QIcon icon(const QString& sidc, int px) {
    milsym::Symbol symbol;
    symbol.sidc = sidc.toStdString();
    const Rendered r = render(symbol, px * 0.6, 2.0);
    if (r.image.isNull()) {
        return {};
    }
    QImage square(QSize(px * 2, px * 2), QImage::Format_ARGB32_Premultiplied);
    square.fill(Qt::transparent);
    {
        QPainter painter(&square);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF logical = QSizeF(r.image.size()) / 2.0;
        const double scale = std::min(px / logical.width(), px / logical.height());
        const QSizeF fit = logical * scale * 2.0;
        painter.drawImage(QRectF(QPointF((px * 2 - fit.width()) / 2, (px * 2 - fit.height()) / 2), fit), r.image);
    }
    square.setDevicePixelRatio(2.0);
    return QIcon(QPixmap::fromImage(square));
}

}
