#pragma once

#include <core/diagnostic.hpp>

#include <QTreeWidget>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct InputEcho {
  std::size_t at = 0;
  std::string text;
};

struct InputHistory {
  std::vector<std::string> entries;
  int index = -1;
  std::string draft;

  void clear() {
    entries.clear();
    index = -1;
    draft.clear();
  }

  void push(std::string text) {
    entries.push_back(std::move(text));
    index = -1;
    draft.clear();
  }

  [[nodiscard]] std::optional<std::string> older(const std::string &current) {
    if (entries.empty()) {
      return std::nullopt;
    }
    if (index < 0) {
      draft = current;
      index = static_cast<int>(entries.size()) - 1;
    } else if (index > 0) {
      --index;
    }
    return entries[static_cast<std::size_t>(index)];
  }

  [[nodiscard]] std::optional<std::string> newer() {
    if (index < 0) {
      return std::nullopt;
    }
    if (index + 1 >= static_cast<int>(entries.size())) {
      index = -1;
      return draft;
    }
    ++index;
    return entries[static_cast<std::size_t>(index)];
  }
};

[[nodiscard]] inline std::string echoSubmittedInput(std::string_view submitted) {
  if (submitted.empty()) {
    return "› \n";
  }
  std::string echoed;
  std::size_t start = 0;
  while (start <= submitted.size()) {
    const std::size_t end = submitted.find('\n', start);
    const std::string_view line =
      submitted.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    if (end == std::string_view::npos && line.empty() && start > 0) {
      break;
    }
    echoed += "› ";
    echoed.append(line);
    echoed.push_back('\n');
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  return echoed;
}

[[nodiscard]] inline std::string mergeProgramOutput(std::string_view output,
                                                    const std::vector<InputEcho> &echoes) {
  std::string merged;
  std::size_t cursor = 0;
  for (const InputEcho &echo : echoes) {
    const std::size_t at = std::min(echo.at, output.size());
    if (at > cursor) {
      merged.append(output.substr(cursor, at - cursor));
      cursor = at;
    }
    merged.append(echo.text);
  }
  if (cursor < output.size()) {
    merged.append(output.substr(cursor));
  }
  return merged;
}

[[nodiscard]] inline bool acceptsProgramInput(bool debugPaused, bool inputWaiting) {
  return !debugPaused || inputWaiting;
}

inline void fillDebugTree(QTreeWidget *tree, const ngl::core::DebugSnapshot &snapshot) {
  QString key = QStringLiteral("г\n");
  for (const ngl::core::DebugVariable &variable : snapshot.globals) {
    key +=
      QString::fromStdString(variable.name + '\n' + variable.value + '\n' + variable.type + '\n');
  }
  for (const ngl::core::DebugFrame &frame : snapshot.stack) {
    key += QString::fromStdString(frame.name) +
           QStringLiteral("|%1|%2\n").arg(frame.line).arg(frame.callLine);
    for (const ngl::core::DebugVariable &variable : frame.locals) {
      key += QString::fromStdString(variable.name + '\n' + variable.value + '\n');
    }
  }
  key += QString::fromStdString(snapshot.path);
  if (tree->property("snapshot").toString() == key) {
    return;
  }
  tree->setProperty("snapshot", key);
  tree->clear();
  const QString path = QString::fromStdString(snapshot.path);
  auto *globals = new QTreeWidgetItem(tree, {QStringLiteral("Загальні")});
  globals->setData(0, Qt::UserRole + 1, 0);
  for (const ngl::core::DebugVariable &variable : snapshot.globals) {
    auto *item = new QTreeWidgetItem(globals, {QStringLiteral("%1: %2 (%3)")
                                                 .arg(QString::fromStdString(variable.name),
                                                      QString::fromStdString(variable.value),
                                                      QString::fromStdString(variable.type))});
    item->setData(0, Qt::UserRole, QString::fromStdString(variable.value));
    item->setData(0, Qt::UserRole + 1, 0);
  }
  for (std::size_t index = 0; index < snapshot.stack.size(); ++index) {
    const ngl::core::DebugFrame &frame = snapshot.stack[index];
    const bool current = index + 1 == snapshot.stack.size();
    const int line = current ? frame.line : frame.callLine;
    auto *item = new QTreeWidgetItem(
      tree, {QStringLiteral("%1, рядок %2").arg(QString::fromStdString(frame.name)).arg(line)});
    item->setData(0, Qt::UserRole + 1, line);
    item->setData(0, Qt::UserRole + 2, path);
    for (const ngl::core::DebugVariable &variable : frame.locals) {
      auto *local = new QTreeWidgetItem(
        item, {QStringLiteral("%1: %2 (%3)")
                 .arg(QString::fromStdString(variable.name), QString::fromStdString(variable.value),
                      QString::fromStdString(variable.type))});
      local->setData(0, Qt::UserRole, QString::fromStdString(variable.value));
      local->setData(0, Qt::UserRole + 1, 0);
    }
  }
  tree->expandAll();
}
