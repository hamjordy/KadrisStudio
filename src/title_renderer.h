#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QString>

namespace KadrisTitles {

enum class Position { Top, Center, LowerThird };

struct Title {
    QString text;
    int pixelSize = 96; // On a 1920x1080 canvas.
    QColor color = Qt::white;
    Position position = Position::Center;
};

// A transparent full-frame picture with outlined, word-wrapped text.
inline QImage render(const Title &title)
{
    QImage image(1920, 1080, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QFont font;
    font.setPixelSize(title.pixelSize);
    font.setBold(true);

    const QRect safe(96, 54, 1728, 972);
    const int horizontal = Qt::AlignHCenter | Qt::TextWordWrap;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    QRect bounds = painter.boundingRect(safe, horizontal, title.text);
    if (title.position == Position::Top)
        bounds.moveTop(safe.top());
    else if (title.position == Position::LowerThird)
        bounds.moveBottom(safe.bottom() - 60);
    else
        bounds.moveTop(safe.center().y() - bounds.height() / 2);

    // A dark outline keeps the text readable on bright footage.
    const QColor outline = title.color.lightness() < 64 ? Qt::white : Qt::black;
    const int offset = qMax(2, title.pixelSize / 24);
    painter.setPen(outline);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            if (dx || dy)
                painter.drawText(bounds.translated(dx * offset, dy * offset), horizontal, title.text);
    painter.setPen(title.color);
    painter.drawText(bounds, horizontal, title.text);
    return image;
}

} // namespace KadrisTitles
