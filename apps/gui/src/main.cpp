#include <core/engine.hpp>
#include <core/lexer.hpp>

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QStatusBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTimer>
#include <QToolBar>

#include <atomic>
#include <memory>
#include <mutex>
#include <streambuf>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr auto kSample = R"(// Привітання
нехай ім'я це «Олена».

якщо довжина імені більша за 3, тоді
    написати «Привіт, », ім'я, «!».
інакше
    написати «Ім'я закоротке.».
кінець.

для кожного числа від 1 до 3
    написати число.
кінець.

дія площа з шириною та висотою дає
    повернути ширину помножити на висоту.
кінець.

нехай результат це площа з 4 та 5.
написати результат.
)";

class LineHighlighter : public QSyntaxHighlighter {
public:
  explicit LineHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {
    keyword_.setForeground(QColor(29, 78, 216));
    keyword_.setFontWeight(QFont::Bold);
    string_.setForeground(QColor(4, 120, 87));
    comment_.setForeground(QColor(107, 114, 128));
    comment_.setFontItalic(true);
    number_.setForeground(QColor(194, 65, 12));
  }

protected:
  void highlightBlock(const QString &text) override {
    const int length = static_cast<int>(text.size());
    int index = 0;
    while (index < length) {
      const QChar character = text.at(index);
      if (character == QLatin1Char('/') && index + 1 < length &&
          text.at(index + 1) == QLatin1Char('/')) {
        setFormat(index, length - index, comment_);
        break;
      }
      if (character == QChar(0x00AB) || character == QLatin1Char('"')) {
        const QChar closing = character == QChar(0x00AB) ? QChar(0x00BB) : QLatin1Char('"');
        int end = index + 1;
        while (end < length && text.at(end) != closing && text.at(end) != QLatin1Char('\n')) {
          ++end;
        }
        if (end < length && text.at(end) == closing) {
          ++end;
        }
        setFormat(index, end - index, string_);
        index = end;
        continue;
      }
      if (character.isDigit()) {
        const int start = index;
        ++index;
        while (index < length && text.at(index).isDigit()) {
          ++index;
        }
        if (index + 1 < length && text.at(index) == QLatin1Char('.') &&
            text.at(index + 1).isDigit()) {
          index += 2;
          while (index < length && text.at(index).isDigit()) {
            ++index;
          }
        }
        setFormat(start, index - start, number_);
        continue;
      }
      if (character.isLetter() || character == QLatin1Char('\'') || character == QChar(0x2019)) {
        const int start = index;
        ++index;
        while (index < length) {
          const QChar next = text.at(index);
          if (next.isLetter() || next.isDigit() || next == QLatin1Char('\'') ||
              next == QChar(0x2019) || next == QLatin1Char('-')) {
            ++index;
            continue;
          }
          break;
        }
        const QString word = text.mid(start, index - start);
        if (ngl::core::isHighlightWord(word.toStdString())) {
          setFormat(start, index - start, keyword_);
        }
        continue;
      }
      ++index;
    }
  }

private:
  QTextCharFormat keyword_;
  QTextCharFormat string_;
  QTextCharFormat comment_;
  QTextCharFormat number_;
};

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

    editor_ = new QPlainTextEdit(this);
    output_ = new QPlainTextEdit(this);
    errors_ = new QListWidget(this);
    output_->setReadOnly(true);
    output_->setPlaceholderText(QStringLiteral("Вивід програми"));
    errors_->setAlternatingRowColors(true);

    QFont font(QStringLiteral("DejaVu Sans Mono"), 12);
    font.setStyleHint(QFont::Monospace);
    editor_->setFont(font);
    output_->setFont(font);
    highlighter_ = new LineHighlighter(editor_->document());
    highlighter_->setParent(this);

    auto *bottom = new QSplitter(Qt::Horizontal, this);
    bottom->addWidget(output_);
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
    fileMenu->addAction(saveAction);
    fileMenu->addAction(saveAsAction);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("Вийти"), this, &QWidget::close);
    auto *runMenu = menuBar()->addMenu(QStringLiteral("Виконання"));
    runMenu->addAction(runAction_);
    runMenu->addAction(stopAction_);

    auto *toolbar = addToolBar(QStringLiteral("Дії"));
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addAction(runAction_);
    toolbar->addAction(stopAction_);

    cursorLabel_ = new QLabel(QStringLiteral("Рядок 1, стовпець 1"), this);
    statusLabel_ = new QLabel(QStringLiteral("Готово"), this);
    statusBar()->addWidget(cursorLabel_, 1);
    statusBar()->addPermanentWidget(statusLabel_);

    timer_ = new QTimer(this);
    timer_->setInterval(50);

    connect(openAction, &QAction::triggered, this, [this] { openFile(); });
    connect(saveAction, &QAction::triggered, this, [this] { saveFile(false); });
    connect(saveAsAction, &QAction::triggered, this, [this] { saveFile(true); });
    connect(runAction_, &QAction::triggered, this, [this] { runProgram(); });
    connect(stopAction_, &QAction::triggered, this, [this] { stop_.store(true); });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] {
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
    editor_->setPlainText(QString::fromUtf8(kSample));
    loading_ = false;
    dirty_ = false;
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
    return true;
  }

  void runProgram() {
    if (running_) {
      return;
    }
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
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, this] {
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      ngl::core::Engine engine;
      const auto result = engine.run(source, stream, &stop_);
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
    errors_->clear();
    for (const auto &diagnostic : diagnostics) {
      auto *item =
        new QListWidgetItem(QString::fromStdString(ngl::core::formatDiagnostic(diagnostic)));
      item->setData(Qt::UserRole, diagnostic.line);
      item->setData(Qt::UserRole + 1, diagnostic.column);
      errors_->addItem(item);
    }
    if (status == ngl::core::RunStatus::Stopped) {
      statusLabel_->setText(QStringLiteral("Зупинено"));
      output_->appendPlainText(QStringLiteral("Зупинено."));
    } else if (status == ngl::core::RunStatus::Error) {
      statusLabel_->setText(QStringLiteral("Помилка"));
    } else {
      statusLabel_->setText(QStringLiteral("Готово"));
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
    QTextCursor cursor(block);
    const int maxColumn = qMax(0, static_cast<int>(block.length()) - 1);
    int offset = column - 1;
    if (offset < 0) {
      offset = 0;
    }
    if (offset > maxColumn) {
      offset = maxColumn;
    }
    cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, offset);
    editor_->setTextCursor(cursor);
    editor_->centerCursor();
    editor_->setFocus();
  }

  void joinWorker() {
    if (worker_.joinable()) {
      worker_.join();
    }
  }

  QPlainTextEdit *editor_ = nullptr;
  QPlainTextEdit *output_ = nullptr;
  QListWidget *errors_ = nullptr;
  QLabel *cursorLabel_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QAction *runAction_ = nullptr;
  QAction *stopAction_ = nullptr;
  QTimer *timer_ = nullptr;
  LineHighlighter *highlighter_ = nullptr;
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
