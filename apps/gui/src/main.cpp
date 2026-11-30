#include <core/engine.hpp>

#include "code_editor.hpp"
#include "editor_settings.hpp"
#include "file_sidebar.hpp"
#include "language_help.hpp"
#include "library_examples.hpp"
#include "line_highlighter.hpp"
#include "live_input.hpp"
#include "recent_files.hpp"
#include "run_console.hpp"
#include "run_program.hpp"
#include "source_checker.hpp"
#include "ui_icons.hpp"

#include <algorithm>
#include <cmath>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSplitter>
#include <QSplitterHandle>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTextBlock>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <condition_variable>
#include <istream>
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
  std::shared_ptr<LiveInput> liveInput;
  std::unique_ptr<LiveInputBuf> inputBuf;
  std::unique_ptr<std::istream> inputStream;
  ngl::core::Drawing drawing;
};

[[nodiscard]] int sourceLineInListing(const QString &row) {
  const QString marker = QStringLiteral("; рядок ");
  const int at = row.indexOf(marker);
  if (at < 0) {
    return 0;
  }
  bool ok = false;
  const int line = row.mid(at + marker.size()).section(QLatin1Char(','), 0, 0).trimmed().toInt(&ok);
  return ok ? line : 0;
}

[[nodiscard]] int listingRowForSourceLine(const QString &listing, int sourceLine) {
  if (sourceLine <= 0) {
    return 0;
  }
  const QString needle = QStringLiteral("; рядок %1,").arg(sourceLine);
  const QStringList rows = listing.split(QLatin1Char('\n'));
  for (int index = 0; index < rows.size(); ++index) {
    if (rows[index].contains(needle)) {
      return index + 1;
    }
  }
  return 0;
}

class DrawingView : public QWidget {
public:
  explicit DrawingView(QWidget *parent = nullptr) : QWidget(parent) {
    setObjectName(QStringLiteral("drawing"));
  }

  void setPicture(std::vector<ngl::core::PenSegment> segments, double canvasWidth,
                  double canvasHeight) {
    segments_ = std::move(segments);
    canvasWidth_ = canvasWidth;
    canvasHeight_ = canvasHeight;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(226, 232, 240));
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (width() <= 0 || height() <= 0 || canvasWidth_ <= 0 || canvasHeight_ <= 0) {
      return;
    }
    const double scale = std::min(static_cast<double>(width()) / canvasWidth_,
                                  static_cast<double>(height()) / canvasHeight_);
    const double originX = (static_cast<double>(width()) - canvasWidth_ * scale) / 2.0;
    const double originY = (static_cast<double>(height()) - canvasHeight_ * scale) / 2.0;
    painter.fillRect(QRectF(originX, originY, canvasWidth_ * scale, canvasHeight_ * scale),
                     Qt::white);
    const auto point = [&](double x, double y) {
      return QPointF(originX + x * scale, originY + y * scale);
    };
    for (const ngl::core::PenSegment &segment : segments_) {
      QColor color(static_cast<int>((segment.color >> 16) & 0xFF),
                   static_cast<int>((segment.color >> 8) & 0xFF),
                   static_cast<int>(segment.color & 0xFF));
      const qreal stroke = std::max(1.0, segment.width * scale);
      painter.setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter.drawLine(point(segment.x1, segment.y1), point(segment.x2, segment.y2));
    }
  }

private:
  std::vector<ngl::core::PenSegment> segments_;
  double canvasWidth_ = ngl::core::Drawing::defaultWidth;
  double canvasHeight_ = ngl::core::Drawing::defaultHeight;
};

class DrawingWindow : public QWidget {
public:
  explicit DrawingWindow(QWidget *parent = nullptr) : QWidget(parent, Qt::Window) {
    setObjectName(QStringLiteral("drawingWindow"));
    setWindowTitle(QStringLiteral("Малюнок"));
    setAttribute(Qt::WA_QuitOnClose, false);
    resize(static_cast<int>(ngl::core::Drawing::defaultWidth),
           static_cast<int>(ngl::core::Drawing::defaultHeight));
    view_ = new DrawingView(this);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(view_);
  }

  void setPicture(std::vector<ngl::core::PenSegment> segments, double canvasWidth,
                  double canvasHeight) {
    view_->setPicture(std::move(segments), canvasWidth, canvasHeight);
    const int nextWidth = std::max(1, static_cast<int>(std::lround(canvasWidth)));
    const int nextHeight = std::max(1, static_cast<int>(std::lround(canvasHeight)));
    if (nextWidth != shownWidth_ || nextHeight != shownHeight_) {
      shownWidth_ = nextWidth;
      shownHeight_ = nextHeight;
      resize(nextWidth, nextHeight);
    }
  }

private:
  DrawingView *view_ = nullptr;
  int shownWidth_ = static_cast<int>(ngl::core::Drawing::defaultWidth);
  int shownHeight_ = static_cast<int>(ngl::core::Drawing::defaultHeight);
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

QString shortenListingLine(QString line) {
  const QChar open(0x00AB);
  const QChar close(0x00BB);
  qsizetype start = 0;
  while ((start = line.indexOf(open, start)) >= 0) {
    const qsizetype end = line.indexOf(close, start + 1);
    if (end < 0) {
      break;
    }
    const qsizetype inner = end - start - 1;
    if (inner > 12) {
      const QString brief = line.mid(start + 1, 12) + QStringLiteral("…");
      line.replace(start + 1, inner, brief);
      start = start + brief.size() + 1;
    } else {
      start = end + 1;
    }
  }
  if (line.size() > 140) {
    line = line.left(137) + QStringLiteral("…");
  }
  return line;
}

class EditorPage : public QWidget {
public:
  explicit EditorPage(QWidget *parent = nullptr) : QWidget(parent) {}

  CodeEditor *editor = nullptr;
  QStackedWidget *stack = nullptr;
  QWidget *welcome = nullptr;
  LineHighlighter *highlighter = nullptr;
  SourceChecker *checker = nullptr;
  QString path;
  QString exampleFile;
  QString exampleTitle;
  QString originKey;
  QString cleanText;
  bool dirty = false;
  bool bytecode = false;
  std::string bytes;
  std::vector<ngl::core::Diagnostic> diagnostics;
  std::vector<ngl::core::Symbol> symbols;
};

class IdeWindow : public QMainWindow {
public:
  IdeWindow() {
    setWindowTitle(QStringLiteral("Соловей"));
    resize(980, 680);

    editors_ = new QTabWidget(this);
    editors_->setObjectName(QStringLiteral("editors"));
    editors_->setDocumentMode(true);
    editors_->setTabsClosable(true);
    editors_->setMovable(true);
    output_ = new QPlainTextEdit(this);
    errors_ = new QListWidget(this);
    debugValues_ = new QTreeWidget(this);
    debugValues_->setObjectName(QStringLiteral("debugValues"));
    debugValues_->setHeaderHidden(true);
    debugValues_->setAlternatingRowColors(true);
    debugValues_->setContextMenuPolicy(Qt::CustomContextMenu);
    output_->setReadOnly(true);
    output_->setPlaceholderText(QStringLiteral("Вивід програми"));
    errors_->setAlternatingRowColors(true);

    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    output_->setFont(defaultEditorFont());
    applyWindowTheme(loadWindowThemeSettings(settings));

    auto *outputPanel = new QWidget(this);
    auto *outputLayout = new QVBoxLayout(outputPanel);
    outputLayout->setContentsMargins(0, 0, 0, 0);
    input_ = new QPlainTextEdit(outputPanel);
    input_->setObjectName(QStringLiteral("programInput"));
    input_->setPlaceholderText(QStringLiteral("Введення"));
    input_->setFont(defaultEditorFont());
    input_->setMinimumHeight(48);
    input_->installEventFilter(this);
    auto *ioSplit = new QSplitter(Qt::Vertical, outputPanel);
    ioSplit->setObjectName(QStringLiteral("programIo"));
    ioSplit->addWidget(output_);
    ioSplit->addWidget(input_);
    ioSplit->setStretchFactor(0, 3);
    ioSplit->setStretchFactor(1, 1);
    ioSplit->setSizes({220, 72});
    outputLayout->addWidget(ioSplit);

    bottomTabs_ = new QTabWidget(this);
    bottomTabs_->setObjectName(QStringLiteral("bottomTabs"));
    bottomTabs_->setTabPosition(QTabWidget::South);
    bottomTabs_->setMovable(false);
    bottomTabs_->addTab(outputPanel, QStringLiteral("Вивід програми"));
    bottomTabs_->addTab(errors_, QStringLiteral("Помилки"));
    bottomTabs_->addTab(debugValues_, QStringLiteral("Значення"));

    auto *vertical = new QSplitter(Qt::Vertical, this);
    vertical->addWidget(editors_);
    vertical->addWidget(bottomTabs_);
    vertical->setStretchFactor(0, 3);
    vertical->setStretchFactor(1, 1);
    fileSidebar_ = new FileSidebar(this);
    projectFiles_ = fileSidebar_->list();
    auto *outlinePanel = new QWidget(this);
    auto *outlineLayout = new QVBoxLayout(outlinePanel);
    outlineLayout->setContentsMargins(8, 4, 8, 4);
    outlineLayout->setSpacing(4);
    auto *outlineTitle = new QLabel(QStringLiteral("Зміст"), outlinePanel);
    outline_ = new QListWidget(outlinePanel);
    outline_->setObjectName(QStringLiteral("outline"));
    outline_->setAlternatingRowColors(true);
    outlineLayout->addWidget(outlineTitle);
    outlineLayout->addWidget(outline_, 1);
    auto *sideSplit = new QSplitter(Qt::Vertical, this);
    sideSplit->addWidget(fileSidebar_);
    sideSplit->addWidget(outlinePanel);
    sideSplit->setStretchFactor(0, 2);
    sideSplit->setStretchFactor(1, 1);
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(sideSplit);
    splitter->addWidget(vertical);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setHandleWidth(5);
    splitter->setSizes({220, 760});
    if (QSplitterHandle *handle = splitter->handle(1)) {
      handle->setStyleSheet(
        QStringLiteral("background: palette(base); border-left: 1px solid palette(mid);"));
    }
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
    auto *newAction = fileMenu->addAction(QStringLiteral("Новий"));
    newAction->setShortcut(QKeySequence::New);
    assignIcon(newAction, "file-plus");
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
    auto *closeTabAction = fileMenu->addAction(QStringLiteral("Закрити вкладку"));
    closeTabAction->setShortcut(QKeySequence::Close);
    assignIcon(closeTabAction, "x");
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
    auto *goToLineAction = editMenu->addAction(QStringLiteral("Перейти до рядка"));
    goToLineAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    auto *nextDiagnosticAction = editMenu->addAction(QStringLiteral("Наступна помилка"));
    nextDiagnosticAction->setShortcut(QKeySequence(Qt::Key_F8));
    auto *previousDiagnosticAction = editMenu->addAction(QStringLiteral("Попередня помилка"));
    previousDiagnosticAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F8));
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
    help_->applyAppearance(loadWindowThemeSettings(settings),
                           loadSyntaxHighlightSettings(settings));
    auto *helpMenu = menuBar()->addMenu(QStringLiteral("Довідка"));
    auto *contextHelpAction = helpMenu->addAction(QStringLiteral("Довідка за словом"));
    contextHelpAction->setShortcut(QKeySequence::HelpContents);
    contextHelpAction->setShortcutContext(Qt::ApplicationShortcut);
    assignIcon(contextHelpAction, "book-open");
    auto *contentsAction = helpMenu->addAction(QStringLiteral("Зміст довідки"));
    assignIcon(contentsAction, "book-open");
    helpMenu->addSeparator();
    auto *aboutAction = helpMenu->addAction(QStringLiteral("Про програму…"));
    auto *aboutQtAction = helpMenu->addAction(QStringLiteral("Про Qt…"));
    connect(contextHelpAction, &QAction::triggered, this, [this] { showContextHelp(); });
    connect(contentsAction, &QAction::triggered, this, [this] { help_->showTopic(QString()); });
    connect(aboutAction, &QAction::triggered, this, [this] { showAbout(); });
    connect(aboutQtAction, &QAction::triggered, this,
            [this] { QMessageBox::aboutQt(this, QStringLiteral("Про Qt")); });

    auto *toolbar = addToolBar(QStringLiteral("Дії"));
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->setIconSize(QSize(20, 20));
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addAction(assembleAction_);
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
    auto *matchCase = new QCheckBox(QStringLiteral("Регістр"), searchBar_);
    matchCase->setChecked(false);
    searchBar_->addWidget(matchCase);
    auto *wholeWord = new QCheckBox(QStringLiteral("Слово"), searchBar_);
    wholeWord->setChecked(false);
    searchBar_->addWidget(wholeWord);
    auto *closeSearch = searchBar_->addAction(QStringLiteral("Закрити пошук"));
    assignIcon(closeSearch, "x");
    searchBar_->hide();

    cursorLabel_ = new QLabel(QStringLiteral("Рядок 1, стовпець 1"), this);
    statusLabel_ = new QLabel(QStringLiteral("Готово"), this);
    formsLabel_ = new QLabel(QStringLiteral("відмінки: …"), this);
    statusBar()->addWidget(cursorLabel_, 1);
    statusBar()->addPermanentWidget(formsLabel_);
    auto *dictionaryWatcher = new QFutureWatcher<bool>(this);
    connect(dictionaryWatcher, &QFutureWatcher<bool>::finished, this, [this, dictionaryWatcher] {
      const bool active = dictionaryWatcher->result();
      dictionaryWatcher->deleteLater();
      if (formsLabel_ != nullptr) {
        formsLabel_->setText(active ? QStringLiteral("відмінки: словник")
                                    : QStringLiteral("відмінки: закінчення"));
      }
    });
    dictionaryWatcher->setFuture(
      QtConcurrent::run([] { return ngl::core::Engine{}.dictionaryActive(); }));
    statusBar()->addPermanentWidget(statusLabel_);

    timer_ = new QTimer(this);
    timer_->setInterval(50);

    connect(newAction, &QAction::triggered, this, [this] { newFile(); });
    connect(openAction, &QAction::triggered, this, [this] { openFile(); });
    connect(openFolderAction, &QAction::triggered, this, [this] { openFolder(); });
    connect(projectFiles_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { openProjectFile(item); });
    connect(projectFiles_, &QListWidget::itemActivated, this,
            [this](QListWidgetItem *item) { openProjectFile(item); });
    connect(saveAction, &QAction::triggered, this, [this] { saveFile(false); });
    connect(saveAsAction, &QAction::triggered, this, [this] { saveFile(true); });
    connect(closeTabAction, &QAction::triggered, this, [this] {
      if (editors_->count() > 0) {
        closePage(editors_->currentIndex());
      }
    });
    connect(settingsAction, &QAction::triggered, this, [this] { configureEditor(); });
    connect(formatAction, &QAction::triggered, this, [this] { formatSource(); });
    connect(findAction, &QAction::triggered, this, [this] {
      searchBar_->show();
      const QString selected = page_->editor->textCursor().selectedText();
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
      page_->editor->setFocus();
    });
    connect(declarationAction, &QAction::triggered, this, [this] { goToDeclaration(); });
    connect(goToLineAction, &QAction::triggered, this, [this] { goToLine(); });
    connect(nextDiagnosticAction, &QAction::triggered, this, [this] { stepDiagnostic(false); });
    connect(previousDiagnosticAction, &QAction::triggered, this, [this] { stepDiagnostic(true); });
    connect(matchCase, &QCheckBox::toggled, this, [this](bool checked) {
      searchMatchCase_ = checked;
      search(false);
    });
    connect(wholeWord, &QCheckBox::toggled, this, [this](bool checked) {
      searchWholeWord_ = checked;
      search(false);
    });
    connect(outline_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { jumpTo(item); });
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
    connect(editors_, &QTabWidget::currentChanged, this,
            [this](int index) { activatePage(index); });
    connect(editors_, &QTabWidget::tabCloseRequested, this,
            [this](int index) { closePage(index); });
    connect(errors_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { jumpTo(item); });
    connect(timer_, &QTimer::timeout, this, [this] { pollRun(); });
    connect(debugValues_, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem *item, int) { jumpToDebugItem(item); });
    connect(debugValues_, &QTreeWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
              QTreeWidgetItem *item = debugValues_->itemAt(pos);
              if (item == nullptr) {
                return;
              }
              QMenu menu(debugValues_);
              menu.addAction(QStringLiteral("Копіювати значення"), this,
                             [this, item] { copyDebugValue(item); });
              menu.exec(debugValues_->viewport()->mapToGlobal(pos));
            });

    addPage();
    restoreSession();
    updateTitle();
    updateCursor();
  }

  ~IdeWindow() override { joinWorker(); }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched == input_ && event->type() == QEvent::KeyPress && running_) {
      const auto *key = static_cast<const QKeyEvent *>(event);
      const bool typing =
        (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) ==
        Qt::NoModifier;
      if (typing && key->key() == Qt::Key_Up) {
        recallInput(true);
        return true;
      }
      if (typing && key->key() == Qt::Key_Down) {
        recallInput(false);
        return true;
      }
      const bool plainEnter =
        (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
        (key->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier)) ==
          Qt::NoModifier;
      if (plainEnter && acceptsProgramInput(debugPausedNow(), inputWaitingNow())) {
        submitLiveInput();
        return true;
      }
    }
    if (watched == debugValues_ && event->type() == QEvent::KeyPress) {
      const auto *key = static_cast<const QKeyEvent *>(event);
      if (key->key() == Qt::Key_C && key->modifiers() == Qt::ControlModifier) {
        copyDebugValue(debugValues_->currentItem());
        return true;
      }
    }
    return QMainWindow::eventFilter(watched, event);
  }

  void closeEvent(QCloseEvent *event) override {
    for (int index = 0; editors_ != nullptr && index < editors_->count(); ++index) {
      editors_->setCurrentIndex(index);
      if (!confirmDiscard()) {
        event->ignore();
        return;
      }
    }
    if (timer_ != nullptr) {
      timer_->stop();
    }
    if (editors_ != nullptr) {
      for (int index = 0; index < editors_->count(); ++index) {
        auto *tab = static_cast<EditorPage *>(editors_->widget(index));
        if (tab != nullptr && tab->checker != nullptr) {
          tab->checker->invalidate();
        }
      }
    }
    saveSession();
    joinWorker();
    QMainWindow::closeEvent(event);
  }

private:
  void formatSource() {
    if (page_->bytecode) {
      statusLabel_->setText(QStringLiteral("Зібраний файл не форматується"));
      return;
    }
    const std::string source = page_->editor->toPlainText().toStdString();
    const ngl::core::IndentStyle indent = page_->editor->indentStyle();
    const std::uint64_t revision = page_->checker->revision();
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
              if (revision != page_->checker->revision()) {
                return;
              }
              if (result.status != ngl::core::RunStatus::Ok) {
                showDiagnostics(result.diagnostics);
                statusLabel_->setText(QStringLiteral("Не вдалося відформатувати"));
                return;
              }
              page_->editor->applyFormattedText(QString::fromStdString(result.text));
              statusLabel_->setText(QStringLiteral("Відформатовано"));
            });
    watcher->setFuture(QtConcurrent::run([source, indent] {
      ngl::core::Engine engine;
      return engine.format(source, indent);
    }));
  }

  void replaceCurrent() {
    const QString find = searchInput_->text();
    if (find.isEmpty()) {
      statusLabel_->setText(QStringLiteral("Немає тексту для заміни"));
      return;
    }
    QTextCursor cursor = page_->editor->textCursor();
    if (!cursor.hasSelection()) {
      if (!page_->editor->findText(find, false)) {
        statusLabel_->setText(QStringLiteral("Збігів не знайдено"));
        return;
      }
      cursor = page_->editor->textCursor();
    }
    if (cursor.selectedText() == find) {
      cursor.insertText(replaceInput_->text());
      page_->editor->setTextCursor(cursor);
      if (!page_->editor->findText(find, false)) {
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
    QTextCursor original = page_->editor->textCursor();
    QTextCursor cursor(page_->editor->document());
    cursor.movePosition(QTextCursor::Start);
    int count = 0;
    while (true) {
      cursor = page_->editor->document()->find(
        find, cursor, CodeEditor::textSearchFlags(false, searchMatchCase_, searchWholeWord_));
      if (cursor.isNull()) {
        break;
      }
      cursor.insertText(replaceInput_->text());
      ++count;
    }
    page_->editor->setTextCursor(original);
    statusLabel_->setText(count == 0 ? QStringLiteral("Збігів не знайдено")
                                     : QStringLiteral("Замінено: %1").arg(count));
  }

  void search(bool backward) {
    const QString find = searchInput_->text();
    if (find.isEmpty() || page_ == nullptr || page_->editor == nullptr) {
      statusLabel_->setText(QStringLiteral("Збігів не знайдено"));
      return;
    }
    const bool found = page_->editor->findText(find, backward, searchMatchCase_, searchWholeWord_);
    const QTextDocument::FindFlags flags =
      CodeEditor::textSearchFlags(false, searchMatchCase_, searchWholeWord_);
    int total = 0;
    int current = 0;
    const int here = page_->editor->textCursor().selectionStart();
    QTextCursor cursor(page_->editor->document());
    cursor.movePosition(QTextCursor::Start);
    while (true) {
      cursor = page_->editor->document()->find(find, cursor, flags);
      if (cursor.isNull()) {
        break;
      }
      ++total;
      if (cursor.selectionStart() <= here && here < cursor.selectionEnd()) {
        current = total;
      }
    }
    statusLabel_->setText(found && total > 0 ? QStringLiteral("%1 з %2").arg(current).arg(total)
                                             : QStringLiteral("Збігів не знайдено"));
  }

  void goToLine() {
    if (page_ == nullptr || page_->editor == nullptr) {
      return;
    }
    bool accepted = false;
    const int line = QInputDialog::getInt(
      this, QStringLiteral("Перейти до рядка"), QStringLiteral("Рядок"),
      page_->editor->textCursor().blockNumber() + 1, 1, page_->editor->blockCount(), 1, &accepted);
    if (!accepted) {
      return;
    }
    QTextCursor cursor(page_->editor->document());
    cursor.setPosition(page_->editor->sourcePosition(line, 1));
    page_->editor->setTextCursor(cursor);
    page_->editor->centerCursor();
    page_->editor->setFocus();
  }

  void stepDiagnostic(bool backward) {
    if (errors_->count() == 0) {
      statusLabel_->setText(QStringLiteral("Помилок немає"));
      return;
    }
    int index = errors_->currentRow();
    if (backward) {
      index = index <= 0 ? errors_->count() - 1 : index - 1;
    } else {
      index = index < 0 || index + 1 >= errors_->count() ? 0 : index + 1;
    }
    errors_->setCurrentRow(index);
    bottomTabs_->setCurrentWidget(errors_);
    jumpTo(errors_->item(index));
  }

  void goToDeclaration() {
    if (page_->bytecode) {
      statusLabel_->setText(QStringLiteral("У зібраному файлі немає тексту програми"));
      return;
    }
    const QTextCursor cursor = page_->editor->textCursor();
    const int line = cursor.blockNumber() + 1;
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    const std::string source = page_->editor->toPlainText().toStdString();
    const std::string entry = entryPath();
    const std::uint64_t revision = page_->checker->revision();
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
              if (revision != page_->checker->revision()) {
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
              QTextCursor target(page_->editor->document());
              target.setPosition(page_->editor->sourcePosition(symbol->declaration.startLine,
                                                               symbol->declaration.startColumn));
              page_->editor->setTextCursor(target);
              page_->editor->centerCursor();
              page_->editor->setFocus();
            });
    watcher->setFuture(QtConcurrent::run([source, line, column, entry] {
      ngl::core::Engine engine;
      return engine.declaration(source, line, column, entry);
    }));
  }

  void configureEditor() {
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    EditorSettingsDialog dialog(page_->editor->font(), loadSyntaxHighlightSettings(settings),
                                loadWindowThemeSettings(settings), loadIndentSettings(settings),
                                this);
    if (dialog.exec() != QDialog::Accepted) {
      return;
    }
    const QFont font = dialog.selectedFont();
    const SyntaxHighlightSettings syntax = dialog.selectedSyntax();
    const WindowThemeSettings theme = dialog.selectedTheme();
    const IndentSettings indent = dialog.selectedIndent();
    for (int index = 0; editors_ != nullptr && index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab == nullptr) {
        continue;
      }
      tab->editor->setFont(font);
      tab->editor->setIndent(indent.tabs, indent.spaces);
    }
    applyWindowTheme(theme);
    for (int index = 0; editors_ != nullptr && index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab != nullptr && tab->highlighter != nullptr) {
        tab->highlighter->applySyntaxSettings(syntax, theme.base);
      }
    }
    if (help_ != nullptr) {
      help_->applyAppearance(theme, syntax);
    }
    if (!saveEditorFont(settings, font) || !saveAppearanceSettings(settings, syntax, theme) ||
        !saveIndentSettings(settings, indent)) {
      QMessageBox::warning(this, QStringLiteral("Налаштування"),
                           QStringLiteral("Не вдалося зберегти налаштування редактора."));
    }
  }

  void assignIcon(QAction *action, const char *name) {
    action->setProperty("lucide", QString::fromLatin1(name));
    action->setIcon(lucideIcon(name, QApplication::palette()));
  }

  void refreshActionIcons() {
    const QPalette colors = QApplication::palette();
    for (QAction *action : findChildren<QAction *>()) {
      const QByteArray name = action->property("lucide").toString().toLatin1();
      if (!name.isEmpty()) {
        action->setIcon(lucideIcon(name.constData(), colors));
      }
    }
  }

  void setExecutionUi(bool running, bool debugging) {
    running_ = running;
    debugging_ = debugging;
    const bool bytecode = page_ != nullptr && page_->bytecode;
    runAction_->setEnabled(!running);
    assembleAction_->setEnabled(!running && !bytecode);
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
    const QPalette palette = paletteForTheme(theme, QApplication::palette());
    QApplication::setPalette(palette);
    qApp->setStyleSheet(chromeStyleSheetFor(palette));
    refreshActionIcons();
  }

  void updateTitle() {
    if (page_ == nullptr) {
      setWindowTitle(QStringLiteral("Соловей"));
      return;
    }
    QString title = QStringLiteral("Соловей");
    if (!page_->path.isEmpty()) {
      title += QStringLiteral(" — ") + page_->path;
    } else if (!page_->exampleTitle.isEmpty()) {
      title += QStringLiteral(" — приклад «") + page_->exampleTitle + QStringLiteral("»");
    }
    if (page_->dirty) {
      title += QStringLiteral(" *");
    }
    setWindowTitle(title);
  }

  void retitle(EditorPage *tab) {
    if (tab == nullptr || editors_ == nullptr) {
      return;
    }
    QString name;
    if (!tab->path.isEmpty()) {
      name = QFileInfo(tab->path).fileName();
    } else if (!tab->exampleTitle.isEmpty()) {
      name = tab->exampleTitle;
    } else if (showingWelcome(tab)) {
      name = QStringLiteral("Початок");
    } else {
      name = QStringLiteral("Новий");
    }
    if (tab->bytecode && tab->path.isEmpty() && !name.endsWith(QStringLiteral("байткод"))) {
      name += QStringLiteral(" · байткод");
    }
    if (tab->dirty) {
      name += QStringLiteral(" *");
    }
    const int index = editors_->indexOf(tab);
    if (index >= 0) {
      editors_->setTabText(index, name);
      editors_->setTabToolTip(index, tab->path.isEmpty() ? name : tab->path);
    }
    if (page_ == tab) {
      updateTitle();
    }
  }

  void markClean(EditorPage *tab = nullptr) {
    if (tab == nullptr) {
      tab = page_;
    }
    if (tab == nullptr || tab->editor == nullptr) {
      return;
    }
    tab->cleanText = tab->editor->toPlainText();
    tab->dirty = false;
    tab->editor->document()->setModified(false);
    retitle(tab);
  }

  void noteEditorEdit(EditorPage *tab) {
    if (loading_ || tab == nullptr || tab->editor == nullptr) {
      return;
    }
    const bool edited = tab->editor->toPlainText() != tab->cleanText;
    if (edited == tab->dirty) {
      return;
    }
    tab->dirty = edited;
    retitle(tab);
  }

  [[nodiscard]] EditorPage *pageAt(int index) const {
    return editors_ == nullptr ? nullptr : static_cast<EditorPage *>(editors_->widget(index));
  }

  [[nodiscard]] std::string entryPathOf(const EditorPage *tab) const {
    if (tab == nullptr || tab->bytecode) {
      return {};
    }
    if (!tab->path.isEmpty()) {
      return tab->path.toStdString();
    }
    if (libraryDirectory_.isEmpty() || tab->exampleFile.isEmpty()) {
      return {};
    }
    return QDir(libraryDirectory_).filePath(tab->exampleFile).toStdString();
  }

  [[nodiscard]] bool sameFile(const EditorPage *tab, const std::string &path) const {
    if (path.empty()) {
      return true;
    }
    if (tab == nullptr) {
      return false;
    }
    const QString target = QFileInfo(QString::fromStdString(path)).canonicalFilePath();
    if (!tab->path.isEmpty()) {
      return target == QFileInfo(tab->path).canonicalFilePath();
    }
    if (!tab->bytecode && !tab->exampleFile.isEmpty() && !libraryDirectory_.isEmpty()) {
      const QString example = QDir(libraryDirectory_).filePath(tab->exampleFile);
      return target == QFileInfo(example).canonicalFilePath();
    }
    return false;
  }

  [[nodiscard]] EditorPage *findPageByPath(const QString &path) const {
    const QString target = QFileInfo(path).canonicalFilePath();
    if (target.isEmpty() || editors_ == nullptr) {
      return nullptr;
    }
    for (int index = 0; index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab != nullptr && !tab->path.isEmpty() &&
          QFileInfo(tab->path).canonicalFilePath() == target) {
        return tab;
      }
    }
    return nullptr;
  }

  [[nodiscard]] EditorPage *findBytecodePage(const QString &origin) const {
    if (origin.isEmpty() || editors_ == nullptr) {
      return nullptr;
    }
    for (int index = 0; index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab != nullptr && tab->bytecode && tab->originKey == origin) {
        return tab;
      }
    }
    return nullptr;
  }

  [[nodiscard]] bool pageIsBlank(const EditorPage *tab) const {
    return tab != nullptr && !tab->dirty && tab->path.isEmpty() && tab->exampleFile.isEmpty() &&
           !tab->bytecode && tab->editor != nullptr && tab->editor->toPlainText().isEmpty();
  }

  void activatePage(int index) {
    page_ = pageAt(index);
    if (page_ == nullptr) {
      return;
    }
    updateTitle();
    updateCursor();
    setExecutionUi(running_, debugging_);
    showDiagnostics(page_->diagnostics);
    showOutline(page_->symbols);
    if (!page_->path.isEmpty()) {
      refreshProjectFiles(QFileInfo(page_->path).absolutePath());
    } else if (!page_->bytecode && !page_->exampleFile.isEmpty()) {
      refreshProjectFiles(libraryDirectory_);
    }
  }

  EditorPage *addPage() {
    auto *tab = new EditorPage(editors_);
    tab->originKey = QString::number(reinterpret_cast<qulonglong>(tab));
    tab->editor = new CodeEditor(tab);
    tab->stack = new QStackedWidget(tab);
    tab->stack->addWidget(tab->editor);
    auto *layout = new QVBoxLayout(tab);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tab->stack);
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    const QFont font = loadEditorFont(settings);
    const IndentSettings indent = loadIndentSettings(settings);
    tab->editor->setFont(font);
    tab->editor->setIndent(indent.tabs, indent.spaces);
    tab->editor->setFontZoomHandler([this](const QFont &zoomed) {
      for (int index = 0; editors_ != nullptr && index < editors_->count(); ++index) {
        EditorPage *open = pageAt(index);
        if (open != nullptr && open->editor != nullptr) {
          open->editor->setFont(zoomed);
        }
      }
      QSettings stored(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
      if (!saveEditorFont(stored, zoomed)) {
        statusLabel_->setText(QStringLiteral("Не вдалося зберегти шрифт."));
      }
    });
    tab->highlighter =
      new LineHighlighter(tab->editor->document(), tab->editor->palette().color(QPalette::Base));
    tab->highlighter->setParent(tab);
    tab->highlighter->applySyntaxSettings(loadSyntaxHighlightSettings(settings),
                                          tab->editor->palette().color(QPalette::Base));
    tab->checker = new SourceChecker(
      tab->editor,
      [this, tab](const ngl::core::RunResult &result) {
        if (running_ && runPage_ == tab) {
          return;
        }
        tab->symbols = result.symbols;
        if (page_ == tab) {
          showDiagnostics(result.diagnostics);
          showOutline(tab->symbols);
          if (!tab->bytecode) {
            ngl::core::Engine engine;
            tab->editor->setCompletionData(engine.keywords(), result.symbols,
                                           tab->editor->toPlainText().toStdString());
          }
        } else {
          tab->diagnostics = result.diagnostics;
          std::vector<ngl::core::Diagnostic> here;
          for (const auto &diagnostic : result.diagnostics) {
            if (diagnostic.path.empty() || sameFile(tab, diagnostic.path)) {
              here.push_back(diagnostic);
            }
          }
          tab->editor->setDiagnostics(here);
        }
      },
      tab, 350,
      [this, tab](const std::string &source) {
        if (tab->bytecode) {
          return ngl::core::RunResult{};
        }
        ngl::core::Engine engine;
        return engine.check(source, entryPathOf(tab));
      });
    connect(tab->editor, &QPlainTextEdit::textChanged, this, [this, tab] { noteEditorEdit(tab); });
    connect(tab->editor, &QPlainTextEdit::cursorPositionChanged, this, [this, tab] {
      if (page_ == tab) {
        updateCursor();
      }
    });
    editors_->addTab(tab, QStringLiteral("Новий"));
    editors_->setCurrentWidget(tab);
    page_ = tab;
    retitle(tab);
    ngl::core::Engine engine;
    tab->editor->setCompletionData(engine.keywords(), {}, {});
    return tab;
  }

  void closePage(int index) {
    EditorPage *tab = pageAt(index);
    if (tab == nullptr) {
      return;
    }
    if (tab == runPage_ && executionBusy()) {
      statusLabel_->setText(QStringLiteral("Спочатку зупиніть виконання"));
      return;
    }
    editors_->setCurrentIndex(index);
    if (!confirmDiscard()) {
      return;
    }
    if (tab == runPage_) {
      runPage_ = nullptr;
    }
    editors_->removeTab(index);
    tab->deleteLater();
    if (editors_->count() == 0) {
      showWelcome(addPage());
    }
    activatePage(editors_->currentIndex());
  }

  [[nodiscard]] bool showingWelcome(const EditorPage *tab) const {
    return tab != nullptr && tab->stack != nullptr && tab->editor != nullptr &&
           tab->stack->currentWidget() != nullptr && tab->stack->currentWidget() != tab->editor;
  }

  void showEditor(EditorPage *tab) {
    if (tab == nullptr || tab->stack == nullptr || tab->editor == nullptr) {
      return;
    }
    tab->stack->setCurrentWidget(tab->editor);
    retitle(tab);
  }

  void showAbout() {
    const QString version = QStringLiteral(NIGHTINGALE_VERSION);
    const QString text =
      QStringLiteral("<h3>Соловей %1</h3>"
                     "<p>Мова українських речень, редактор і команда для запуску програм.</p>"
                     "<p>Версія програми: <b>%1</b></p>"
                     "<p>© 2026 Ihor Dolinskyi<br>"
                     "Ліцензія: GNU GPL версії 3 або пізнішої.<br>"
                     "Подробиці про сторонні компоненти — у файлі NOTICE.</p>")
        .arg(version);
    QMessageBox::about(this, QStringLiteral("Про програму"), text);
  }

  QWidget *buildWelcome() {
    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("welcomePage"));
    page->setAutoFillBackground(true);
    page->setBackgroundRole(QPalette::Base);
    page->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(0);

    auto *scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("welcomeScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setAutoFillBackground(true);
    scroll->setBackgroundRole(QPalette::Base);
    scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    scroll->viewport()->setAutoFillBackground(true);
    scroll->viewport()->setBackgroundRole(QPalette::Base);

    auto *host = new QWidget;
    host->setAutoFillBackground(true);
    host->setBackgroundRole(QPalette::Base);
    auto *hostLayout = new QHBoxLayout(host);
    hostLayout->setContentsMargins(32, 28, 32, 32);
    hostLayout->setSpacing(0);

    auto *column = new QWidget(host);
    column->setObjectName(QStringLiteral("welcomeColumn"));
    column->setMinimumWidth(320);
    column->setMaximumWidth(680);
    column->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    auto *layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *title = new QLabel(QStringLiteral("Соловей"), column);
    QFont heading = title->font();
    heading.setPointSize(heading.pointSize() + 8);
    heading.setBold(true);
    title->setFont(heading);
    title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto *hint =
      new QLabel(QStringLiteral("Мова, у якій програма складається з українських речень."), column);
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    hint->setForegroundRole(QPalette::PlaceholderText);
    layout->addWidget(title);
    layout->addSpacing(8);
    layout->addWidget(hint);
    layout->addSpacing(20);

    const auto actionButton = [column](const QString &text) {
      auto *button = new QPushButton(text, column);
      button->setMinimumHeight(34);
      button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      return button;
    };
    auto *actions = new QHBoxLayout;
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(8);
    auto *create = actionButton(QStringLiteral("Новий файл"));
    auto *open = actionButton(QStringLiteral("Відкрити"));
    auto *folder = actionButton(QStringLiteral("Відкрити теку"));
    actions->addWidget(create);
    actions->addWidget(open);
    actions->addWidget(folder);
    layout->addLayout(actions);
    connect(create, &QPushButton::clicked, this, [this] { newFile(); });
    connect(open, &QPushButton::clicked, this, [this] { openFile(); });
    connect(folder, &QPushButton::clicked, this, [this] { openFolder(); });

    const auto sectionLabel = [](QWidget *parent, const QString &text) {
      auto *label = new QLabel(text, parent);
      QFont font = label->font();
      font.setBold(true);
      label->setFont(font);
      label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
      label->setForegroundRole(QPalette::PlaceholderText);
      return label;
    };
    const auto buttonColumn = [this, &actionButton, &sectionLabel](
                                QWidget *parent, const QString &titleText,
                                const QList<QPair<QString, QString>> &rows, const auto &activate) {
      auto *panel = new QWidget(parent);
      auto *panelLayout = new QVBoxLayout(panel);
      panelLayout->setContentsMargins(0, 0, 0, 0);
      panelLayout->setSpacing(8);
      panelLayout->addWidget(sectionLabel(panel, titleText));
      for (const auto &row : rows) {
        auto *button = actionButton(row.first);
        button->setToolTip(row.second);
        panelLayout->addWidget(button);
        activate(button, row.second);
      }
      panelLayout->addStretch(1);
      return panel;
    };

    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    QList<QPair<QString, QString>> recentRows;
    for (const QString &path : loadRecentFiles(settings)) {
      if (recentRows.size() == 8 || !QFileInfo::exists(path)) {
        continue;
      }
      recentRows.append({QFileInfo(path).fileName(), path});
    }
    QList<QPair<QString, QString>> exampleRows;
    for (const LibraryExample &example : kLibraryExamples) {
      exampleRows.append({QString::fromUtf8(example.title), QString::fromUtf8(example.file)});
    }

    layout->addSpacing(28);
    auto *sections = new QHBoxLayout;
    sections->setContentsMargins(0, 0, 0, 0);
    sections->setSpacing(24);
    if (!recentRows.isEmpty()) {
      sections->addWidget(buttonColumn(column, QStringLiteral("Нещодавні"), recentRows,
                                       [this](QPushButton *button, const QString &path) {
                                         connect(button, &QPushButton::clicked, this,
                                                 [this, path] { openPath(path); });
                                       }));
    }
    sections->addWidget(buttonColumn(column, QStringLiteral("Приклади"), exampleRows,
                                     [this](QPushButton *button, const QString &file) {
                                       connect(button, &QPushButton::clicked, this, [this, file] {
                                         for (const LibraryExample &example : kLibraryExamples) {
                                           if (QString::fromUtf8(example.file) == file) {
                                             showLibraryExample(example);
                                             return;
                                           }
                                         }
                                       });
                                     }));
    layout->addLayout(sections);

    hostLayout->addStretch(1);
    hostLayout->addWidget(column, 4, Qt::AlignTop);
    hostLayout->addStretch(1);
    scroll->setWidget(host);
    scroll->viewport()->setAutoFillBackground(true);
    scroll->viewport()->setBackgroundRole(QPalette::Base);
    pageLayout->addWidget(scroll);
    return page;
  }

  void showWelcome(EditorPage *tab) {
    if (tab == nullptr || tab->stack == nullptr) {
      return;
    }
    auto *fresh = buildWelcome();
    tab->stack->addWidget(fresh);
    tab->stack->setCurrentWidget(fresh);
    if (tab->welcome != nullptr) {
      tab->stack->removeWidget(tab->welcome);
      tab->welcome->deleteLater();
    }
    tab->welcome = fresh;
    retitle(tab);
  }

  void newFile() {
    EditorPage *tab = page_;
    if (tab == nullptr || !pageIsBlank(tab) || !showingWelcome(tab)) {
      tab = addPage();
    }
    showEditor(tab);
    editors_->setCurrentWidget(tab);
    if (tab->editor != nullptr) {
      tab->editor->setFocus();
    }
  }

  void saveSession() {
    if (editors_ == nullptr) {
      return;
    }
    QStringList paths;
    int current = 0;
    const int active = editors_->currentIndex();
    for (int index = 0; index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab == nullptr || tab->path.isEmpty()) {
        continue;
      }
      if (index == active) {
        current = static_cast<int>(paths.size());
      }
      paths.append(QFileInfo(tab->path).absoluteFilePath());
    }
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    saveEditorSession(settings, collectEditorSession(paths, current));
  }

  void restoreSession() {
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    const EditorSession session = loadEditorSession(settings);
    int opened = 0;
    int target = -1;
    for (int index = 0; index < session.paths.size(); ++index) {
      const QString &path = session.paths.at(index);
      if (!QFileInfo::exists(path) || !openPath(path, true)) {
        continue;
      }
      if (index == session.current) {
        target = editors_->currentIndex();
      }
      ++opened;
    }
    if (opened == 0) {
      showWelcome(page_);
      return;
    }
    if (target >= 0) {
      editors_->setCurrentIndex(target);
    }
  }

  bool presentBytecode(EditorPage *tab, const std::string &bytes) {
    ngl::core::Engine engine;
    const auto listing = engine.listBytecode(bytes);
    QStringList hover;
    QString text;
    const bool ok = listing.status == ngl::core::RunStatus::Ok;
    if (!ok) {
      text = QString::fromStdString(listing.message);
      hover << text;
    } else {
      QStringList lines;
      for (const auto &row : listing.rows) {
        const QString full = QString::fromStdString(row.text);
        hover << full;
        lines << shortenListingLine(full);
      }
      text = lines.join(QLatin1Char('\n'));
    }
    showEditor(tab);
    loading_ = true;
    tab->bytecode = true;
    tab->bytes = bytes;
    tab->editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    tab->editor->setReadOnly(true);
    tab->editor->setHoverLines(hover);
    tab->editor->setPlainText(text);
    loading_ = false;
    if (tab->checker != nullptr) {
      tab->checker->invalidate();
    }
    return ok;
  }

  void presentSource(EditorPage *tab, const QString &text) {
    showEditor(tab);
    loading_ = true;
    tab->bytecode = false;
    tab->bytes.clear();
    tab->editor->setHoverLines({});
    tab->editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    tab->editor->setReadOnly(false);
    tab->editor->setPlainText(text);
    loading_ = false;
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
    if (shared->liveInput) {
      sealLiveInput(*shared->liveInput);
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
      dialog.selectFile(page_->path.isEmpty() ? QStringLiteral("програма.слв") : page_->path);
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

  QString chooseBytecodeFile(const QString &suggested) {
    QFileDialog dialog(this, QStringLiteral("Зберегти байткод"));
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(QStringLiteral("*.слвб;;Усі файли (*)"));
    dialog.setDefaultSuffix(QStringLiteral("слвб"));
    dialog.setDirectory(fileDialogDirectory());
    dialog.selectFile(suggested);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
      return {};
    }
    const QString path = dialog.selectedFiles().front();
    QSettings settings(QStringLiteral("Nightingale"), QStringLiteral("Nightingale"));
    settings.setValue(QStringLiteral("editor/lastDirectory"), QFileInfo(path).absolutePath());
    return path;
  }

  void showLibraryExample(const LibraryExample &example) {
    materializeLibrary();
    const QString fileName = QString::fromUtf8(example.file);
    for (int index = 0; index < editors_->count(); ++index) {
      EditorPage *tab = pageAt(index);
      if (tab != nullptr && !tab->bytecode && tab->path.isEmpty() && tab->exampleFile == fileName) {
        editors_->setCurrentWidget(tab);
        return;
      }
    }
    QFile file(QStringLiteral(":/examples/") + fileName);
    if (!file.open(QIODevice::ReadOnly)) {
      QMessageBox::warning(this, QStringLiteral("Соловей"),
                           QStringLiteral("Не вдалося відкрити приклад."));
      return;
    }
    const QString text = QString::fromUtf8(file.readAll());
    EditorPage *tab = pageIsBlank(page_) ? page_ : addPage();
    presentSource(tab, text);
    tab->path.clear();
    tab->exampleFile = fileName;
    tab->exampleTitle = QString::fromUtf8(example.title);
    tab->originKey = fileName;
    markClean(tab);
    editors_->setCurrentWidget(tab);
    refreshProjectFiles(libraryDirectory_);
    if (!running_ && statusLabel_ != nullptr) {
      statusLabel_->setText(QStringLiteral("Приклад «%1»").arg(tab->exampleTitle));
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

  void openLibraryExample(const LibraryExample &example) { showLibraryExample(example); }

  void updateCursor() {
    if (page_ == nullptr || page_->editor == nullptr || cursorLabel_ == nullptr) {
      return;
    }
    const QTextCursor cursor = page_->editor->textCursor();
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    cursorLabel_->setText(
      QStringLiteral("Рядок %1, стовпець %2").arg(cursor.blockNumber() + 1).arg(column));
  }

  bool confirmDiscard() {
    if (page_ == nullptr || !page_->dirty) {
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
    const QString path = chooseProgramFile(false);
    if (path.isEmpty()) {
      return;
    }
    openPath(path);
  }

  [[nodiscard]] std::string entryPath() const { return entryPathOf(page_); }

  [[nodiscard]] bool sameSourceFile(const std::string &path) const { return sameFile(page_, path); }

  void refreshProjectFiles(const QString &directory) {
    if (projectFiles_ == nullptr) {
      return;
    }
    projectDirectory_ = directory;
    projectFiles_->clear();
    if (directory.isEmpty() || !QDir(directory).exists()) {
      if (fileSidebar_ != nullptr) {
        fileSidebar_->showDirectory({}, 0);
      }
      return;
    }
    const QFileInfoList files = QDir(directory).entryInfoList(
      {QStringLiteral("*.слв"), QStringLiteral("*.слвб")}, QDir::Files, QDir::Name);
    const QString current =
      !page_->path.isEmpty()
        ? QFileInfo(page_->path).canonicalFilePath()
        : (page_->exampleFile.isEmpty() || libraryDirectory_.isEmpty()
             ? QString()
             : QFileInfo(QDir(libraryDirectory_).filePath(page_->exampleFile)).canonicalFilePath());
    for (const QFileInfo &info : files) {
      auto *item = new QListWidgetItem(info.fileName(), projectFiles_);
      item->setData(Qt::UserRole, info.absoluteFilePath());
      item->setToolTip(info.fileName());
      bool opened = false;
      for (int index = 0; editors_ != nullptr && index < editors_->count(); ++index) {
        if (sameFile(pageAt(index), info.absoluteFilePath().toStdString())) {
          opened = true;
          break;
        }
      }
      item->setData(fileOpenRole, opened);
      if (!current.isEmpty() && info.canonicalFilePath() == current) {
        projectFiles_->setCurrentItem(item);
      }
    }
    if (fileSidebar_ != nullptr) {
      fileSidebar_->showDirectory(directory, projectFiles_->count());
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
    if (EditorPage *found = findPageByPath(next)) {
      editors_->setCurrentWidget(found);
      return;
    }
    openLinkedFile(next);
  }

  bool openPath(const QString &path, bool quiet = false) {
    if (EditorPage *found = findPageByPath(path)) {
      editors_->setCurrentWidget(found);
      return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      if (!quiet) {
        QMessageBox::warning(this, QStringLiteral("Соловей"),
                             QStringLiteral("Не вдалося відкрити файл."));
      }
      return false;
    }
    const QByteArray raw = file.readAll();
    const std::string bytes(raw.constData(), static_cast<std::size_t>(raw.size()));
    EditorPage *tab = pageIsBlank(page_) ? page_ : addPage();
    if (ngl::core::isBytecode(bytes)) {
      if (!presentBytecode(tab, bytes)) {
        output_->setPlainText(tab->editor->toPlainText());
        shownOutput_ = tab->editor->toPlainText().toStdString();
      }
    } else {
      presentSource(tab, QString::fromUtf8(raw));
    }
    tab->path = path;
    tab->originKey = path;
    tab->exampleTitle.clear();
    tab->exampleFile.clear();
    markClean(tab);
    editors_->setCurrentWidget(tab);
    rememberPath(path);
    refreshProjectFiles(QFileInfo(path).absolutePath());
    if (!running_ && tab->bytecode) {
      showDiagnostics({});
      statusLabel_->setText(QStringLiteral("Байткод"));
    }
    return true;
  }

  bool saveFile(bool saveAs) {
    if (page_->bytecode) {
      statusLabel_->setText(QStringLiteral("Зібраний файл лише для перегляду й запуску"));
      return false;
    }
    QString path = page_->path;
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
    file.write(page_->editor->toPlainText().toUtf8());
    page_->path = path;
    page_->originKey = path;
    page_->exampleTitle.clear();
    page_->exampleFile.clear();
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
      connect(action, &QAction::triggered, this, [this, path] { openPath(path); });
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
    if (page_ != nullptr && showingWelcome(page_)) {
      showWelcome(page_);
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
    if (shared_ && shared_->liveInput) {
      sealLiveInput(*shared_->liveInput);
    }
    sendDebugCommand(ngl::core::DebugCommand::Stop);
  }

  void armLiveInput(const std::string &preload) {
    shared_->liveInput = std::make_shared<LiveInput>();
    shared_->inputBuf = std::make_unique<LiveInputBuf>(shared_->liveInput);
    if (!preload.empty()) {
      appendLiveLines(*shared_->liveInput, preload);
    }
    shared_->inputStream = std::make_unique<std::istream>(shared_->inputBuf.get());
    input_->clear();
    input_->setPlaceholderText(QStringLiteral("Введення"));
    inputPrompted_ = false;
    inputHistory_.clear();
    echoes_.clear();
    debugValues_->clear();
    debugValues_->setProperty("snapshot", QString());
  }

  [[nodiscard]] bool debugPausedNow() const {
    if (!shared_) {
      return false;
    }
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->debugPaused;
  }

  [[nodiscard]] bool inputWaitingNow() const {
    if (!shared_ || !shared_->liveInput) {
      return false;
    }
    std::lock_guard<std::mutex> lock(shared_->liveInput->mutex);
    return shared_->liveInput->waiting && !shared_->liveInput->closed;
  }

  void recallInput(bool older) {
    const std::string current = input_->toPlainText().toStdString();
    const std::optional<std::string> next =
      older ? inputHistory_.older(current) : inputHistory_.newer();
    if (!next) {
      return;
    }
    input_->setPlainText(QString::fromStdString(*next));
    QTextCursor cursor = input_->textCursor();
    cursor.movePosition(QTextCursor::End);
    input_->setTextCursor(cursor);
  }

  void submitLiveInput() {
    const auto shared = shared_;
    if (!shared || !shared->liveInput || !running_) {
      return;
    }
    if (!acceptsProgramInput(debugPausedNow(), inputWaitingNow())) {
      return;
    }
    const std::string text = input_->toPlainText().toStdString();
    input_->clear();
    inputHistory_.push(text);
    std::size_t at = 0;
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      at = shared->output.size();
    }
    echoes_.push_back(InputEcho{at, echoSubmittedInput(text)});
    appendLiveLines(*shared->liveInput, text);
    publishRunOutput();
  }

  void publishRunOutput() {
    if (!shared_) {
      return;
    }
    std::string output;
    {
      std::lock_guard<std::mutex> lock(shared_->mutex);
      output = shared_->output;
    }
    const std::string merged = mergeProgramOutput(output, echoes_);
    if (merged == shownOutput_) {
      return;
    }
    output_->setPlainText(QString::fromStdString(merged));
    shownOutput_ = std::move(merged);
    QTextCursor cursor = output_->textCursor();
    cursor.movePosition(QTextCursor::End);
    output_->setTextCursor(cursor);
  }

  void jumpToDebugItem(QTreeWidgetItem *item) {
    if (item == nullptr || page_ == nullptr || page_->editor == nullptr) {
      return;
    }
    const int line = item->data(0, Qt::UserRole + 1).toInt();
    if (line < 1) {
      return;
    }
    const QString path = item->data(0, Qt::UserRole + 2).toString();
    if (!path.isEmpty() && !sameFile(page_, path.toStdString()) && !openLinkedFile(path)) {
      return;
    }
    if (page_ == nullptr || page_->editor == nullptr) {
      return;
    }
    QTextCursor cursor(page_->editor->document());
    cursor.setPosition(page_->editor->sourcePosition(line, 1));
    page_->editor->setTextCursor(cursor);
    page_->editor->centerCursor();
    page_->editor->setFocus();
  }

  void copyDebugValue(QTreeWidgetItem *item) {
    if (item == nullptr) {
      return;
    }
    const QString value = item->data(0, Qt::UserRole).toString();
    QGuiApplication::clipboard()->setText(value.isEmpty() ? item->text(0) : value);
  }

  void assembleProgram() {
    if (running_) {
      return;
    }
    if (page_->bytecode) {
      statusLabel_->setText(QStringLiteral("Це вже зібраний файл"));
      return;
    }
    const std::string source = page_->editor->toPlainText().toStdString();
    const std::string entry = entryPath();
    const QString userPath = page_->path;
    const QString origin = page_->originKey;
    const QString title = page_->exampleTitle;
    const QString exampleFile = page_->exampleFile;
    statusLabel_->setText(QStringLiteral("Збирання…"));
    auto *watcher = new QFutureWatcher<ngl::core::BytecodeResult>(this);
    connect(watcher, &QFutureWatcher<ngl::core::BytecodeResult>::finished, this,
            [this, watcher, userPath, origin, title, exampleFile] {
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
                shownOutput_ = text.toStdString();
                statusLabel_->setText(QStringLiteral("Помилка"));
                return;
              }
              QString written;
              if (!userPath.isEmpty()) {
                written =
                  QString::fromStdString(ngl::core::bytecodePathFor(userPath.toStdString()));
              } else if (EditorPage *previous = findBytecodePage(origin);
                         previous != nullptr && !previous->path.isEmpty()) {
                written = previous->path;
              } else {
                const QString suggested =
                  exampleFile.isEmpty()
                    ? QStringLiteral("програма.слвб")
                    : QFileInfo(QString::fromStdString(
                                  ngl::core::bytecodePathFor(exampleFile.toStdString())))
                        .fileName();
                written = chooseBytecodeFile(suggested);
              }
              QString note = QStringLiteral("Файл байткоду не вибрано.");
              if (!written.isEmpty()) {
                QFile file(written);
                if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                  note = QStringLiteral("Не вдалося записати файл байткоду.");
                  written.clear();
                } else {
                  file.write(built.bytes.data(), static_cast<qint64>(built.bytes.size()));
                  note = QStringLiteral("Записано «%1».").arg(written);
                  refreshProjectFiles(QFileInfo(written).absolutePath());
                }
              }
              EditorPage *tab = nullptr;
              if (!written.isEmpty()) {
                tab = findPageByPath(written);
              }
              if (tab == nullptr) {
                tab = findBytecodePage(origin);
              }
              if (tab == nullptr) {
                tab = addPage();
              }
              presentBytecode(tab, built.bytes);
              tab->path = written;
              tab->exampleFile.clear();
              tab->exampleTitle = title;
              tab->originKey = origin.isEmpty() ? written : origin;
              markClean(tab);
              editors_->setCurrentWidget(tab);
              output_->setPlainText(note);
              shownOutput_ = note.toStdString();
              showDiagnostics({});
              statusLabel_->setText(written.isEmpty() ? QStringLiteral("Файл не вибрано")
                                                      : QStringLiteral("Зібрано"));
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
    if (page_ == nullptr || page_->editor == nullptr || showingWelcome(page_)) {
      statusLabel_->setText(QStringLiteral("Спочатку відкрийте файл або створіть новий."));
      return;
    }
    runPage_ = page_;
    page_->checker->invalidate();
    runningRevision_ = page_->checker->revision();
    joinWorker();
    stop_.store(false);
    shared_ = std::make_shared<SharedRun>();
    shared_->debugPaused = false;
    shownOutput_.clear();
    drawingGeneration_ = 0;
    if (drawingWindow_ != nullptr) {
      drawingWindow_->setPicture({}, ngl::core::Drawing::defaultWidth,
                                 ngl::core::Drawing::defaultHeight);
    }
    output_->clear();
    errors_->clear();
    debugValues_->clear();
    debugValues_->setProperty("snapshot", QString());
    page_->editor->setDebugLine(0);
    setExecutionUi(true, true);
    statusLabel_->setText(QStringLiteral("Налагодження…"));

    const std::string source = page_->editor->toPlainText().toStdString();
    const std::string entry = entryPath();
    const bool bytecode = page_->bytecode;
    const std::string bytes = page_->bytes;
    armLiveInput(input_->toPlainText().toStdString());
    ngl::core::DebugOptions options;
    if (bytecode) {
      const QStringList rows = page_->editor->toPlainText().split(QLatin1Char('\n'));
      for (const int line : page_->editor->breakpoints()) {
        if (line >= 1 && line <= rows.size()) {
          const int sourceLine = sourceLineInListing(rows.at(line - 1));
          if (sourceLine > 0) {
            options.breakpoints.push_back(sourceLine);
          }
        }
      }
    } else {
      for (const int line : page_->editor->breakpoints()) {
        options.breakpoints.push_back(line);
      }
    }
    options.stopOnStart = options.breakpoints.empty();
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, options, entry, bytecode, bytes, this] {
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      ngl::core::Engine engine;
      auto result = bytecode ? engine.runDebugBytecode(
                                 bytes, stream, options,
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
                                 &stop_, shared->inputStream.get(), &shared->drawing)
                             : engine.runDebug(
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
                                 &stop_, shared->inputStream.get(), entry, &shared->drawing);
      if (!result.message.empty() && result.diagnostics.empty()) {
        result.diagnostics.push_back(
          ngl::core::Diagnostic{result.message, 1, 1, ngl::core::SourceSpan{}});
      }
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
    if (page_ == nullptr || page_->editor == nullptr || showingWelcome(page_)) {
      statusLabel_->setText(QStringLiteral("Спочатку відкрийте файл або створіть новий."));
      return;
    }
    runPage_ = page_;
    page_->checker->invalidate();
    runningRevision_ = page_->checker->revision();
    joinWorker();
    stop_.store(false);
    shared_ = std::make_shared<SharedRun>();
    shownOutput_.clear();
    drawingGeneration_ = 0;
    if (drawingWindow_ != nullptr) {
      drawingWindow_->setPicture({}, ngl::core::Drawing::defaultWidth,
                                 ngl::core::Drawing::defaultHeight);
    }
    output_->clear();
    errors_->clear();
    page_->editor->setDebugLine(0);
    setExecutionUi(true, false);
    statusLabel_->setText(QStringLiteral("Виконується…"));
    const std::string source = page_->editor->toPlainText().toStdString();
    const std::string entry = entryPath();
    const bool bytecode = page_->bytecode;
    const std::string bytes = page_->bytes;
    armLiveInput(input_->toPlainText().toStdString());
    auto shared = shared_;
    timer_->start();
    worker_ = std::thread([shared, source, entry, bytecode, bytes, this] {
      SharedBuf buffer(shared);
      std::ostream stream(&buffer);
      ngl::core::Engine engine;
      const auto result =
        bytecode
          ? engine.runBytecode(bytes, stream, &stop_, shared->inputStream.get(), &shared->drawing)
          : engine.run(source, stream, &stop_, shared->inputStream.get(), entry, &shared->drawing);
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
    std::vector<ngl::core::Diagnostic> diagnostics;
    ngl::core::RunStatus status = ngl::core::RunStatus::Ok;
    bool done = false;
    bool debugPaused = false;
    ngl::core::DebugSnapshot debugSnapshot;
    {
      std::lock_guard<std::mutex> lock(shared->mutex);
      diagnostics = shared->diagnostics;
      status = shared->status;
      done = shared->done;
      debugPaused = shared->debugPaused;
      debugSnapshot = shared->debugSnapshot;
    }
    publishRunOutput();
    const std::uint64_t generation = shared->drawing.generation();
    if (generation != drawingGeneration_) {
      drawingGeneration_ = generation;
      const auto segments = shared->drawing.segments();
      if (drawingWindow_ == nullptr) {
        drawingWindow_ = new DrawingWindow(this);
      }
      drawingWindow_->setPicture(segments, shared->drawing.width(), shared->drawing.height());
      if (!segments.empty()) {
        drawingWindow_->show();
        drawingWindow_->raise();
      }
    }
    if (debugPaused && runPage_ != nullptr && runPage_->editor != nullptr) {
      showDebugSnapshot(debugSnapshot);
      if (runPage_->bytecode) {
        const int row =
          listingRowForSourceLine(runPage_->editor->toPlainText(), debugSnapshot.line);
        if (row > 0 && runPage_->editor->debugLine() != row) {
          runPage_->editor->setDebugLine(row);
        }
        statusLabel_->setText(QStringLiteral("Пауза на рядку %1").arg(debugSnapshot.line));
      } else if (sameFile(runPage_, debugSnapshot.path)) {
        if (runPage_->editor->debugLine() != debugSnapshot.line) {
          runPage_->editor->setDebugLine(debugSnapshot.line);
        }
        statusLabel_->setText(runPage_->editor->hasBreakpoint(debugSnapshot.line)
                                ? QStringLiteral("Точка зупинки, рядок %1").arg(debugSnapshot.line)
                                : QStringLiteral("Пауза на рядку %1").arg(debugSnapshot.line));
      } else {
        runPage_->editor->setDebugLine(0);
        statusLabel_->setText(
          QStringLiteral("Пауза у %1, рядок %2")
            .arg(QFileInfo(QString::fromStdString(debugSnapshot.path)).fileName())
            .arg(debugSnapshot.line));
      }
    }
    bool inputWaiting = false;
    if (shared->liveInput) {
      std::lock_guard<std::mutex> lock(shared->liveInput->mutex);
      inputWaiting = shared->liveInput->waiting && !shared->liveInput->closed;
    }
    if (!done && !debugPaused && inputWaiting) {
      if (!inputPrompted_) {
        inputPrompted_ = true;
        input_->setPlaceholderText(QStringLiteral("Наступний рядок. Enter надсилає."));
        bottomTabs_->setCurrentIndex(0);
        input_->setFocus();
        statusLabel_->setText(QStringLiteral("Очікує введення"));
      }
    } else if (inputPrompted_) {
      inputPrompted_ = false;
      input_->setPlaceholderText(QStringLiteral("Введення"));
      if (!done && !debugPaused) {
        statusLabel_->setText(debugging_ ? QStringLiteral("Налагодження…")
                                         : QStringLiteral("Виконується…"));
      }
    }
    if (!done) {
      return;
    }
    EditorPage *tab = runPage_ != nullptr ? runPage_ : page_;
    if (tab != nullptr && tab->editor != nullptr) {
      tab->editor->setDebugLine(0);
    }
    timer_->stop();
    setExecutionUi(false, false);
    const bool changed =
      tab != nullptr && tab->checker != nullptr && tab->checker->revision() != runningRevision_;
    if (!changed && tab != nullptr) {
      if (page_ == tab) {
        showDiagnostics(diagnostics);
        for (int index = 0; index < errors_->count(); ++index) {
          QListWidgetItem *item = errors_->item(index);
          const QString target = item->data(Qt::UserRole + 2).toString();
          if (!target.isEmpty() && !sameFile(tab, target.toStdString())) {
            jumpTo(item);
            break;
          }
        }
      } else {
        tab->diagnostics = diagnostics;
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
      if (tab != nullptr && tab->checker != nullptr) {
        tab->checker->schedule();
      }
    }
  }

  void showDebugSnapshot(const ngl::core::DebugSnapshot &snapshot) {
    fillDebugTree(debugValues_, snapshot);
  }

  void showDiagnostics(const std::vector<ngl::core::Diagnostic> &diagnostics) {
    if (page_ == nullptr || page_->editor == nullptr) {
      return;
    }
    page_->diagnostics = diagnostics;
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
      for (const ngl::core::CallFrame &call : diagnostic.calls) {
        QString where = QStringLiteral("виклик з «%1», рядок %2, стовпець %3")
                          .arg(QString::fromStdString(call.name))
                          .arg(call.line)
                          .arg(call.column);
        if (!call.path.empty()) {
          where = QString::fromStdString(call.path) + QStringLiteral(", ") + where;
        }
        auto *callItem = new QListWidgetItem(where);
        callItem->setData(Qt::UserRole, call.line);
        callItem->setData(Qt::UserRole + 1, call.column);
        callItem->setData(Qt::UserRole + 2, QString::fromStdString(call.path));
        errors_->addItem(callItem);
      }
    }
    page_->editor->setDiagnostics(here);
    const int tab = bottomTabs_->indexOf(errors_);
    if (tab >= 0) {
      bottomTabs_->setTabText(tab, errors_->count() == 0
                                     ? QStringLiteral("Помилки")
                                     : QStringLiteral("Помилки (%1)").arg(errors_->count()));
    }
  }

  void showOutline(const std::vector<ngl::core::Symbol> &symbols) {
    if (outline_ == nullptr) {
      return;
    }
    outline_->clear();
    for (const ngl::core::Symbol &symbol : symbols) {
      if (symbol.kind == ngl::core::SymbolKind::Parameter || symbol.name.empty()) {
        continue;
      }
      const QString kind = symbol.kind == ngl::core::SymbolKind::Action ? QStringLiteral("дія")
                           : symbol.kind == ngl::core::SymbolKind::Record
                             ? QStringLiteral("запис")
                             : QStringLiteral("значення");
      QString text = kind + QStringLiteral("  ") + QString::fromStdString(symbol.name);
      if (!symbol.path.empty() && (page_ == nullptr || !sameSourceFile(symbol.path))) {
        text += QStringLiteral(" · ") + QFileInfo(QString::fromStdString(symbol.path)).fileName();
      }
      auto *item = new QListWidgetItem(text);
      item->setData(Qt::UserRole, symbol.declaration.startLine);
      item->setData(Qt::UserRole + 1, symbol.declaration.startColumn);
      item->setData(Qt::UserRole + 2, QString::fromStdString(symbol.path));
      outline_->addItem(item);
    }
  }

  void jumpTo(QListWidgetItem *item) {
    if (item == nullptr) {
      return;
    }
    const QString target = item->data(Qt::UserRole + 2).toString();
    if (!target.isEmpty() && !sameSourceFile(target.toStdString())) {
      if (!openLinkedFile(target)) {
        return;
      }
    }
    const int line = item->data(Qt::UserRole).toInt();
    const int column = item->data(Qt::UserRole + 1).toInt();
    const QTextBlock block = page_->editor->document()->findBlockByNumber(line - 1);
    if (!block.isValid()) {
      return;
    }
    QTextCursor cursor(page_->editor->document());
    cursor.setPosition(page_->editor->sourcePosition(line, column));
    page_->editor->setTextCursor(cursor);
    page_->editor->centerCursor();
    page_->editor->setFocus();
  }

  void showContextHelp() {
    QTextCursor cursor = page_->editor->textCursor();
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

  [[nodiscard]] bool executionBusy() const {
    if (running_) {
      return true;
    }
    if (!worker_.joinable() || !shared_) {
      return false;
    }
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return !shared_->done;
  }

  void joinWorker() {
    if (!worker_.joinable()) {
      return;
    }
    wakeExecution();
    worker_.join();
  }

  QTabWidget *editors_ = nullptr;
  EditorPage *page_ = nullptr;
  EditorPage *runPage_ = nullptr;
  LanguageHelp *help_ = nullptr;
  QPlainTextEdit *output_ = nullptr;
  DrawingWindow *drawingWindow_ = nullptr;
  std::uint64_t drawingGeneration_ = 0;
  QPlainTextEdit *input_ = nullptr;
  QTabWidget *bottomTabs_ = nullptr;
  QListWidget *errors_ = nullptr;
  QListWidget *outline_ = nullptr;
  QTreeWidget *debugValues_ = nullptr;
  FileSidebar *fileSidebar_ = nullptr;
  QListWidget *projectFiles_ = nullptr;
  QLabel *cursorLabel_ = nullptr;
  QLabel *formsLabel_ = nullptr;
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
  std::uint64_t runningRevision_ = 0;
  QString projectDirectory_;
  QString libraryDirectory_;
  bool loading_ = false;
  bool running_ = false;
  bool debugging_ = false;
  bool inputPrompted_ = false;
  bool searchMatchCase_ = false;
  bool searchWholeWord_ = false;
  InputHistory inputHistory_;
  std::vector<InputEcho> echoes_;
  std::string shownOutput_;
  std::atomic<bool> stop_{false};
  std::shared_ptr<SharedRun> shared_;
  std::thread worker_;
};

} // namespace

int main(int argc, char **argv) {
  QApplication application(argc, argv);
  QApplication::setApplicationName(QStringLiteral("Соловей"));
  QApplication::setApplicationVersion(QStringLiteral(NIGHTINGALE_VERSION));
  IdeWindow window;
  window.show();
  return application.exec();
}
