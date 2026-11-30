#pragma once

#include <core/engine.hpp>

#include <QDateTime>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QObject>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class SourceChecker : public QObject {
public:
  using Callback = std::function<void(const ngl::core::RunResult &)>;
  using Check = std::function<ngl::core::RunResult(const std::string &)>;

  SourceChecker(QPlainTextEdit *editor, Callback callback, QObject *parent = nullptr,
                int delay = 350, Check check = {})
      : QObject(parent), editor_(editor), callback_(std::move(callback)), check_(std::move(check)) {
    if (!check_) {
      check_ = [](const std::string &source) {
        ngl::core::Engine engine;
        return engine.check(source);
      };
    }
    timer_.setSingleShot(true);
    timer_.setInterval(delay);
    watch_.setInterval(delay < 50 ? 50 : delay);
    lastText_ = editor_->toPlainText();
    connect(editor, &QPlainTextEdit::textChanged, this, [this] {
      if (!editor_) {
        return;
      }
      const QString text = editor_->toPlainText();
      if (text == lastText_) {
        return;
      }
      lastText_ = text;
      schedule();
    });
    connect(&timer_, &QTimer::timeout, this, [this] { start(); });
    connect(&watch_, &QTimer::timeout, this, [this] { watchIncludes(); });
  }

  void schedule() {
    ++revision_;
    timer_.start();
  }

  void invalidate() {
    ++revision_;
    timer_.stop();
  }

  [[nodiscard]] std::uint64_t revision() const { return revision_; }

private:
  void start() {
    if (!editor_) {
      return;
    }
    const std::string source = editor_->toPlainText().toStdString();
    const std::uint64_t revision = revision_;
    const Check check = check_;
    auto *watcher = new QFutureWatcher<ngl::core::RunResult>(this);
    connect(watcher, &QFutureWatcher<ngl::core::RunResult>::finished, this,
            [this, watcher, revision] {
              ngl::core::RunResult result;
              try {
                result = watcher->result();
              } catch (...) {
                result.status = ngl::core::RunStatus::Error;
                result.diagnostics.push_back(ngl::core::Diagnostic{
                  "Не вдалося перевірити програму.", 1, 1, ngl::core::SourceSpan{1, 1, 1, 1}});
              }
              watcher->deleteLater();
              if (revision == revision_) {
                rememberIncludes(result);
                callback_(result);
              }
            });
    watcher->setFuture(QtConcurrent::run([source, check] { return check(source); }));
  }

  void rememberIncludes(const ngl::core::RunResult &result) {
    stamps_.clear();
    for (const std::string &path : result.included) {
      const QFileInfo info(QString::fromStdString(path));
      stamps_.push_back(Stamp{path, info.exists() ? info.lastModified() : QDateTime{}});
    }
    if (stamps_.empty()) {
      watch_.stop();
    } else if (!watch_.isActive()) {
      watch_.start();
    }
  }

  void watchIncludes() {
    if (!editor_) {
      return;
    }
    for (Stamp &stamp : stamps_) {
      const QFileInfo info(QString::fromStdString(stamp.path));
      const QDateTime modified = info.exists() ? info.lastModified() : QDateTime{};
      if (modified != stamp.modified) {
        stamp.modified = modified;
        schedule();
        return;
      }
    }
  }

  struct Stamp {
    std::string path;
    QDateTime modified;
  };

  QPointer<QPlainTextEdit> editor_;
  Callback callback_;
  Check check_;
  QTimer timer_;
  QTimer watch_;
  QString lastText_;
  std::vector<Stamp> stamps_;
  std::uint64_t revision_ = 0;
};