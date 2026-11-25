#include <core/engine.hpp>

#include "code_editor.hpp"
#include "editor_settings.hpp"
#include "language_help.hpp"
#include "library_examples.hpp"
#include "line_highlighter.hpp"
#include "recent_files.hpp"
#include "run_program.hpp"
#include "source_checker.hpp"
#include "ui_icons.hpp"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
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
#include <condition_variable>
#include <memory>
#include <mutex>
#include <sstream>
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
    outputLayout->addWidget(output_, 1);
    input_ = new QPlainTextEdit(outputPanel);
    input_->setObjectName(QStringLiteral("programInput"));
    input_->setPlaceholderText(QStringLiteral("Введення"));
    input_->setFont(defaultEditorFont());
    input_->setFixedHeight(72);
    outputLayout->addWidget(input_);

    bottomTabs_ = new QTabWidget(this);
    bottomTabs_->setObjectName(QStringLiteral("bottomTabs"));
    bottomTabs_->setTabPosition(QTabWidget::South);
    bottomTabs_->setMovable(false);
    bottomTabs_->addTab(outputPanel, QStringLiteral("Вивід програми"));
    bottomTabs_->addTab(errors_, QStringLiteral("Помилки"));
    bottomTabs_->addTab(debugValues_, QStringLiteral("Значення"));

    auto *vertical = new QSplitter(Qt::Vertical, this);
    vertical->addWidget(editor_);
    vertical->addWidget(bottomTabs_);
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 1);
    projectFiles_ = new QListWidget(this);
    projectFiles_->setObjectName(QStringLiteral("projectFiles"));
    projectFiles_->setMinimumWidth(140);
    projectFiles_->setMaximumWidth(280);
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(projectFiles_);
    splitter->addWidget(vertical);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    setCentralWidget(splitter);

    auto *openAction = new QAction(QStringLiteral("Відкрити"), this);
    openAction->setShortcut(QKeySequence::Open);
    assignIcon(openAction, "folder-open");
    auto *openFolderAction = new QAction(QStringLiteral("Відкрити теку"), this);
    assignIcon(openFolderAction, "folder");
    auto *saveAction = new QAction(QStringLiteral("Зберегти"), this);
    saveAction->setShortcut(QKeySequence::Save);
    assignIcon(saveAction, "save");
    auto *saveAsAction = new QAction(QStringLiteral("Зберегти як…"), this);
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    assignIcon(saveAsAction, "save");
    runAction_ = new QAction(QStringLiteral("Запустити"), this);
    assignIcon(runAction_, "play");
    assembleAction_ = new QAction(QStringLiteral("Зібрати"), this);
    assignIcon(assembleAction_, "file-plus");
    debugRunAction_ = new QAction(QStringLiteral("Налагодити"), this);
    debugRunAction_->setShortcut(Qt::Key_F6);
    assignIcon(debugRunAction_, "bug");
    stopAction_ = new QAction(QStringLiteral("Зупинити"), this);
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    assignIcon(stopAction_, "square");
    debugContinueAction_ = new QAction(QStringLiteral("Продовжити"), this);
    assignIcon(debugContinueAction_, "play");
    debugStepAction_ = new QAction(QStringLiteral("Крок речення"), this);
    debugStepAction_->setShortcut(Qt::Key_F10);
    assignIcon(debugStepAction_, "step-forward");
    debugIntoAction_ = new QAction(QStringLiteral("Крок усередину"), this);
    debugIntoAction_->setShortcut(Qt::Key_F11);
    assignIcon(debugIntoAction_, "step-forward");
    setExecutionUi(false, false);

    auto *fileMenu = menuBar()->addMenu(QStringLiteral("Файл"));
    fileMenu->addAction(openAction);
    fileMenu->addAction(openFolderAction);
    auto *examplesMenu = fileMenu->addMenu(QStringLiteral("Приклади"));
    assignIcon(examplesMenu->menuAction(), "book-open");
    for (const LibraryExample &example : kLibraryExamples) {
      auto *exampleAction = examplesMenu->addAction(QString::fromUtf8(example.title));
      connect(exampleAction, &QAction::triggered, this,
              [this, example] { openLibraryExample(example); });
    }
    recentMenu_ = fileMenu->addMenu(QStringLiteral("Останні файли"));
    updateRecentMenu();
    fileMenu->addAction(saveAction);
    fileMenu->addAction(saveAsAction);
    fileMenu->addSeparator();
    auto *exitAction = fileMenu->addAction(QStringLiteral("Вийти"), this, &QWidget::close);
    assignIcon(exitAction, "square");
    auto *editMenu = menuBar()->addMenu(QStringLiteral("Редагування"));
    auto *findAction = editMenu->addAction(QStringLiteral("Знайти"));
    findAction->setShortcut(QKeySequence::Find);
    assignIcon(findAction, "search");
    replaceAction_ = editMenu->addAction(QStringLiteral("Знайти й замінити"));
    replaceAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    assignIcon(replaceAction_, "replace");
    auto *formatAction = editMenu->addAction(QStringLiteral("Форматувати"));
    formatAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    assignIcon(formatAction, "paintbrush");
    auto *declarationAction = editMenu->addAction(QStringLiteral("Перейти до оголошення"));
    declarationAction->setShortcut(QKeySequence(Qt::Key_F12));
    assignIcon(declarationAction, "book-open");
    auto *runMenu = menuBar()->addMenu(QStringLiteral("Виконання"));
    runMenu->addAction(runAction_);
    runMenu->addAction(assembleAction_);
    runMenu->addAction(debugRunAction_);
    runMenu->addAction(stopAction_);
    runMenu->addSeparator();
    runMenu->addAction(debugContinueAction_);
    runMenu->addAction(debugStepAction_);
    runMenu->addAction(debugIntoAction_);
    auto *settingsMenu = menuBar()->addMenu(QStringLiteral("Налаштування"));
    auto *settingsAction = settingsMenu->addAction(QStringLiteral("Налаштування…"));
    assignIcon(settingsAction, "settings");
    help_ = new LanguageHelp(this);
    help_->setAttribute(Qt::WA_QuitOnClose, false);
    auto *helpMenu = menuBar()->addMenu(QStringLiteral("Довідка"));
    auto *contextHelpAction = helpMenu->addAction(QStringLiteral("Довідка за словом"));
    contextHelpAction->setShortcut(QKeySequence::HelpContents);
    contextHelpAction->setShortcutContext(Qt::ApplicationShortcut);
    assignIcon(contextHelpAction, "book-open");
    auto *contentsAction = helpMenu->addAction(QStringLiteral("Зміст довідки"));
    assignIcon(contentsAction, "book-open");
    connect(contextHelpAction, &QAction::triggered, this, [this] { showContextHelp(); });
    connect(contentsAction, &QAction::triggered, this, [this] { help_->showTopic(QString()); });

    auto *toolbar = addToolBar(QStringLiteral("Дії"));
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->setIconSize(QSize(20, 20));
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addAction(runAction_);
    toolbar->addAction(debugRunAction_);
    toolbar->addAction(stopAction_);
    toolbar->addAction(debugContinueAction_);
    toolbar->addAction(debugStepAction_);
    toolbar->addAction(debugIntoAction_);

    searchBar_ = addToolBar(QStringLiteral("Пошук"));
    searchBar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    searchBar_->setIconSize(QSize(18, 18));
    searchBar_->setMovable(false);
    searchInput_ = new QLineEdit(searchBar_);
    searchInput_->setPlaceholderText(QStringLiteral("Знайти"));
    searchBar_->addWidget(searchInput_);
    replaceInput_ = new QLineEdit(searchBar_);
    replaceInput_->setObjectName(QStringLiteral("replaceInput"));
    replaceInput_->setPlaceholderText(QStringLiteral("Замінити на"));
    searchBar_->addWidget(replaceInput_);
    auto *previousMatch = searchBar_->addAction(QStringLiteral("Попередній збіг"));
    assignIcon(previousMatch, "chevron-up");
    auto *nextMatch = searchBar_->addAction(QStringLiteral("Наступний збіг"));
    assignIcon(nextMatch, "chevron-down");
    replaceOneAction_ = searchBar_->addAction(QStringLiteral("Замінити"));
    assignIcon(replaceOneAction_, "replace");
    replaceAllAction_ = searchBar_->addAction(QStringLiteral("Замінити всі"));
    assignIcon(replaceAllAction_, "repeat-2");
    auto *closeSearch = searchBar_->addAction(QStringLiteral("Закрити пошук"));
    assignIcon(closeSearch, "x");
    searchBar_->hide();

    cursorLabel_ = new QLabel(QStringLiteral("Рядок 1, стовпець 1"), this);
    statusLabel_ = new QLabel(QStringLiteral("Готово"), this);
    statusBar()->addWidget(cursorLabel_, 1);
    statusBar()->addPermanentWidget(statusLabel_);

    timer_ = new QTimer(this);
    timer_->setInterval(50);

    connect(openAction, &QAction::triggered, this, [this] { openFile(); });
    connect(openFolderAction, &QAction::triggered, this, [this] { openFolder(); });
    connect(projectFiles_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { openProjectFile(item); });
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
    connect(assembleAction_, &QAction::triggered, this, [this] { assembleProgram(); });
    connect(debugRunAction_, &QAction::triggered, this, [this] { runDebugProgram(); });
    connect(stopAction_, &QAction::triggered, this,
            [this] { stopDebug(ngl::core::DebugCommand::Stop); });
    connect(debugContinueAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::Continue); });
    connect(debugStepAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::StepSentence); });
    connect(debugIntoAction_, &QAction::triggered, this,
            [this] { sendDebugCommand(ngl::core::DebugCommand::StepInto); });
    connect(editor_, &QPlainTextEdit::textChanged, this, [this] { noteEditorEdit(); });
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateCursor(); });
    connect(errors_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { jumpTo(item); });
    connect(timer_, &QTimer::timeout, this, [this] { pollRun(); });

    for (const LibraryExample &example : kLibraryExamples) {
      if (QString::fromUtf8(example.file) == QStringLiteral("можливості.слв")) {
        showLibraryExample(example);
        break;
      }
    }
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
      this, 350,
      [this](const std::string &source) {
        ngl::core::Engine engine;
        return engine.check(source, entryPath());
      });
    ngl::core::Engine engine;
    editor_->setCompletionData(engine.keywords(), {}, editor_->toPlainText().toStdString());
    checker_->schedule();
    updateTitle();
    updateCursor();
  }

  ~IdeWindow() override {
    wakeExecution();
    joinWorker();
  }

protected:
  void closeEvent(QCloseEvent *event) override {
    if (!confirmDiscard()) {
      event->ignore();
      return;
    }
    if (timer_ != nullptr) {
      timer_->stop();
    }
    if (checker_ != nullptr) {
      checker_->invalidate();
    }
    wakeExecution();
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
    if (cursor.selectedText() == find) {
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
      cursor = editor_->document()->find(find, cursor, CodeEditor::textSearchFlags(false));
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
    const std::string entry = entryPath();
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
              if (!symbol->path.empty() && !sameSourceFile(symbol->path)) {
                if (!confirmDiscard()) {
                  return;
                }
                if (!openLinkedFile(QString::fromStdString(symbol->path))) {
                  return;
                }
              }
              QTextCursor target(editor_->document());
              target.setPosition(editor_->sourcePosition(symbol->declaration.startLine,
                                                         symbol->declaration.startColumn));
              editor_->setTextCursor(target);
              editor_->centerCursor();
              editor_->setFocus();
            });
    watcher->setFuture(QtConcurrent::run([source, line, column, entry] {
      ngl::core::Engine engine;
      return engine.declaration(source, line, column, entry);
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

  void assignIcon(QAction *action, const char *name) {
    action->setProperty("lucide", QString::fromLatin1(name));
    action->setIcon(lucideIcon(name, palette()));
  }

  void refreshActionIcons() {
    for (QAction *action : findChildren<QAction *>()) {
      const QByteArray name = action->property("lucide").toString().toLatin1();
      if (!name.isEmpty()) {
        action->setIcon(lucideIcon(name.constData(), palette()));
      }
    }
  }

  void setExecutionUi(bool running, bool debugging) {
    running_ = running;
    runAction_->setEnabled(!running);
    assembleAction_->setEnabled(!running);
    debugRunAction_->setEnabled(!running);
    stopAction_->setEnabled(running);
    const bool stepping = running && debugging;
    debugContinueAction_->setEnabled(stepping);
    debugStepAction_->setEnabled(stepping);
    debugIntoAction_->setEnabled(stepping);
    runAction_->setShortcut(runAction_->isEnabled() ? QKeySequence(Qt::Key_F5) : QKeySequence());
    debugContinueAction_->setShortcut(debugContinueAction_->isEnabled() ? QKeySequence(Qt::Key_F5)
                                                                        : QKeySequence());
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
    refreshActionIcons();
  }

  void updateTitle() {
    QString title = QStringLiteral("Соловей");
    if (!path_.isEmpty()) {
      title += QStringLiteral(" — ") + path_;
    } else if (!exampleTitle_.isEmpty()) {
      title += QStringLiteral(" — приклад «") + exampleTitle_ + QStringLiteral("»");
    }
    if (dirty_) {
      title += QStringLiteral(" *");
    }
    setWindowTitle(title);
  }

  void markClean() {
    cleanText_ = editor_->toPlainText();
    dirty_ = false;
    editor_->document()->setModified(false);
    updateTitle();
  }

  void noteEditorEdit() {
    if (loading_ || editor_ == nullptr) {
      return;
    }
    const bool edited = editor_->toPlainText() != cleanText_;
    if (edited == dirty_) {
      return;
    }
    dirty_ = edited;
    updateTitle();
  }

  void wakeExecution() {
    stop_.store(true, std::memory_order_relaxed);
    const auto shared = shared_;
    if (!shared) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      shared->debugCommand = ngl::core::DebugCommand::Stop;
      shared->debugCommandHandled = true;
      shared->debugPaused = false;
    }
    shared->debugCondition.notify_all();
  }

  [[nodiscard]] QString fileDialogDirectory() const {
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    const QString stored = settings.value(QStringLiteral("editor/lastDirectory")).toString();
    if (!stored.isEmpty() && QDir(stored).exists()) {
      return stored;
    }
    if (QDir(QStringLiteral("examples")).exists()) {
      return QStringLiteral("examples");
    }
    return QDir::homePath();
  }

  QString chooseProgramFile(bool save) {
    QFileDialog dialog(this, save ? QStringLiteral("Зберегти програму")
                                  : QStringLiteral("Відкрити програму"));
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setNameFilter(QString::fromUtf8(kProgramFileFilter));
    dialog.setDirectory(fileDialogDirectory());
    if (save) {
      dialog.setAcceptMode(QFileDialog::AcceptSave);
      dialog.setFileMode(QFileDialog::AnyFile);
      dialog.setDefaultSuffix(QStringLiteral("слв"));
      dialog.selectFile(path_.isEmpty() ? QStringLiteral("програма.слв") : path_);
    } else {
      dialog.setFileMode(QFileDialog::ExistingFile);
    }
    if (dialog.exec() != QDialog::Accepted) {
      return {};
    }
    const QStringList files = dialog.selectedFiles();
    if (files.isEmpty()) {
      return {};
    }
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    settings.setValue(QStringLiteral("editor/lastDirectory"),
                      QFileInfo(files.front()).absolutePath());
    return files.front();
  }

  void showLibraryExample(const LibraryExample &example) {
    materializeLibrary();
    const QString resource = QStringLiteral(":/examples/") + QString::fromUtf8(example.file);
    QFile file(resource);
    if (!file.open(QIODevice::ReadOnly)) {
      QMessageBox::warning(this, QStringLiteral("Соловей"),
                           QStringLiteral("Не вдалося відкрити приклад."));
      return;
    }
    loading_ = true;
    editor_->setPlainText(QString::fromUtf8(file.readAll()));
    loading_ = false;
    path_.clear();
    exampleFile_ = QString::fromUtf8(example.file);
    exampleTitle_ = QString::fromUtf8(example.title);
    markClean();
    refreshProjectFiles(libraryDirectory_);
    if (statusLabel_ != nullptr) {
      statusLabel_->setText(QStringLiteral("Приклад «%1»").arg(exampleTitle_));
    }
  }

  void materializeLibrary() {
    const QString directory =
      QDir(QDir::tempPath()).filePath(QStringLiteral("nightingale-examples"));
    QDir().mkpath(directory);
    for (const LibraryExample &example : kLibraryExamples) {
      QFile resource(QStringLiteral(":/examples/") + QString::fromUtf8(example.file));
      if (!resource.open(QIODevice::ReadOnly)) {
        continue;
      }
      QFile copy(QDir(directory).filePath(QString::fromUtf8(example.file)));
      if (!copy.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        continue;
      }
      copy.write(resource.readAll());
    }
    libraryDirectory_ = directory;
  }

  bool openLinkedFile(const QString &path) {
    if (!libraryDirectory_.isEmpty()) {
      const QString library = QFileInfo(libraryDirectory_).canonicalFilePath();
      const QString target = QFileInfo(path).canonicalFilePath();
      if (target == library || target.startsWith(library + QLatin1Char('/'))) {
        const QString name = QFileInfo(target).fileName();
        for (const LibraryExample &example : kLibraryExamples) {
          if (QString::fromUtf8(example.file) == name) {
            showLibraryExample(example);
            return true;
          }
        }
      }
    }
    return openPath(path);
  }

  void openLibraryExample(const LibraryExample &example) {
    if (!confirmDiscard()) {
      return;
    }
    showLibraryExample(example);
  }

  void updateCursor() {
    const QTextCursor cursor = editor_->textCursor();
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    cursorLabel_->setText(
      QStringLiteral("Рядок %1, стовпець %2").arg(cursor.blockNumber() + 1).arg(column));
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
    const QString path = chooseProgramFile(false);
    if (path.isEmpty()) {
      return;
    }
    openPath(path);
  }

  [[nodiscard]] std::string entryPath() const {
    if (!path_.isEmpty()) {
      return path_.toStdString();
    }
    if (libraryDirectory_.isEmpty() || exampleFile_.isEmpty()) {
      return {};
    }
    return QDir(libraryDirectory_).filePath(exampleFile_).toStdString();
  }

  [[nodiscard]] bool sameSourceFile(const std::string &path) const {
    if (path.empty()) {
      return true;
    }
    const QString target = QFileInfo(QString::fromStdString(path)).canonicalFilePath();
    if (!path_.isEmpty()) {
      return target == QFileInfo(path_).canonicalFilePath();
    }
    if (!exampleFile_.isEmpty() && !libraryDirectory_.isEmpty()) {
      const QString example = QDir(libraryDirectory_).filePath(exampleFile_);
      return target == QFileInfo(example).canonicalFilePath();
    }
    return false;
  }

  void refreshProjectFiles(const QString &directory) {
    if (projectFiles_ == nullptr) {
      return;
    }
    projectDirectory_ = directory;
    projectFiles_->clear();
    if (directory.isEmpty() || !QDir(directory).exists()) {
      return;
    }
    const QFileInfoList files =
      QDir(directory).entryInfoList({QStringLiteral("*.слв")}, QDir::Files, QDir::Name);
    const QString current =
      !path_.isEmpty()
        ? QFileInfo(path_).canonicalFilePath()
        : (exampleFile_.isEmpty() || libraryDirectory_.isEmpty()
             ? QString()
             : QFileInfo(QDir(libraryDirectory_).filePath(exampleFile_)).canonicalFilePath());
    for (const QFileInfo &info : files) {
      auto *item = new QListWidgetItem(info.fileName(), projectFiles_);
      item->setData(Qt::UserRole, info.absoluteFilePath());
      if (!current.isEmpty() && info.canonicalFilePath() == current) {
        projectFiles_->setCurrentItem(item);
      }
    }
  }

  void openFolder() {
    QFileDialog dialog(this, QStringLiteral("Відкрити теку"), fileDialogDirectory());
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
      return;
    }
    const QString directory = dialog.selectedFiles().front();
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    settings.setValue(QStringLiteral("editor/lastDirectory"), directory);
    refreshProjectFiles(directory);
    statusLabel_->setText(QStringLiteral("Тека «%1»").arg(QFileInfo(directory).fileName()));
  }

  void openProjectFile(QListWidgetItem *item) {
    if (item == nullptr) {
      return;
    }
    const QString next = item->data(Qt::UserRole).toString();
    if (sameSourceFile(next.toStdString())) {
      return;
    }
    if (!confirmDiscard()) {
      refreshProjectFiles(projectDirectory_);
      return;
    }
    openLinkedFile(next);
  }

  bool openPath(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      QMessageBox::warning(this, QStringLiteral("Соловей"),
                           QStringLiteral("Не вдалося відкрити файл."));
      return false;
    }
    loading_ = true;
    editor_->setPlainText(QString::fromUtf8(file.readAll()));
    loading_ = false;
    path_ = path;
    exampleTitle_.clear();
    exampleFile_.clear();
    markClean();
    rememberPath(path);
    refreshProjectFiles(QFileInfo(path).absolutePath());
    return true;
  }

  bool saveFile(bool saveAs) {
    QString path = path_;
    if (saveAs || path.isEmpty()) {
      path = chooseProgramFile(true);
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
    exampleTitle_.clear();
    exampleFile_.clear();
    markClean();
    statusLabel_->setText(QStringLiteral("Збережено"));
    rememberPath(path);
    refreshProjectFiles(QFileInfo(path).absolutePath());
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

  void assembleProgram() {
    if (running_) {
      return;
    }
    const std::string source = editor_->toPlainText().toStdString();
    const std::string entry = entryPath();
    statusLabel_->setText(QStringLiteral("Збирання…"));
    auto *watcher = new QFutureWatcher<ngl::core::BytecodeResult>(this);
    connect(
      watcher, &QFutureWatcher<ngl::core::BytecodeResult>::finished, this, [this, watcher, entry] {
        ngl::core::BytecodeResult built;
        bool failed = false;
        try {
          built = watcher->result();
        } catch (...) {
          failed = true;
        }
        watcher->deleteLater();
        if (failed) {
          statusLabel_->setText(QStringLiteral("Не вдалося зібрати"));
          return;
        }
        if (built.status != ngl::core::RunStatus::Ok) {
          showDiagnostics(built.diagnostics);
          QString text;
          if (!built.message.empty()) {
            text += QString::fromStdString(built.message) + QLatin1Char('\n');
          }
          for (const auto &diagnostic : built.diagnostics) {
            text += QString::fromStdString(ngl::core::formatDiagnostic(diagnostic));
            text += QLatin1Char('\n');
          }
          output_->setPlainText(text);
          statusLabel_->setText(QStringLiteral("Помилка"));
          return;
        }
        ngl::core::Engine engine;
              std::ostringstream listing;
              const auto listingResult = engine.disassembleBytecode(built.bytes, listing);
              if (listingResult.status != ngl::core::RunStatus::Ok) {
                output_->setPlainText(QString::fromStdString(listingResult.message));
                statusLabel_->setText(QStringLiteral("Помилка"));
                return;
              }
              QString text = QString::fromStdString(listing.str());
        if (entry.empty()) {
          text.prepend(QStringLiteral("Файл байткоду не записано: програму ще не збережено.\n\n"));
          statusLabel_->setText(QStringLiteral("Зібрано в пам'яті"));
        } else {
          const QString path = QString::fromStdString(ngl::core::bytecodePathFor(entry));
          QFile file(path);
          if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            text.prepend(QStringLiteral("Не вдалося записати файл байткоду.\n\n"));
            statusLabel_->setText(QStringLiteral("Помилка"));
          } else {
            file.write(built.bytes.data(), static_cast<qint64>(built.bytes.size()));
            text.prepend(QStringLiteral("Записано «%1».\n\n").arg(path));
            statusLabel_->setText(QStringLiteral("Зібрано"));
          }
        }
        output_->setPlainText(text);
        shownOutput_ = text.toStdString();
        showDiagnostics({});
      });
    watcher->setFuture(QtConcurrent::run([source, entry] {
      ngl::core::Engine engine;
      return engine.buildBytecode(source, entry);
    }));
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
    editor_->setDebugLine(0);
    setExecutionUi(true, true);
    statusLabel_->setText(QStringLiteral("Налагодження…"));

    const std::string source = editor_->toPlainText().toStdString();
    const std::string input = input_->toPlainText().toStdString();
    const std::string entry = entryPath();
    ngl::core::DebugOptions options;
    for (const int line : editor_->breakpoints()) {
      options.breakpoints.push_back(line);
    }
    options.stopOnStart = true;
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, input, options, entry, this] {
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
          shared->debugCondition.wait(
            lock, [&shared, this] { return shared->debugCommandHandled || stop_.load(); });
          if (stop_.load()) {
            shared->debugPaused = false;
            return ngl::core::DebugCommand::Stop;
          }
          const ngl::core::DebugCommand command = shared->debugCommand;
          shared->debugPaused = false;
          return command;
        },
        &stop_, &inputStream, entry);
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
    editor_->setDebugLine(0);
    setExecutionUi(true, false);
    statusLabel_->setText(QStringLiteral("Виконується…"));
    const std::string source = editor_->toPlainText().toStdString();
    const std::string input = input_->toPlainText().toStdString();
    const std::string entry = entryPath();
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, input, entry, this] {
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      const auto result = runEditorProgram(source, input, stream, &stop_, entry);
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
      if (sameSourceFile(debugSnapshot.path)) {
        if (editor_->debugLine() != debugSnapshot.line) {
          editor_->setDebugLine(debugSnapshot.line);
        }
        statusLabel_->setText(QStringLiteral("Пауза на рядку %1").arg(debugSnapshot.line));
      } else {
        editor_->setDebugLine(0);
        statusLabel_->setText(
          QStringLiteral("Пауза у %1, рядок %2")
            .arg(QFileInfo(QString::fromStdString(debugSnapshot.path)).fileName())
            .arg(debugSnapshot.line));
      }
    }
    if (!done) {
      return;
    }
    editor_->setDebugLine(0);
    timer_->stop();
    setExecutionUi(false, false);
    const bool changed = checker_->revision() != runningRevision_;
    if (!changed) {
      showDiagnostics(diagnostics);
      for (int index = 0; index < errors_->count(); ++index) {
        QListWidgetItem *item = errors_->item(index);
        const QString target = item->data(Qt::UserRole + 2).toString();
        if (!target.isEmpty() && !sameSourceFile(target.toStdString())) {
          jumpTo(item);
          break;
        }
      }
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
    std::vector<ngl::core::Diagnostic> here;
    here.reserve(diagnostics.size());
    errors_->clear();
    for (const auto &diagnostic : diagnostics) {
      auto *item =
        new QListWidgetItem(QString::fromStdString(ngl::core::formatDiagnostic(diagnostic)));
      item->setData(Qt::UserRole, diagnostic.line);
      item->setData(Qt::UserRole + 1, diagnostic.column);
      item->setData(Qt::UserRole + 2, QString::fromStdString(diagnostic.path));
      if (diagnostic.path.empty() || sameSourceFile(diagnostic.path)) {
        here.push_back(diagnostic);
      }
      errors_->addItem(item);
    }
    editor_->setDiagnostics(here);
  }

  void jumpTo(QListWidgetItem *item) {
    if (item == nullptr) {
      return;
    }
    const QString target = item->data(Qt::UserRole + 2).toString();
    if (!target.isEmpty() && !sameSourceFile(target.toStdString())) {
      if (!confirmDiscard()) {
        return;
      }
      if (!openLinkedFile(target)) {
        return;
      }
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

  void showContextHelp() {
    QTextCursor cursor = editor_->textCursor();
    const QString block = cursor.block().text();
    const int position = cursor.positionInBlock();
    QString word;
    if (position < block.size()) {
      const QChar character = block.at(position);
      if (QStringLiteral("+-*/%<>=!").contains(character)) {
        int start = position;
        int end = position + 1;
        while (start > 0 && QStringLiteral("+-*/%<>=!").contains(block.at(start - 1))) {
          --start;
        }
        while (end < block.size() && QStringLiteral("+-*/%<>=!").contains(block.at(end))) {
          ++end;
        }
        word = block.mid(start, end - start);
      }
    }
    if (word.isEmpty()) {
      cursor.select(QTextCursor::WordUnderCursor);
      word = cursor.selectedText();
    }
    help_->showTopic(word);
  }

  void joinWorker() {
    if (worker_.joinable()) {
      worker_.join();
    }
  }

  CodeEditor *editor_ = nullptr;
  LanguageHelp *help_ = nullptr;
  QPlainTextEdit *output_ = nullptr;
  QPlainTextEdit *input_ = nullptr;
  QTabWidget *bottomTabs_ = nullptr;
  QListWidget *errors_ = nullptr;
  QListWidget *debugValues_ = nullptr;
  QListWidget *projectFiles_ = nullptr;
  QLabel *cursorLabel_ = nullptr;
  QLabel *statusLabel_ = nullptr;
  QAction *runAction_ = nullptr;
  QAction *assembleAction_ = nullptr;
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
  QString projectDirectory_;
  QString libraryDirectory_;
  QString exampleFile_;
  bool dirty_ = false;
  QString cleanText_;
  QString exampleTitle_;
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
