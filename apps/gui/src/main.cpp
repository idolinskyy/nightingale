#include <core/engine.hpp>

#include "code_editor.hpp"
#include "editor_settings.hpp"
#include "line_highlighter.hpp"
#include "recent_files.hpp"
#include "run_program.hpp"
#include "source_checker.hpp"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFutureWatcher>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTextBlock>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <atomic>
#include <memory>
#include <mutex>
#include <streambuf>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

struct SharedRun {
  std::mutex mutex;
  std::string output;
  std::vector<ngl::core::Diagnostic> diagnostics;
  ngl::core::RunStatus status = ngl::core::RunStatus::Ok;
  bool done = false;
};

class SharedBuf : public std::streambuf {
public:
  explicit SharedBuf(std::shared_ptr<SharedRun> shared) : shared_(std::move(shared)) {}

protected:
  int_type overflow(int_type character) override {
    if (traits_type::eq_int_type(character, traits_type::eof())) {
      return traits_type::eof();
    }
    const char byte = static_cast<char>(traits_type::to_char_type(character));
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->output.push_back(byte);
    return character;
  }

  std::streamsize xsputn(const char *data, std::streamsize count) override {
    if (count <= 0 || data == nullptr) {
      return 0;
    }
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->output.append(data, static_cast<std::size_t>(count));
    return count;
  }

private:
  std::shared_ptr<SharedRun> shared_;
};

class IdeWindow : public QMainWindow {
public:
  IdeWindow() {
    setWindowTitle(QStringLiteral("Соловей"));
    resize(980, 680);

    editor_ = new CodeEditor(this);
    output_ = new QPlainTextEdit(this);
    input_ = new QPlainTextEdit(this);
    errors_ = new QListWidget(this);
    output_->setReadOnly(true);
    output_->setPlaceholderText(QStringLiteral("Вивід програми"));
    input_->setPlaceholderText(QStringLiteral("Введення"));
    errors_->setAlternatingRowColors(true);

    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    editor_->setFont(loadEditorFont(settings));
    output_->setFont(defaultEditorFont());
    input_->setFont(defaultEditorFont());
    highlighter_ =
      new LineHighlighter(editor_->document(), editor_->palette().color(QPalette::Base));
    highlighter_->setParent(this);

    auto *outputPanel = new QWidget(this);
    auto *outputLayout = new QVBoxLayout(outputPanel);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    outputLayout->addWidget(output_);
    outputLayout->addWidget(new QLabel(QStringLiteral("Введення"), outputPanel));
    input_->setMaximumHeight(110);
    outputLayout->addWidget(input_);

    auto *bottom = new QSplitter(Qt::Horizontal, this);
    bottom->addWidget(outputPanel);
    bottom->addWidget(errors_);
    bottom->setStretchFactor(0, 3);
    bottom->setStretchFactor(1, 2);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(editor_);
    splitter->addWidget(bottom);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);
    setCentralWidget(splitter);

    auto *openAction = new QAction(QStringLiteral("Відкрити"), this);
    openAction->setShortcut(QKeySequence::Open);
    auto *saveAction = new QAction(QStringLiteral("Зберегти"), this);
    saveAction->setShortcut(QKeySequence::Save);
    auto *saveAsAction = new QAction(QStringLiteral("Зберегти як…"), this);
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    runAction_ = new QAction(QStringLiteral("Запустити"), this);
    runAction_->setShortcut(Qt::Key_F5);
    stopAction_ = new QAction(QStringLiteral("Зупинити"), this);
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    stopAction_->setEnabled(false);

    auto *fileMenu = menuBar()->addMenu(QStringLiteral("Файл"));
    fileMenu->addAction(openAction);
    recentMenu_ = fileMenu->addMenu(QStringLiteral("Останні файли"));
    updateRecentMenu();
    fileMenu->addAction(saveAction);
    fileMenu->addAction(saveAsAction);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("Вийти"), this, &QWidget::close);
    auto *editMenu = menuBar()->addMenu(QStringLiteral("Редагування"));
    auto *findAction = editMenu->addAction(QStringLiteral("Знайти"));
    findAction->setShortcut(QKeySequence::Find);
    auto *formatAction = editMenu->addAction(QStringLiteral("Форматувати"));
    formatAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    auto *declarationAction = editMenu->addAction(QStringLiteral("Перейти до оголошення"));
    declarationAction->setShortcut(QKeySequence(Qt::Key_F12));
    auto *runMenu = menuBar()->addMenu(QStringLiteral("Виконання"));
    runMenu->addAction(runAction_);
    runMenu->addAction(stopAction_);
    auto *settingsMenu = menuBar()->addMenu(QStringLiteral("Налаштування"));
    auto *settingsAction = settingsMenu->addAction(QStringLiteral("Шрифт програми…"));

    auto *toolbar = addToolBar(QStringLiteral("Дії"));
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addAction(runAction_);
    toolbar->addAction(stopAction_);

    searchBar_ = addToolBar(QStringLiteral("Пошук"));
    searchBar_->setMovable(false);
    searchInput_ = new QLineEdit(searchBar_);
    searchInput_->setPlaceholderText(QStringLiteral("Знайти"));
    searchBar_->addWidget(searchInput_);
    auto *previousMatch = searchBar_->addAction(style()->standardIcon(QStyle::SP_ArrowUp),
                                                QStringLiteral("Попередній збіг"));
    auto *nextMatch = searchBar_->addAction(style()->standardIcon(QStyle::SP_ArrowDown),
                                            QStringLiteral("Наступний збіг"));
    auto *closeSearch = searchBar_->addAction(style()->standardIcon(QStyle::SP_DialogCloseButton),
                                              QStringLiteral("Закрити пошук"));
    searchBar_->hide();

    cursorLabel_ = new QLabel(QStringLiteral("Рядок 1, стовпець 1"), this);
    statusLabel_ = new QLabel(QStringLiteral("Готово"), this);
    statusBar()->addWidget(cursorLabel_, 1);
    statusBar()->addPermanentWidget(statusLabel_);

    timer_ = new QTimer(this);
    timer_->setInterval(50);

    connect(openAction, &QAction::triggered, this, [this] { openFile(); });
    connect(saveAction, &QAction::triggered, this, [this] { saveFile(false); });
    connect(saveAsAction, &QAction::triggered, this, [this] { saveFile(true); });
    connect(settingsAction, &QAction::triggered, this, [this] { configureEditor(); });
    connect(formatAction, &QAction::triggered, this, [this] { formatSource(); });
    connect(findAction, &QAction::triggered, this, [this] {
      searchBar_->show();
      const QString selected = editor_->textCursor().selectedText();
      if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        searchInput_->setText(selected);
      }
      searchInput_->setFocus();
      searchInput_->selectAll();
    });
    connect(searchInput_, &QLineEdit::returnPressed, this, [this] { search(false); });
    connect(previousMatch, &QAction::triggered, this, [this] { search(true); });
    connect(nextMatch, &QAction::triggered, this, [this] { search(false); });
    connect(closeSearch, &QAction::triggered, this, [this] {
      searchBar_->hide();
      editor_->setFocus();
    });
    connect(declarationAction, &QAction::triggered, this, [this] { goToDeclaration(); });
    connect(runAction_, &QAction::triggered, this, [this] { runProgram(); });
    connect(stopAction_, &QAction::triggered, this, [this] { stop_.store(true); });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] {
      editor_->setDiagnostics({});
      errors_->clear();
      if (!loading_) {
        dirty_ = true;
        updateTitle();
      }
    });
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateCursor(); });
    connect(errors_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { jumpTo(item); });
    connect(timer_, &QTimer::timeout, this, [this] { pollRun(); });

    loading_ = true;
    QFile sample(QStringLiteral(":/examples/можливості.слв"));
    if (sample.open(QIODevice::ReadOnly)) {
      editor_->setPlainText(QString::fromUtf8(sample.readAll()));
    }
    loading_ = false;
    dirty_ = false;
    checker_ = new SourceChecker(
      editor_,
      [this](const ngl::core::RunResult &result) {
        if (!running_) {
          showDiagnostics(result.diagnostics);
          ngl::core::Engine engine;
          editor_->setCompletionData(engine.keywords(), result.symbols,
                                     editor_->toPlainText().toStdString());
        }
      },
      this);
    ngl::core::Engine engine;
    editor_->setCompletionData(engine.keywords(), {}, editor_->toPlainText().toStdString());
    checker_->schedule();
    updateTitle();
    updateCursor();
  }

  ~IdeWindow() override {
    stop_.store(true);
    joinWorker();
  }

protected:
  void closeEvent(QCloseEvent *event) override {
    if (!confirmDiscard()) {
      event->ignore();
      return;
    }
    stop_.store(true);
    joinWorker();
    QMainWindow::closeEvent(event);
  }

private:
  void formatSource() {
    const std::string source = editor_->toPlainText().toStdString();
    const std::uint64_t revision = checker_->revision();
    auto *watcher = new QFutureWatcher<ngl::core::FormatResult>(this);
    connect(watcher, &QFutureWatcher<ngl::core::FormatResult>::finished, this,
            [this, watcher, revision] {
              ngl::core::FormatResult result;
              try {
                result = watcher->result();
              } catch (...) {
                result.status = ngl::core::RunStatus::Error;
              }
              watcher->deleteLater();
              if (revision != checker_->revision()) {
                return;
              }
              if (result.status != ngl::core::RunStatus::Ok) {
                showDiagnostics(result.diagnostics);
                statusLabel_->setText(QStringLiteral("Не вдалося відформатувати"));
                return;
              }
              editor_->applyFormattedText(QString::fromStdString(result.text));
              statusLabel_->setText(QStringLiteral("Відформатовано"));
            });
    watcher->setFuture(QtConcurrent::run([source] {
      ngl::core::Engine engine;
      return engine.format(source);
    }));
  }

  void search(bool backward) {
    if (!editor_->findText(searchInput_->text(), backward)) {
      statusLabel_->setText(QStringLiteral("Збігів не знайдено"));
    } else {
      statusLabel_->setText(QStringLiteral("Знайдено"));
    }
  }

  void goToDeclaration() {
    const QTextCursor cursor = editor_->textCursor();
    const int line = cursor.blockNumber() + 1;
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    const std::string source = editor_->toPlainText().toStdString();
    const std::uint64_t revision = checker_->revision();
    auto *watcher = new QFutureWatcher<std::optional<ngl::core::Symbol>>(this);
    connect(watcher, &QFutureWatcher<std::optional<ngl::core::Symbol>>::finished, this,
            [this, watcher, revision] {
              std::optional<ngl::core::Symbol> symbol;
              bool failed = false;
              try {
                symbol = watcher->result();
              } catch (...) {
                failed = true;
              }
              watcher->deleteLater();
              if (revision != checker_->revision()) {
                return;
              }
              if (failed) {
                statusLabel_->setText(QStringLiteral("Не вдалося знайти оголошення"));
                return;
              }
              if (!symbol) {
                statusLabel_->setText(QStringLiteral("Оголошення не знайдено"));
                return;
              }
              QTextCursor target(editor_->document());
              target.setPosition(editor_->sourcePosition(symbol->declaration.startLine,
                                                         symbol->declaration.startColumn));
              editor_->setTextCursor(target);
              editor_->centerCursor();
              editor_->setFocus();
            });
    watcher->setFuture(QtConcurrent::run([source, line, column] {
      ngl::core::Engine engine;
      return engine.declaration(source, line, column);
    }));
  }

  void configureEditor() {
    EditorSettingsDialog dialog(editor_->font(), this);
    if (dialog.exec() != QDialog::Accepted) {
      return;
    }
    const QFont font = dialog.selectedFont();
    editor_->setFont(font);
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    if (!saveEditorFont(settings, font)) {
      QMessageBox::warning(this, QStringLiteral("Налаштування"),
                           QStringLiteral("Не вдалося зберегти налаштування шрифту."));
    }
  }

  void updateTitle() {
    QString title = QStringLiteral("Соловей");
    if (!path_.isEmpty()) {
      title += QStringLiteral(" — ") + path_;
    }
    if (dirty_) {
      title += QStringLiteral(" *");
    }
    setWindowTitle(title);
  }

  void updateCursor() {
    const QTextCursor cursor = editor_->textCursor();
    cursorLabel_->setText(QStringLiteral("Рядок %1, стовпець %2")
                            .arg(cursor.blockNumber() + 1)
                            .arg(cursor.positionInBlock() + 1));
  }

  bool confirmDiscard() {
    if (!dirty_) {
      return true;
    }
    const auto answer = QMessageBox::question(
      this, QStringLiteral("Соловей"), QStringLiteral("Зберегти зміни перед продовженням?"),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
      return false;
    }
    if (answer == QMessageBox::Save) {
      return saveFile(false);
    }
    return true;
  }

  void openFile() {
    if (!confirmDiscard()) {
      return;
    }
    const QString path =
      QFileDialog::getOpenFileName(this, QStringLiteral("Відкрити програму"), QString(),
                                   QStringLiteral("Програми Солов'я (*.слв);;Усі файли (*)"));
    if (path.isEmpty()) {
      return;
    }
    openPath(path);
  }

  void openPath(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      QMessageBox::warning(this, QStringLiteral("Соловей"),
                           QStringLiteral("Не вдалося відкрити файл."));
      return;
    }
    loading_ = true;
    editor_->setPlainText(QString::fromUtf8(file.readAll()));
    loading_ = false;
    path_ = path;
    dirty_ = false;
    updateTitle();
    rememberPath(path);
  }

  bool saveFile(bool saveAs) {
    QString path = path_;
    if (saveAs || path.isEmpty()) {
      path =
        QFileDialog::getSaveFileName(this, QStringLiteral("Зберегти програму"),
                                     path.isEmpty() ? QStringLiteral("програма.слв") : path,
                                     QStringLiteral("Програми Солов'я (*.слв);;Усі файли (*)"));
      if (path.isEmpty()) {
        return false;
      }
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      QMessageBox::warning(this, QStringLiteral("Соловей"),
                           QStringLiteral("Не вдалося зберегти файл."));
      return false;
    }
    file.write(editor_->toPlainText().toUtf8());
    path_ = path;
    dirty_ = false;
    updateTitle();
    statusLabel_->setText(QStringLiteral("Збережено"));
    rememberPath(path);
    return true;
  }

  void rememberPath(const QString &path) {
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    rememberRecentFile(settings, path);
    QTimer::singleShot(0, this, [this] { updateRecentMenu(); });
  }

  void updateRecentMenu() {
    recentMenu_->clear();
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    const QStringList files = loadRecentFiles(settings);
    for (const QString &path : files) {
      auto *action = recentMenu_->addAction(path);
      connect(action, &QAction::triggered, this, [this, path] {
        if (confirmDiscard()) {
          openPath(path);
        }
      });
    }
    if (files.empty()) {
      auto *empty = recentMenu_->addAction(QStringLiteral("Немає останніх файлів"));
      empty->setEnabled(false);
    } else {
      recentMenu_->addSeparator();
      auto *clear = recentMenu_->addAction(QStringLiteral("Очистити список"));
      connect(clear, &QAction::triggered, this, [this] {
        QSettings stored(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
        stored.remove(QStringLiteral("editor/recentFiles"));
        QTimer::singleShot(0, this, [this] { updateRecentMenu(); });
      });
    }
  }

  void runProgram() {
    if (running_) {
      return;
    }
    checker_->invalidate();
    runningRevision_ = checker_->revision();
    joinWorker();
    stop_.store(false);
    shared_ = std::make_shared<SharedRun>();
    shownOutput_.clear();
    output_->clear();
    errors_->clear();
    running_ = true;
    runAction_->setEnabled(false);
    stopAction_->setEnabled(true);
    statusLabel_->setText(QStringLiteral("Виконується…"));
    const std::string source = editor_->toPlainText().toStdString();
    const std::string input = input_->toPlainText().toStdString();
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, input, this] {
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      const auto result = runEditorProgram(source, input, stream, &stop_);
      std::lock_guard<std::mutex> lock(shared->mutex);
      shared->diagnostics = result.diagnostics;
      shared->status = result.status;
      shared->done = true;
    });
  }

  void pollRun() {
    const auto shared = shared_;
    if (!shared) {
      return;
    }
    std::string output;
    std::vector<ngl::core::Diagnostic> diagnostics;
    ngl::core::RunStatus status = ngl::core::RunStatus::Ok;
    bool done = false;
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      output = shared->output;
      diagnostics = shared->diagnostics;
      status = shared->status;
      done = shared->done;
    }
    if (output != shownOutput_) {
      output_->setPlainText(QString::fromStdString(output));
      shownOutput_ = std::move(output);
      auto cursor = output_->textCursor();
      cursor.movePosition(QTextCursor::End);
      output_->setTextCursor(cursor);
    }
    if (!done) {
      return;
    }
    timer_->stop();
    running_ = false;
    runAction_->setEnabled(true);
    stopAction_->setEnabled(false);
    const bool changed = checker_->revision() != runningRevision_;
    if (!changed) {
      showDiagnostics(diagnostics);
    }
    if (status == ngl::core::RunStatus::Stopped) {
      statusLabel_->setText(QStringLiteral("Зупинено"));
      output_->appendPlainText(QStringLiteral("Зупинено."));
    } else if (status == ngl::core::RunStatus::Error) {
      statusLabel_->setText(QStringLiteral("Помилка"));
    } else {
      statusLabel_->setText(QStringLiteral("Готово"));
    }
    if (changed) {
      QMessageBox::information(
        this, QStringLiteral("Текст змінено"),
        QStringLiteral(
          "Текст змінився під час виконання. Результат стосується попередньої версії."));
      checker_->schedule();
    }
  }

  void showDiagnostics(const std::vector<ngl::core::Diagnostic> &diagnostics) {
    editor_->setDiagnostics(diagnostics);
    errors_->clear();
    for (const auto &diagnostic : diagnostics) {
      auto *item =
        new QListWidgetItem(QString::fromStdString(ngl::core::formatDiagnostic(diagnostic)));
      item->setData(Qt::UserRole, diagnostic.line);
      item->setData(Qt::UserRole + 1, diagnostic.column);
      errors_->addItem(item);
    }
  }

  void jumpTo(QListWidgetItem *item) {
    if (item == nullptr) {
      return;
    }
    const int line = item->data(Qt::UserRole).toInt();
    const int column = item->data(Qt::UserRole + 1).toInt();
    const QTextBlock block = editor_->document()->findBlockByNumber(line - 1);
    if (!block.isValid()) {
      return;
    }
    QTextCursor cursor(editor_->document());
    cursor.setPosition(editor_->sourcePosition(line, column));
    editor_->setTextCursor(cursor);
    editor_->centerCursor();
    editor_->setFocus();
  }

  void joinWorker() {
    if (worker_.joinable()) {
      worker_.join();
    }
  }

  CodeEditor *editor_ = nullptr;
  QPlainTextEdit *output_ = nullptr;
  QPlainTextEdit *input_ = nullptr;
  QListWidget *errors_ = nullptr;
  QLabel *cursorLabel_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QAction *runAction_ = nullptr;
  QAction *stopAction_ = nullptr;
  QTimer *timer_ = nullptr;
  QToolBar *searchBar_ = nullptr;
  QMenu *recentMenu_ = nullptr;
  QLineEdit *searchInput_ = nullptr;
  LineHighlighter *highlighter_ = nullptr;
  SourceChecker *checker_ = nullptr;
  std::uint64_t runningRevision_ = 0;
  QString path_;
  bool dirty_ = false;
  bool loading_ = false;
  bool running_ = false;
  std::string shownOutput_;
  std::atomic<bool> stop_{false};
  std::shared_ptr<SharedRun> shared_;
  std::thread worker_;
};

} // namespace

int main(int argc, char **argv) {
  QApplication application(argc, argv);
  QApplication::setApplicationName(QStringLiteral("Соловей"));
  IdeWindow window;
  window.show();
  return application.exec();
}
