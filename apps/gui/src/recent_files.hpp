#pragma once

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

[[nodiscard]] inline QStringList loadRecentFiles(const QSettings &settings) {
  return settings.value(QStringLiteral("editor/recentFiles")).toStringList();
}

struct EditorSession {
  QStringList paths;
  int current = 0;
};

[[nodiscard]] inline EditorSession collectEditorSession(const QStringList &paths,
                                                        int currentIndex) {
  EditorSession session;
  for (int index = 0; index < paths.size(); ++index) {
    const QString path = QDir::cleanPath(paths.at(index).trimmed());
    if (path.isEmpty() || path == QLatin1String(".")) {
      continue;
    }
    const int stored = static_cast<int>(session.paths.indexOf(path));
    const int at = stored >= 0 ? stored : static_cast<int>(session.paths.size());
    if (stored < 0) {
      session.paths.append(path);
    }
    if (index == currentIndex) {
      session.current = at;
    }
  }
  if (session.current < 0 || session.current >= session.paths.size()) {
    session.current = 0;
  }
  return session;
}

inline void saveEditorSession(QSettings &settings, const EditorSession &session) {
  settings.setValue(QStringLiteral("editor/openFiles"), session.paths);
  settings.setValue(QStringLiteral("editor/currentFile"), session.current);
  settings.sync();
}

[[nodiscard]] inline EditorSession loadEditorSession(const QSettings &settings) {
  return collectEditorSession(settings.value(QStringLiteral("editor/openFiles")).toStringList(),
                              settings.value(QStringLiteral("editor/currentFile"), 0).toInt());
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