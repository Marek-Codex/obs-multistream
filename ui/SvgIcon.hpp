#pragma once

#include "multistream_ffi.h"

#include <QColor>
#include <QFont>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRectF>
#include <QString>

namespace SvgIcon {

inline QString take_str(char *p)
{
    if (!p) return {};
    QString s = QString::fromUtf8(p);
    multistream_free_string(p);
    return s;
}

inline QJsonObject parse_json_obj(char *raw)
{
    return QJsonDocument::fromJson(take_str(raw).toUtf8()).object();
}

inline QJsonObject find_platform(const QJsonArray &platforms, const QString &id)
{
    for (const auto &v : platforms) {
        const QJsonObject o = v.toObject();
        if (o["id"].toString() == id) return o;
    }
    return {};
}

inline QPainterPath build_path(const QString &ops_json, qreal ox, qreal oy, qreal size)
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    const QJsonArray arr = QJsonDocument::fromJson(ops_json.toUtf8()).array();
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        const QString op = o["op"].toString();
        if (op == "move_to") {
            path.moveTo(ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "line_to") {
            path.lineTo(ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "cubic_to") {
            path.cubicTo(
                ox + o["x1"].toDouble() * size, oy + o["y1"].toDouble() * size,
                ox + o["x2"].toDouble() * size, oy + o["y2"].toDouble() * size,
                ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "close") {
            path.closeSubpath();
        }
    }
    return path;
}

/// Renders a built-in UI icon via QPainterPath (2x HiDPI cached, zero Qt6Svg.dll).
inline QIcon ui_icon(const QString &name, int px, const QColor &color)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QString("%1|%2|%3").arg(name).arg(px).arg(color.name(QColor::HexArgb));
    if (!cache.contains(key)) {
        const QString ops = take_str(multistream_get_ui_icon_ops_json(name.toUtf8().constData()));
        QPixmap pm(px * 2, px * 2);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(2.0, 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPath(build_path(ops, 0.0, 0.0, px));
        p.end();
        pm.setDevicePixelRatio(2.0);
        cache.insert(key, pm);
    }
    return QIcon(cache.value(key));
}

/// Renders a rounded brand tile with crisp centered vector icon (2x HiDPI cached).
inline QPixmap brand_tile(const QString &platform_id,
                          const QString &bg_hex,
                          const QString &ink_hex,
                          const QString &svg_path,
                          const QString &view_box,
                          const QString &abbr,
                          bool dark_border,
                          int width = 28,
                          int height = 24)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QString("%1|%2x%3").arg(platform_id).arg(width).arg(height);
    if (cache.contains(key)) {
        return cache.value(key);
    }

    const QColor bg = bg_hex.isEmpty() ? QColor("#3CA0FF") : QColor(bg_hex);
    const QColor ink = ink_hex.isEmpty() ? QColor("#FFFFFF") : QColor(ink_hex);

    QPixmap pm(width * 2, height * 2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(2.0, 2.0);

    const QRectF rect(dark_border ? 0.5 : 0.0,
                      dark_border ? 0.5 : 0.0,
                      width - (dark_border ? 1.0 : 0.0),
                      height - (dark_border ? 1.0 : 0.0));
    p.setBrush(bg);
    if (dark_border) {
        p.setPen(QPen(QColor("#3A4252"), 1.0));
    } else {
        p.setPen(Qt::NoPen);
    }
    p.drawRoundedRect(rect, 5.0, 5.0);

    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    bool drew_svg = false;
    if (!svg_path.isEmpty() && !view_box.isEmpty()) {
        const QString ops = take_str(multistream_get_svg_ops_json(
            svg_path.toUtf8().constData(), view_box.toUtf8().constData()));
        if (ops.size() > 4) {
            const qreal glyph = qMin(width, height) * 0.60;
            const qreal ox = (width - glyph) * 0.5;
            const qreal oy = (height - glyph) * 0.5;
            p.drawPath(build_path(ops, ox, oy, glyph));
            drew_svg = true;
        }
    }
    if (!drew_svg) {
        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(qMax(9, qRound(height * 0.38)));
        p.setFont(f);
        p.setPen(ink);
        p.drawText(QRectF(0, 0, width, height), Qt::AlignCenter, abbr.left(2).toUpper());
    }
    p.end();
    pm.setDevicePixelRatio(2.0);
    cache.insert(key, pm);
    return pm;
}

/// Renders a subtle glowing status lamp dot.
inline QPixmap status_lamp(const QColor &color, bool lit, int size = 10)
{
    QPixmap pm(size * 2, size * 2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(2.0, 2.0);
    const qreal r = size * 0.34;
    const QPointF c(size * 0.5, size * 0.5);
    if (lit) {
        QColor glow = color;
        glow.setAlpha(75);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(c, size * 0.48, size * 0.48);
        p.setBrush(color);
        p.drawEllipse(c, r, r);
    } else {
        QColor dim = color;
        dim.setAlpha(95);
        p.setPen(Qt::NoPen);
        p.setBrush(dim);
        p.drawEllipse(c, r, r);
    }
    p.end();
    pm.setDevicePixelRatio(2.0);
    return pm;
}

} // namespace SvgIcon
