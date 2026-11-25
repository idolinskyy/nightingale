#pragma once

#include <core/engine.hpp>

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
                callback_(result);
              }
            });
    watcher->setFuture(QtConcurrent::run([source, check] { return check(source); }));
  }

  QPointer<QPlainTextEdit> editor_;
  Callback callback_;
  Check check_;
  QTimer timer_;
  QString lastText_;
  std::uint64_t revision_ = 0;
};