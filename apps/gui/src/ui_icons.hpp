#pragma once

#include <QByteArray>
#include <QFile>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

inline QIcon lucideIcon(const char *name, const QPalette &palette, int size = 20) {
  QFile file(QStringLiteral(":/icons/") + QString::fromLatin1(name) + QStringLiteral(".svg"));
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }

  auto pixmapFor = [&](const QColor &color) {
    file.seek(0);
    QByteArray svg = file.readAll();
    svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
    QSvgRenderer renderer(svg);
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    renderer.render(&painter, pixmap.rect());
    painter.end();
    return pixmap;
  };

  QIcon icon;
  const QPixmap normal = pixmapFor(palette.color(QPalette::WindowText));
  icon.addPixmap(normal, QIcon::Normal, QIcon::Off);
  icon.addPixmap(normal, QIcon::Normal, QIcon::On);
  icon.addPixmap(normal, QIcon::Active, QIcon::Off);
  icon.addPixmap(normal, QIcon::Selected, QIcon::Off);
  icon.addPixmap(pixmapFor(palette.color(QPalette::PlaceholderText)), QIcon::Disabled, QIcon::Off);
  return icon;
}
