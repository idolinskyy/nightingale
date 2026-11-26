#pragma once

#include <QByteArray>
#include <QFile>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

[[nodiscard]] inline QPixmap lucidePixmap(const char *name, const QColor &color, int size = 20) {
  QFile file(QStringLiteral(":/icons/") + QString::fromLatin1(name) + QStringLiteral(".svg"));
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  QByteArray svg = file.readAll();
  svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
  QSvgRenderer renderer(svg);
  if (!renderer.isValid()) {
    return {};
  }
  QPixmap pixmap(size, size);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  renderer.render(&painter, pixmap.rect());
  return pixmap;
}

inline QIcon lucideIcon(const char *name, const QPalette &palette, int size = 20) {
  const QPixmap normal = lucidePixmap(name, palette.color(QPalette::WindowText), size);
  if (normal.isNull()) {
    return {};
  }
  QIcon icon;
  icon.addPixmap(normal, QIcon::Normal, QIcon::Off);
  icon.addPixmap(normal, QIcon::Normal, QIcon::On);
  icon.addPixmap(normal, QIcon::Active, QIcon::Off);
  icon.addPixmap(normal, QIcon::Selected, QIcon::Off);
  icon.addPixmap(lucidePixmap(name, palette.color(QPalette::PlaceholderText), size),
                 QIcon::Disabled, QIcon::Off);
  return icon;
}
