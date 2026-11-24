#pragma once

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

[[nodiscard]] inline QStringList loadRecentFiles(const QSettings &settings) {
  return settings.value(QStringLiteral("editor/recentFiles")).toStringList();
}

inline void rememberRecentFile(QSettings &settings, const QString &path) {
  const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
  QStringList files = loadRecentFiles(settings);
  files.removeAll(absolute);
  files.prepend(absolute);
  while (files.size() > 10) {
    files.removeLast();
  }
  settings.setValue(QStringLiteral("editor/recentFiles"), files);
}