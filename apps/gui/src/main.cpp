#include <core/engine.hpp>

#include "code_editor.hpp"
#include "editor_settings.hpp"
#include "line_highlighter.hpp"
#include "recent_files.hpp"
#include "run_program.hpp"
#include "source_checker.hpp"
#include "ui_icons.hpp"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTextBlock>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <atomic>
#include <condition_variable>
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
  bool debugPaused = false;
  bool debugCommandHandled = false;
  ngl::core::DebugCommand debugCommand = ngl::core::DebugCommand::Continue;
  ngl::core::DebugSnapshot debugSnapshot;
  std::condition_variable debugCondition;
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
    errors_ = new QListWidget(this);
    debugValues_ = new QListWidget(this);
    debugValues_->setAlternatingRowColors(true);
    output_->setReadOnly(true);
    output_->setPlaceholderText(QStringLiteral("Вивід програми"));
    errors_->setAlternatingRowColors(true);

    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    editor_->setFont(loadEditorFont(settings));
    output_->setFont(defaultEditorFont());
    highlighter_ =
      new LineHighlighter(editor_->document(), editor_->palette().color(QPalette::Base));
    highlighter_->setParent(this);
    highlighter_->applySyntaxSettings(loadSyntaxHighlightSettings(settings));
    applyWindowTheme(loadWindowThemeSettings(settings));

    auto *outputPanel = new QWidget(this);
    auto *outputLayout = new QVBoxLayout(outputPanel);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    outputLayout->addWidget(output_);

    bottomTabs_ = new QTabWidget(this);
    bottomTabs_->setObjectName(QStringLiteral("bottomTabs"));
    bottomTabs_->setTabPosition(QTabWidget::South);
    bottomTabs_->setMovable(false);
    bottomTabs_->addTab(outputPanel, QStringLiteral("Вивід програми"));
    bottomTabs_->addTab(errors_, QStringLiteral("Помилки"));
    bottomTabs_->addTab(debugValues_, QStringLiteral("Значення"));

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(editor_);
    splitter->addWidget(bottomTabs_);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);
    setCentralWidget(splitter);

    auto *openAction = new QAction(QStringLiteral("Відкрити"), this);
    openAction->setShortcut(QKeySequence::Open);
    openAction->setIcon(lucideIcon("folder-open", palette()));
    auto *saveAction = new QAction(QStringLiteral("Зберегти"), this);
    saveAction->setShortcut(QKeySequence::Save);
    saveAction->setIcon(lucideIcon("save", palette()));
    auto *saveAsAction = new QAction(QStringLiteral("Зберегти як…"), this);
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    saveAsAction->setIcon(lucideIcon("save", palette()));
    runAction_ = new QAction(QStringLiteral("Запустити"), this);
    runAction_->setShortcut(Qt::Key_F5);
    runAction_->setIcon(lucideIcon("play", palette()));
    debugRunAction_ = new QAction(QStringLiteral("Налагодити"), this);
    debugRunAction_->setShortcut(Qt::Key_F6);
    debugRunAction_->setIcon(lucideIcon("bug", palette()));
    stopAction_ = new QAction(QStringLiteral("Зупинити"), this);
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    stopAction_->setIcon(lucideIcon("square", palette()));
    stopAction_->setEnabled(false);
    debugContinueAction_ = new QAction(QStringLiteral("Продовжити"), this);
    debugContinueAction_->setShortcut(Qt::Key_F5);
    debugContinueAction_->setIcon(lucideIcon("play", palette()));
    debugContinueAction_->setEnabled(false);
    debugStepAction_ = new QAction(QStringLiteral("Крок речення"), this);
    debugStepAction_->setShortcut(Qt::Key_F10);
    debugStepAction_->setIcon(lucideIcon("step-forward", palette()));
    debugStepAction_->setEnabled(false);
    debugIntoAction_ = new QAction(QStringLiteral("Крок усередину"), this);
    debugIntoAction_->setShortcut(Qt::Key_F11);
    debugIntoAction_->setIcon(lucideIcon("step-forward", palette()));
    debugIntoAction_->setEnabled(false);

    auto *fileMenu = menuBar()->addMenu(QStringLiteral("Файл"));
    fileMenu->addAction(openAction);
    recentMenu_ = fileMenu->addMenu(QStringLiteral("Останні файли"));
    updateRecentMenu();
    fileMenu->addAction(saveAction);
    fileMenu->addAction(saveAsAction);
    fileMenu->addSeparator();
    auto *exitAction = fileMenu->addAction(lucideIcon("square", palette()), QStringLiteral("Вийти"),
                                           this, &QWidget::close);
    (void)exitAction;
    auto *editMenu = menuBar()->addMenu(QStringLiteral("Редагування"));
    auto *findAction = editMenu->addAction(QStringLiteral("Знайти"));
    findAction->setShortcut(QKeySequence::Find);
    findAction->setIcon(lucideIcon("search", palette()));
    replaceAction_ =
      editMenu->addAction(lucideIcon("replace", palette()), QStringLiteral("Знайти й замінити"));
    replaceAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    auto *formatAction = editMenu->addAction(QStringLiteral("Форматувати"));
    formatAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    formatAction->setIcon(lucideIcon("paintbrush", palette()));
    auto *declarationAction = editMenu->addAction(QStringLiteral("Перейти до оголошення"));
    declarationAction->setShortcut(QKeySequence(Qt::Key_F12));
    declarationAction->setIcon(lucideIcon("book-open", palette()));
    auto *runMenu = menuBar()->addMenu(QStringLiteral("Виконання"));
    runMenu->addAction(runAction_);
    runMenu->addAction(debugRunAction_);
    runMenu->addAction(stopAction_);
    runMenu->addSeparator();
    runMenu->addAction(debugContinueAction_);
    runMenu->addAction(debugStepAction_);
    runMenu->addAction(debugIntoAction_);
    auto *settingsMenu = menuBar()->addMenu(QStringLiteral("Налаштування"));
    auto *settingsAction =
      settingsMenu->addAction(lucideIcon("settings", palette()), QStringLiteral("Налаштування…"));

    auto *toolbar = addToolBar(QStringLiteral("Дії"));
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addAction(runAction_);
    toolbar->addAction(debugRunAction_);
    toolbar->addAction(stopAction_);
    toolbar->addAction(debugContinueAction_);
    toolbar->addAction(debugStepAction_);
    toolbar->addAction(debugIntoAction_);

    searchBar_ = addToolBar(QStringLiteral("Пошук"));
    searchBar_->setMovable(false);
    searchInput_ = new QLineEdit(searchBar_);
    searchInput_->setPlaceholderText(QStringLiteral("Знайти"));
    searchBar_->addWidget(searchInput_);
    replaceInput_ = new QLineEdit(searchBar_);
    replaceInput_->setObjectName(QStringLiteral("replaceInput"));
    replaceInput_->setPlaceholderText(QStringLiteral("Замінити на"));
    searchBar_->addWidget(replaceInput_);
    auto *previousMatch =
      searchBar_->addAction(lucideIcon("chevron-up", palette()), QStringLiteral("Попередній збіг"));
    auto *nextMatch = searchBar_->addAction(lucideIcon("chevron-down", palette()),
                                            QStringLiteral("Наступний збіг"));
    replaceOneAction_ =
      searchBar_->addAction(lucideIcon("replace", palette()), QStringLiteral("Замінити"));
    replaceAllAction_ =
      searchBar_->addAction(lucideIcon("repeat-2", palette()), QStringLiteral("Замінити всі"));
    auto *closeSearch =
      searchBar_->addAction(lucideIcon("x", palette()), QStringLiteral("Закрити пошук"));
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
    connect(replaceAction_, &QAction::triggered, this, [this] {
      searchBar_->show();
      searchInput_->setFocus();
      searchInput_->selectAll();
    });
    connect(replaceOneAction_, &QAction::triggered, this, [this] { replaceCurrent(); });
    connect(replaceAllAction_, &QAction::triggered, this, [this] { replaceAll(); });
    connect(closeSearch, &QAction::triggered, this, [this] {
      searchBar_->hide();
      editor_->setFocus();
    });
    connect(declarationAction, &QAction::triggered, this, [this] { goToDeclaration(); });
    connect(runAction_, &QAction::triggered, this, [this] { runProgram(); });
    connect(debugRunAction_, &QAction::triggered, this, [this] { runDebugProgram(); });
    connect(stopAction_, &QAction::triggered, this,
            [this] { stopDebug(ngl::core::DebugCommand::Stop); });
    connect(debugContinueAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::Continue); });
    connect(debugStepAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::StepSentence); });
    connect(debugIntoAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::StepInto); });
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

  QString prepareReadInput(const QString &source) {
    QString input;
    QRegularExpression letRead(
      QStringLiteral("нехай\\s+([^\\n.]+?)\\s+це\\s+прочитати(?!\\s+файл)"),
      QRegularExpression::InvertedGreedinessOption);
    QRegularExpressionMatchIterator matches = letRead.globalMatch(source);
    while (matches.hasNext()) {
      const QRegularExpressionMatch match = matches.next();
      const QString name = match.captured(1).trimmed();
      const QString folded = name.toLower();
      QString line;
      if (folded.contains(QStringLiteral("число")) ||
          folded.contains(QStringLiteral("кількість")) ||
          folded.contains(QStringLiteral("індекс")) || folded.contains(QStringLiteral("номер"))) {
        bool ok = false;
        const double value = QInputDialog::getDouble(this, QStringLiteral("Введення"),
                                                     QStringLiteral("Значення для «%1»:").arg(name),
                                                     0.0, -1e100, 1e100, 15, &ok);
        if (!ok) {
          line.clear();
        } else {
          line = QString::number(value, 'g', 15);
        }
      } else if (folded.contains(QStringLiteral("так")) || folded.contains(QStringLiteral("ні")) ||
                 folded.contains(QStringLiteral("логіч")) ||
                 folded.contains(QStringLiteral("прапор"))) {
        bool ok = false;
        const QString value = QInputDialog::getItem(
          this, QStringLiteral("Введення"), QStringLiteral("Значення для «%1»:").arg(name),
          {QStringLiteral("так"), QStringLiteral("ні")}, 0, false, &ok);
        line = ok ? value : QString();
      } else {
        bool ok = false;
        line = QInputDialog::getText(this, QStringLiteral("Введення"),
                                     QStringLiteral("Значення для «%1»:").arg(name),
                                     QLineEdit::Normal, QString(), &ok);
        if (!ok) {
          line.clear();
        }
      }
      input += line;
      input += QLatin1Char('\n');
    }

    QRegularExpression standalone(QStringLiteral("\\bпрочитати\\b(?!\\s+файл)"));
    int letCount = 0;
    QRegularExpression letCounter(
      QStringLiteral("нехай\\s+[^\\n.]+?\\s+це\\s+прочитати(?!\\s+файл)"));
    auto letMatches = letCounter.globalMatch(source);
    while (letMatches.hasNext()) {
      letMatches.next();
      ++letCount;
    }
    int allCount = 0;
    auto reads = standalone.globalMatch(source);
    while (reads.hasNext()) {
      reads.next();
      ++allCount;
    }
    while (allCount > letCount) {
      bool ok = false;
      const QString line = QInputDialog::getText(this, QStringLiteral("Введення"),
                                                 QStringLiteral("Наступний рядок введення:"),
                                                 QLineEdit::Normal, QString(), &ok);
      input += ok ? line : QString();
      input += QLatin1Char('\n');
      --allCount;
    }
    return input;
  }

  void replaceCurrent() {
    const QString find = searchInput_->text();
    if (find.isEmpty()) {
      statusLabel_->setText(QStringLiteral("Немає тексту для заміни"));
      return;
    }
    QTextCursor cursor = editor_->textCursor();
    if (!cursor.hasSelection()) {
      if (!editor_->findText(find, false)) {
        statusLabel_->setText(QStringLiteral("Збігів не знайдено"));
        return;
      }
      cursor = editor_->textCursor();
    }
    if (cursor.selectedText().compare(find, Qt::CaseInsensitive) == 0) {
      cursor.insertText(replaceInput_->text());
      editor_->setTextCursor(cursor);
      if (!editor_->findText(find, false)) {
        statusLabel_->setText(QStringLiteral("Замінено останній збіг"));
      }
    }
  }

  void replaceAll() {
    const QString find = searchInput_->text();
    if (find.isEmpty()) {
      statusLabel_->setText(QStringLiteral("Немає тексту для заміни"));
      return;
    }
    QTextCursor original = editor_->textCursor();
    QTextCursor cursor(editor_->document());
    cursor.movePosition(QTextCursor::Start);
    int count = 0;
    while (true) {
      cursor = editor_->document()->find(find, cursor);
      if (cursor.isNull()) {
        break;
      }
      cursor.insertText(replaceInput_->text());
      ++count;
    }
    editor_->setTextCursor(original);
    statusLabel_->setText(count == 0 ? QStringLiteral("Збігів не знайдено")
                                     : QStringLiteral("Замінено: %1").arg(count));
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
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    EditorSettingsDialog dialog(editor_->font(), loadSyntaxHighlightSettings(settings),
                                loadWindowThemeSettings(settings), this);
    if (dialog.exec() != QDialog::Accepted) {
      return;
    }
    const QFont font = dialog.selectedFont();
    editor_->setFont(font);
    const SyntaxHighlightSettings syntax = dialog.selectedSyntax();
    const WindowThemeSettings theme = dialog.selectedTheme();
    highlighter_->applySyntaxSettings(syntax);
    applyWindowTheme(theme);
    if (!saveEditorFont(settings, font) || !saveAppearanceSettings(settings, syntax, theme)) {
      QMessageBox::warning(this, QStringLiteral("Налаштування"),
                           QStringLiteral("Не вдалося зберегти налаштування шрифту."));
    }
  }

  void applyWindowTheme(const WindowThemeSettings &theme) {
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, theme.window);
    palette.setColor(QPalette::Base, theme.base);
    palette.setColor(QPalette::Text, theme.text);
    palette.setColor(QPalette::WindowText, theme.text);
    palette.setColor(QPalette::Button, theme.button);
    palette.setColor(QPalette::ButtonText, theme.text);
    palette.setColor(QPalette::Highlight, theme.highlight);
    palette.setColor(QPalette::HighlightedText, theme.highlightText);
    palette.setColor(QPalette::PlaceholderText, theme.text.darker(140));
    palette.setColor(QPalette::AlternateBase, theme.base.lighter(104));
    palette.setColor(QPalette::BrightText, theme.text.lighter(140));
    palette.setColor(QPalette::ToolTipBase, theme.window);
    palette.setColor(QPalette::ToolTipText, theme.text);
    palette.setColor(QPalette::Light, theme.button.lighter(110));
    palette.setColor(QPalette::Midlight, theme.button.lighter(105));
    palette.setColor(QPalette::Mid, theme.button.darker(110));
    palette.setColor(QPalette::Dark, theme.button.darker(130));
    palette.setColor(QPalette::Shadow, theme.button.darker(150));
    QApplication::setPalette(palette);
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

  void sendDebugCommand(ngl::core::DebugCommand command) {
    const auto shared = shared_;
    if (!shared) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      shared->debugCommand = command;
      shared->debugCommandHandled = true;
      shared->debugPaused = false;
    }
    shared->debugCondition.notify_all();
  }

  void stopDebug(ngl::core::DebugCommand) {
    stop_.store(true);
    sendDebugCommand(ngl::core::DebugCommand::Stop);
  }

  void runDebugProgram() {
    if (running_) {
      return;
    }
    checker_->invalidate();
    runningRevision_ = checker_->revision();
    joinWorker();
    stop_.store(false);
    shared_ = std::make_shared<SharedRun>();
    shared_->debugPaused = false;
    shownOutput_.clear();
    output_->clear();
    errors_->clear();
    debugValues_->clear();
    running_ = true;
    runAction_->setEnabled(false);
    debugRunAction_->setEnabled(false);
    stopAction_->setEnabled(true);
    debugContinueAction_->setEnabled(true);
    debugStepAction_->setEnabled(true);
    debugIntoAction_->setEnabled(true);
    statusLabel_->setText(QStringLiteral("Налагодження…"));

    const std::string source = editor_->toPlainText().toStdString();
    const std::string input = prepareReadInput(QString::fromStdString(source)).toStdString();
    ngl::core::DebugOptions options;
    for (const int line : editor_->breakpoints()) {
      options.breakpoints.push_back(line);
    }
    options.stopOnStart = true;
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, input, options, this] {
      std::istringstream inputStream(input);
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      ngl::core::Engine engine;
      const auto result = engine.runDebug(
        source, stream, options,
        [shared, this](const ngl::core::DebugSnapshot &snapshot) {
          {
            std::unique_lock<std::mutex> lock(shared->mutex);
            shared->debugSnapshot = snapshot;
            shared->debugPaused = true;
            shared->debugCommandHandled = false;
          }
          shared->debugCondition.notify_all();
          std::unique_lock<std::mutex> lock(shared->mutex);
          shared->debugCondition.wait(lock, [&shared, this] {
            return shared->debugCommandHandled || stop_.load();
          });
          if (stop_.load()) {
            shared->debugPaused = false;
            return ngl::core::DebugCommand::Stop;
          }
          const ngl::core::DebugCommand command = shared->debugCommand;
          shared->debugPaused = false;
          return command;
        },
        &stop_, &inputStream);
      std::lock_guard<std::mutex> lock(shared->mutex);
      shared->diagnostics = result.diagnostics;
      shared->status = result.status;
      shared->done = true;
    });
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
    const std::string input = prepareReadInput(QString::fromStdString(source)).toStdString();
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
    bool debugPaused = false;
    ngl::core::DebugSnapshot debugSnapshot;
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      output = shared->output;
      diagnostics = shared->diagnostics;
      status = shared->status;
      done = shared->done;
      debugPaused = shared->debugPaused;
      debugSnapshot = shared->debugSnapshot;
    }
    if (output != shownOutput_) {
      output_->setPlainText(QString::fromStdString(output));
      shownOutput_ = std::move(output);
      auto cursor = output_->textCursor();
      cursor.movePosition(QTextCursor::End);
      output_->setTextCursor(cursor);
    }
    if (debugPaused) {
      showDebugSnapshot(debugSnapshot);
      statusLabel_->setText(QStringLiteral("Пауза на рядку %1").arg(debugSnapshot.line));
    }
    if (!done) {
      return;
    }
    timer_->stop();
    running_ = false;
    runAction_->setEnabled(true);
    stopAction_->setEnabled(false);
    debugContinueAction_->setEnabled(false);
    debugStepAction_->setEnabled(false);
    debugIntoAction_->setEnabled(false);
    debugRunAction_->setEnabled(true);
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

  void showDebugSnapshot(const ngl::core::DebugSnapshot &snapshot) {
    debugValues_->clear();
    for (const auto &variable : snapshot.globals) {
      debugValues_->addItem(QStringLiteral("%1: %2 (%3)")
                              .arg(QString::fromStdString(variable.name),
                                   QString::fromStdString(variable.value),
                                   QString::fromStdString(variable.type)));
    }
    for (const auto &frame : snapshot.stack) {
      for (const auto &variable : frame.locals) {
        debugValues_->addItem(
          QStringLiteral("%1.%2: %3 (%4)")
            .arg(QString::fromStdString(frame.name), QString::fromStdString(variable.name),
                 QString::fromStdString(variable.value), QString::fromStdString(variable.type)));
      }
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
  QTabWidget *bottomTabs_ = nullptr;
  QListWidget *errors_ = nullptr;
  QListWidget *debugValues_ = nullptr;
  QLabel *cursorLabel_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QAction *runAction_ = nullptr;
  QAction *debugRunAction_ = nullptr;
  QAction *stopAction_ = nullptr;
  QAction *debugContinueAction_ = nullptr;
  QAction *debugStepAction_ = nullptr;
  QAction *debugIntoAction_ = nullptr;
  QAction *replaceAction_ = nullptr;
  QAction *replaceOneAction_ = nullptr;
  QAction *replaceAllAction_ = nullptr;
  QTimer *timer_ = nullptr;
  QToolBar *searchBar_ = nullptr;
  QMenu *recentMenu_ = nullptr;
  QLineEdit *searchInput_ = nullptr;
  QLineEdit *replaceInput_ = nullptr;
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
