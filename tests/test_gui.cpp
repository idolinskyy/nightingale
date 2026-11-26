#include "../apps/gui/src/code_editor.hpp"
#include "../apps/gui/src/editor_settings.hpp"
#include "../apps/gui/src/language_help.hpp"
#include "../apps/gui/src/library_examples.hpp"
#include "../apps/gui/src/line_highlighter.hpp"
#include "../apps/gui/src/recent_files.hpp"
#include "../apps/gui/src/run_program.hpp"
#include "../apps/gui/src/source_checker.hpp"
#include "../apps/gui/src/ui_icons.hpp"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFontInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QPixmap>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QThreadPool>

#include <stdexcept>

namespace {

void requireColorAt(const QTextDocument &document, int position, const QColor &expected) {
  REQUIRE(position >= 0);
  const QTextBlock block = document.findBlock(position);
  REQUIRE(block.isValid());
  position -= block.position();
  const auto ranges = block.layout()->formats();
  for (const auto &range : ranges) {
    if (position >= range.start && position < range.start + range.length) {
      REQUIRE(range.format.foreground().color() == expected);
      return;
    }
  }
  FAIL("No formatting at the requested position");
}

void requireUnformattedAt(const QTextDocument &document, int position) {
  REQUIRE(position >= 0);
  const QTextBlock block = document.findBlock(position);
  REQUIRE(block.isValid());
  position -= block.position();
  for (const auto &range : block.layout()->formats()) {
    REQUIRE_FALSE((position >= range.start && position < range.start + range.length));
  }
}

} // namespace

TEST_CASE("Highlighter follows string escape rules", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "highlighter-test";
  char *argv[] = {applicationName, nullptr};
  QGuiApplication application(argc, argv);
  QTextDocument document;
  LineHighlighter highlighter(&document);
  const QColor stringColor(4, 120, 87);
  const QColor keywordColor(29, 78, 216);

  SECTION("Escaped quotes and odd backslashes stay inside a string") {
    const QString text = QString::fromUtf8(R"src(написати "до \\\"так\" після" і ні.)src");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("так"))), stringColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("після"))), stringColor);
    requireColorAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("ні"))),
                   keywordColor);
  }

  SECTION("An even number of backslashes does not escape the closing quote") {
    const QString text = QString::fromUtf8(R"src(написати "шлях \\" і так.)src");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("шлях"))), stringColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("так"))), keywordColor);
  }

  SECTION("Guillemets treat backslashes literally") {
    const QString text = QString::fromUtf8(R"src(написати «текст \» так.)src");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("текст"))), stringColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("так"))), keywordColor);
  }

  SECTION("An unterminated string remains highlighted to the end") {
    const QString text = QString::fromUtf8(R"src(написати "незакритий \" так)src");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("так"))), stringColor);
  }

  SECTION("Escaped newlines and unknown escapes do not affect the following comment") {
    const QString text = QString::fromUtf8(R"src(написати "до\nнехай \q і" // коментар)src");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("нехай"))), stringColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("коментар"))),
                   QColor(107, 114, 128));
  }
}

TEST_CASE("Code editor underlines source spans using Unicode code point columns", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "editor-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.setPlainText(QStringLiteral("🙂abc\nрядок"));
  const ngl::core::Diagnostic diagnostic{"помилка", 1, 2, {1, 2, 1, 4}};
  editor.setDiagnostics({diagnostic});
  REQUIRE(editor.extraSelections().size() == 1);
  REQUIRE(editor.extraSelections().front().cursor.selectedText() == QStringLiteral("ab"));
  REQUIRE(editor.extraSelections().front().format.underlineStyle() ==
          QTextCharFormat::WaveUnderline);
  REQUIRE(editor.sourcePosition(2, 3) == 8);
  editor.setDiagnostics({});
  REQUIRE(editor.extraSelections().empty());
  REQUIRE(editor.findChild<QWidget *>(QStringLiteral("lineNumberArea")) != nullptr);
  const int initialWidth = editor.lineNumberAreaWidth();
  editor.setPlainText(QStringLiteral("1\n2\n3\n4\n5\n6\n7\n8\n9\n10"));
  REQUIRE(editor.lineNumberAreaWidth() > initialWidth);
}

TEST_CASE("Lucide SVG icons are packaged and render", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "icon-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);

  REQUIRE(QFile::exists(QStringLiteral(":/icons/save.svg")));
  const QIcon icon = lucideIcon("save", QApplication::palette());
  const QPixmap pixmap = icon.pixmap(20, 20);
  REQUIRE_FALSE(pixmap.isNull());
  REQUIRE(pixmap.width() == 20);
  REQUIRE(pixmap.height() == 20);
}

TEST_CASE("Line number gutter draws visible numbers and follows font size", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "gutter-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.resize(480, 240);
  editor.setPlainText(QStringLiteral("один\nдва\nтри\nчотири"));
  editor.show();
  QCoreApplication::processEvents();
  auto *gutter = editor.findChild<QWidget *>(QStringLiteral("lineNumberArea"));
  REQUIRE(gutter != nullptr);
  REQUIRE(gutter->width() == editor.lineNumberAreaWidth());
  editor.toggleBreakpoint(2);
  REQUIRE(editor.breakpoints().contains(2));
  editor.toggleBreakpoint(2);
  REQUIRE_FALSE(editor.breakpoints().contains(2));
  const QImage image = gutter->grab().toImage();
  REQUIRE_FALSE(image.isNull());
  const QColor background = image.pixelColor(0, 0);
  bool hasInk = false;
  for (int row = 0; row < image.height() && !hasInk; ++row) {
    for (int column = 0; column < image.width(); ++column) {
      if (image.pixelColor(column, row) != background) {
        hasInk = true;
        break;
      }
    }
  }
  REQUIRE(hasInk);
  const int width = editor.lineNumberAreaWidth();
  QFont larger = editor.font();
  larger.setPointSize(24);
  editor.setFont(larger);
  QCoreApplication::processEvents();
  REQUIRE(editor.lineNumberAreaWidth() > width);
  REQUIRE(gutter->width() == editor.lineNumberAreaWidth());
}

TEST_CASE("Editor completion uses engine declarations and preserves action parameters", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "completion-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  const std::string source = "нехай глобальне це 1.\n"
                             "дія площа з шириною та висотою дає\n"
                             "  нехай local це ширину.\n"
                             "  повернути local.\n"
                             "кінець.\n"
                             "написати глобальне.\n";
  ngl::core::Engine engine;
  const auto analyzed = engine.check(source);
  REQUIRE(analyzed.status == ngl::core::RunStatus::Ok);
  CodeEditor editor;
  editor.setPlainText(QString::fromStdString(source));
  QTextCursor cursor(editor.document());
  cursor.setPosition(editor.sourcePosition(4, 10));
  editor.setTextCursor(cursor);
  editor.setCompletionData(engine.keywords(), analyzed.symbols);
  auto *model = editor.findChild<QStandardItemModel *>(QStringLiteral("completionModel"));
  REQUIRE(model != nullptr);
  QStringList labels;
  for (int row = 0; row < model->rowCount(); ++row) {
    labels.push_back(model->item(row)->text());
  }
  REQUIRE(labels.contains(QStringLiteral("нехай")));
  REQUIRE(labels.contains(QStringLiteral("площа з шириною та висотою")));
  REQUIRE(labels.contains(QStringLiteral("шириною")));
  REQUIRE(labels.contains(QStringLiteral("local")));
  QStringList sorted = labels;
  sorted.sort();
  REQUIRE(labels == sorted);
  cursor.setPosition(editor.sourcePosition(6, 10));
  editor.setTextCursor(cursor);
  editor.updateCompletionModel();
  labels.clear();
  for (int row = 0; row < model->rowCount(); ++row) {
    labels.push_back(model->item(row)->text());
  }
  REQUIRE(labels.contains(QStringLiteral("глобальне")));
  REQUIRE_FALSE(labels.contains(QStringLiteral("шириною")));
  REQUIRE_FALSE(labels.contains(QStringLiteral("local")));
  editor.insertPlainText(QStringLiteral("x"));
  labels.clear();
  for (int row = 0; row < model->rowCount(); ++row) {
    labels.push_back(model->item(row)->text());
  }
  REQUIRE(labels.contains(QStringLiteral("нехай")));
  REQUIRE(labels.contains(QStringLiteral("глобальне")));
  REQUIRE(labels.contains(QStringLiteral("площа з шириною та висотою")));
  editor.setCompletionData(engine.keywords(), {});
  labels.clear();
  for (int row = 0; row < model->rowCount(); ++row) {
    labels.push_back(model->item(row)->text());
  }
  REQUIRE(labels.contains(QStringLiteral("нехай")));
  REQUIRE_FALSE(labels.contains(QStringLiteral("глобальне")));
  REQUIRE_FALSE(labels.contains(QStringLiteral("площа з шириною та висотою")));
}

TEST_CASE("Text hover data provides rich action record and built-in details", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "completion-details-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);

  ngl::core::Engine engine;
  const QString source = QStringLiteral("дія площа з шириною та висотою дає повернути 0. кінець.\n"
                                        "нехай точка це запис з x 1 та y 2.\n");
  const auto analyzed = engine.check(source.toStdString());
  REQUIRE(analyzed.status == ngl::core::RunStatus::Ok);

  CodeEditor editor;
  editor.setPlainText(source);
  editor.moveCursor(QTextCursor::End);
  editor.setCompletionData(engine.keywords(), analyzed.symbols, source.toStdString());

  auto *model = editor.findChild<QStandardItemModel *>(QStringLiteral("completionModel"));
  auto *completer = editor.findChild<QCompleter *>();
  REQUIRE(model != nullptr);
  REQUIRE(completer != nullptr);
  REQUIRE(completer->popup() != nullptr);

  const QString action = editor.detailedTooltipText(QStringLiteral("площа"));
  const QString record = editor.detailedTooltipText(QStringLiteral("точка"));
  const QString builtin = editor.detailedTooltipText(QStringLiteral("остача"));
  REQUIRE(action.contains(QStringLiteral("Дія")));
  REQUIRE(action.contains(QStringLiteral("Аргументів: 2")));
  REQUIRE(action.contains(QStringLiteral("шириною · висотою")));
  REQUIRE(record.contains(QStringLiteral("Запис")));
  REQUIRE(record.contains(QStringLiteral("x · y")));
  REQUIRE(builtin.contains(QStringLiteral("Вбудована дія")));
  REQUIRE(builtin.contains(QStringLiteral("Аргументів: 2")));

  const QString inflectedSource = QStringLiteral("нехай ціна це 10.\nнаписати ціну.\n");
  const auto inflected = engine.check(inflectedSource.toStdString());
  editor.setPlainText(inflectedSource);
  editor.setCompletionData(engine.keywords(), inflected.symbols, inflectedSource.toStdString());
  const QString inflectedTooltip = editor.detailedTooltipText(QStringLiteral("ціну"), 2, 12);
  REQUIRE(inflectedTooltip.contains(QStringLiteral("ціна")));
  REQUIRE(inflectedTooltip.contains(QStringLiteral("Змінна")));
}

TEST_CASE("Completion popup wheel scrolls editor instead of blocking text", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "completion-wheel-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);

  CodeEditor editor;
  QString lines;
  for (int index = 1; index <= 100; ++index) {
    lines += QStringLiteral("написати %1.\n").arg(index);
  }
  editor.setPlainText(lines);
  editor.setCompletionData({"нехай", "написати"}, {});
  auto *completer = editor.findChild<QCompleter *>();
  REQUIRE(completer != nullptr);
  completer->setCompletionPrefix(QString());
  completer->complete(editor.cursorRect());
  application.processEvents();
  REQUIRE(completer->popup()->isVisible());

  QScrollBar *scrollBar = editor.verticalScrollBar();
  scrollBar->setValue(0);
  QWheelEvent wheel(QPointF(10, 10), QPointF(10, 10), QPoint(), QPoint(0, -120), Qt::NoButton,
                    Qt::NoModifier, Qt::NoScrollPhase, false);
  application.sendEvent(completer->popup(), &wheel);
  application.processEvents();
  REQUIRE(scrollBar->value() > 0);
}

TEST_CASE("Completion inserts action names without replacing the preceding word", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "completion-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.setPlainText(QStringLiteral("написати "));
  QTextCursor cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::End);
  editor.setTextCursor(cursor);
  ngl::core::Symbol action;
  action.kind = ngl::core::SymbolKind::Action;
  action.name = "площа";
  action.parameters = {"шириною", "висотою"};
  editor.setCompletionData({}, {action});
  auto *model = editor.findChild<QStandardItemModel *>(QStringLiteral("completionModel"));
  auto *completer = editor.findChild<QCompleter *>();
  REQUIRE(model != nullptr);
  REQUIRE(completer != nullptr);
  REQUIRE(model->rowCount() == 1);
  REQUIRE(QMetaObject::invokeMethod(completer, "activated", Qt::DirectConnection,
                                    Q_ARG(QModelIndex, model->index(0, 0))));
  REQUIRE(editor.toPlainText() == QStringLiteral("написати площа"));
}

TEST_CASE("Completion follows the typed prefix and stays closed after a plain space", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "completion-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  LineHighlighter highlighter(editor.document());
  editor.setCompletionData({"нехай", "написати"}, {});
  editor.show();
  editor.setFocus();
  editor.setPlainText(QString());
  highlighter.rehighlight();
  QKeyEvent letter(QEvent::KeyPress, 0, Qt::NoModifier, QStringLiteral("н"));
  QApplication::sendEvent(&editor, &letter);
  auto *completer = editor.findChild<QCompleter *>();
  REQUIRE(completer != nullptr);
  REQUIRE(completer->popup()->isVisible());
  REQUIRE(completer->completionPrefix() == QStringLiteral("н"));
  REQUIRE(completer->completionCount() == 2);
  REQUIRE(completer->popup()->width() >= 220);

  QKeyEvent codeSpace(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  QApplication::sendEvent(&editor, &codeSpace);
  REQUIRE_FALSE(completer->popup()->isVisible());

  QKeyEvent forced(QEvent::KeyPress, Qt::Key_Space, Qt::ControlModifier, QString());
  QApplication::sendEvent(&editor, &forced);
  REQUIRE(completer->popup()->isVisible());
  completer->popup()->hide();

  editor.setPlainText(QStringLiteral("написати «слово»."));
  QTextCursor cursor = editor.textCursor();
  cursor.setPosition(static_cast<int>(editor.toPlainText().indexOf(QStringLiteral("»"))));
  editor.setTextCursor(cursor);
  highlighter.rehighlight();
  QApplication::sendEvent(&editor, &letter);
  REQUIRE_FALSE(completer->popup()->isVisible());

  editor.setPlainText(QStringLiteral("// коментар"));
  cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::End);
  editor.setTextCursor(cursor);
  highlighter.rehighlight();
  QApplication::sendEvent(&editor, &letter);
  REQUIRE_FALSE(completer->popup()->isVisible());
}

TEST_CASE("Debug pause highlights the current source line", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "debug-line-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.setPlainText(QStringLiteral("нехай x це 1.\nнаписати x.\n"));
  editor.setDebugLine(2);
  REQUIRE(editor.debugLine() == 2);
  REQUIRE(editor.textCursor().blockNumber() == 1);
  const auto selections = editor.extraSelections();
  REQUIRE_FALSE(selections.isEmpty());
  REQUIRE(selections.back().format.background().color() == QColor(255, 214, 102));
  editor.setDebugLine(0);
  REQUIRE(editor.extraSelections().isEmpty());
}

TEST_CASE("Open dialog lists Nightingale sources with the Cyrillic suffix", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "dialog-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QFileDialog dialog(nullptr, QStringLiteral("Відкрити програму"),
                     QString::fromUtf8(NIGHTINGALE_EXAMPLES_DIR),
                     QString::fromUtf8(kProgramFileFilter));
  dialog.setFileMode(QFileDialog::ExistingFile);
  dialog.setOption(QFileDialog::DontUseNativeDialog, true);
  dialog.show();
  QElapsedTimer timer;
  timer.start();
  int rows = 0;
  while (timer.elapsed() < 1500 && rows < 2) {
    application.processEvents();
    auto *model = dialog.findChild<QFileSystemModel *>();
    if (model != nullptr) {
      rows = model->rowCount(model->index(model->rootPath()));
    }
  }
  REQUIRE(rows >= 2);
}

TEST_CASE("Language help opens a topic for the word under the cursor", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "help-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  LanguageHelp help;
  REQUIRE(help.pageText().contains(QStringLiteral("2 ** 3 ** 2")));
  REQUIRE(help.exampleCount() > 0);
  REQUIRE(help.pageHtml().contains(QStringLiteral("color:#1d4ed8")));
  REQUIRE(help.exampleSource(0).contains(QStringLiteral("якщо")));
  REQUIRE_FALSE(help.exampleSource(0).contains(QStringLiteral("<span")));
  help.copyExample(0);
  REQUIRE(QGuiApplication::clipboard()->text() == help.exampleSource(0));
  REQUIRE(help.pageText().contains(QStringLiteral("Ctrl+Пробіл")));
  help.showTopic(QStringLiteral("нехай"));
  REQUIRE(help.currentTopic() == QStringLiteral("let"));
  help.showTopic(QStringLiteral(">="));
  REQUIRE(help.currentTopic() == QStringLiteral("operators"));
  help.showTopic(QString());
  REQUIRE(help.currentTopic() == QStringLiteral("contents"));
}

TEST_CASE("Editor search moves in both directions and wraps", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "search-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.setPlainText(QStringLiteral("перше слово\nдруге СЛОВО"));
  QTextCursor cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::Start);
  editor.setTextCursor(cursor);
  REQUIRE(editor.findText(QStringLiteral("слово")));
  REQUIRE(editor.textCursor().selectionStart() == 6);
  REQUIRE(editor.findText(QStringLiteral("слово")));
  REQUIRE(editor.textCursor().selectionStart() == 18);
  REQUIRE(editor.findText(QStringLiteral("слово")));
  REQUIRE(editor.textCursor().selectionStart() == 6);
  REQUIRE(editor.findText(QStringLiteral("слово"), true));
  REQUIRE(editor.textCursor().selectionStart() == 18);
  const int position = editor.textCursor().position();
  REQUIRE_FALSE(editor.findText(QStringLiteral("відсутнє")));
  REQUIRE(editor.textCursor().position() == position);
  REQUIRE_FALSE(editor.findText(QString()));
}

TEST_CASE("Applying formatted text is one undoable edit", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "format-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.setPlainText(QStringLiteral("нехай   x це 1."));
  editor.applyFormattedText(QStringLiteral("нехай x це 1."));
  REQUIRE(editor.toPlainText() == QStringLiteral("нехай x це 1."));
  REQUIRE(editor.document()->isUndoAvailable());
  editor.undo();
  REQUIRE(editor.toPlainText() == QStringLiteral("нехай   x це 1."));
}

TEST_CASE("Recent files persist in recency order without duplicates", "[gui]") {
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("settings.ini"));
  {
    QSettings settings(path, QSettings::IniFormat);
    for (int index = 0; index < 12; ++index) {
      rememberRecentFile(settings,
                         directory.filePath(QString::number(index) + QStringLiteral(".слв")));
    }
    rememberRecentFile(settings, directory.filePath(QStringLiteral("5.слв")));
    settings.sync();
    REQUIRE(settings.status() == QSettings::NoError);
  }
  QSettings restored(path, QSettings::IniFormat);
  const QStringList files = loadRecentFiles(restored);
  REQUIRE(files.size() == 10);
  REQUIRE(files.front() == directory.filePath(QStringLiteral("5.слв")));
  REQUIRE(files.count(directory.filePath(QStringLiteral("5.слв"))) == 1);
  REQUIRE_FALSE(files.contains(directory.filePath(QStringLiteral("0.слв"))));
}

TEST_CASE("Highlighter distinguishes builtins and contextual list words", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "highlighter-test";
  char *argv[] = {applicationName, nullptr};
  QGuiApplication application(argc, argv);
  QTextDocument document;
  LineHighlighter highlighter(&document);
  const QColor keywordColor(29, 78, 216);

  SECTION("Builtin actions and list phrases are highlighted") {
    const QString text = QString::fromUtf8("написати довжина імені, прочитати.\n"
                                           "додати 10 до списку ціни.\n"
                                           "прибрати 2 з списку ціни.\n");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("довжина"))),
                   keywordColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("прочитати"))),
                   keywordColor);
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("списку"))),
                   keywordColor);
    requireColorAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("списку"))),
                   keywordColor);
  }

  SECTION("Context survives line breaks and comments") {
    const QString text = QString::fromUtf8("додати 1 до // коментар\n"
                                           "списку дані.\n"
                                           "прибрати 1\nз\nсписку дані.\n");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("списку"))),
                   keywordColor);
    requireColorAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("списку"))),
                   keywordColor);
  }

  SECTION("Ordinary names are not list keywords") {
    const QString text = QString::fromUtf8("нехай списку це 3.\n"
                                           "для кожного номера від 1 до списку\n"
                                           "написати номер.\nкінець.\n"
                                           "нехай результат це прибрати з списку.\n");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("списку"))));
    requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("списку"),
                                                                 text.indexOf(QLatin1Char('\n')))));
    requireUnformattedAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("списку"))));
    requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("номер"))));
  }

  SECTION("File is highlighted only in the read-file construct") {
    const QString text = QString::fromUtf8("нехай файл це «a».\n"
                                           "написати файл.\n"
                                           "написати прочитати // коментар\n"
                                           "ФАЙЛ з «a».\n");
    document.setPlainText(text);
    highlighter.rehighlight();
    requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("файл"))));
    requireUnformattedAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("файл"))));
    requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("ФАЙЛ"))), keywordColor);
  }
}

TEST_CASE("Highlighter distinguishes Latin letters in identifiers", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "highlighter-test";
  char *argv[] = {applicationName, nullptr};
  QGuiApplication application(argc, argv);
  QTextDocument document;
  LineHighlighter highlighter(&document);
  const QString text = QString::fromUtf8("поле x у точці.\nполе y у точці.\n"
                                         "нехай ім'яABC це «x y». // x y\n");
  document.setPlainText(text);
  highlighter.rehighlight();
  const QColor latinColor(136, 88, 0);
  requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("x"))), latinColor);
  requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("y"))), latinColor);
  const int latinStart = static_cast<int>(text.indexOf(QStringLiteral("ABC")));
  for (int offset = 0; offset < 3; ++offset) {
    requireColorAt(document, latinStart + offset, latinColor);
  }
  requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("у точці"))));
  requireUnformattedAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("у точці"))));
  requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("ім'яABC"))));
  requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("поле"))),
                 QColor(29, 78, 216));
  requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("x y»"))),
                 QColor(4, 120, 87));
  requireColorAt(document, static_cast<int>(text.lastIndexOf(QStringLiteral("x y"))),
                 QColor(107, 114, 128));
}

TEST_CASE("Latin highlighting is readable on a dark editor background", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "highlighter-test";
  char *argv[] = {applicationName, nullptr};
  QGuiApplication application(argc, argv);
  QTextDocument document;
  LineHighlighter highlighter(&document, QColor(30, 30, 30));
  const QString text = QString::fromUtf8("поле x у точці.");
  document.setPlainText(text);
  highlighter.rehighlight();
  requireColorAt(document, static_cast<int>(text.indexOf(QStringLiteral("x"))),
                 QColor(255, 210, 90));
  requireUnformattedAt(document, static_cast<int>(text.indexOf(QStringLiteral("у точці"))));
}

TEST_CASE("Editor font settings persist and validate saved values", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "settings-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const QString path = directory.filePath(QStringLiteral("settings.ini"));
  const QFont defaultFont = defaultEditorFont();
  QString selectedFamily = defaultFont.family();
  for (const QString &family : QFontDatabase::families()) {
    if (!QFontDatabase::isFixedPitch(family)) {
      selectedFamily = family;
      break;
    }
  }
  REQUIRE(defaultFont.pointSize() == 12);
  REQUIRE(QFontInfo(defaultFont).fixedPitch());
  {
    QSettings settings(path, QSettings::IniFormat);
    const QFont initial = loadEditorFont(settings);
    REQUIRE(initial.family() == defaultFont.family());
    REQUIRE(initial.pointSize() == 12);
    QFont selected(selectedFamily);
    selected.setPointSize(19);
    REQUIRE(saveEditorFont(settings, selected));
  }
  {
    QSettings settings(path, QSettings::IniFormat);
    const QFont restored = loadEditorFont(settings);
    REQUIRE(restored.family() == selectedFamily);
    REQUIRE(QFontInfo(restored).family() == QFontInfo(QFont(selectedFamily)).family());
    REQUIRE(QFontInfo(restored).fixedPitch() == QFontInfo(QFont(selectedFamily)).fixedPitch());
    REQUIRE(restored.pointSize() == 19);
    settings.setValue(QStringLiteral("editor/fontFamily"), QString());
    settings.setValue(QStringLiteral("editor/fontSize"), 500);
    const QFont invalid = loadEditorFont(settings);
    REQUIRE(invalid.family() == defaultFont.family());
    REQUIRE(invalid.pointSize() == 12);
  }
}

TEST_CASE("Editor font dialog previews selection and supports save or cancel", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "settings-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  const QFont initial = defaultEditorFont();
  EditorSettingsDialog dialog(initial);
  auto *family = dialog.findChild<QFontComboBox *>(QStringLiteral("fontFamily"));
  auto *size = dialog.findChild<QSpinBox *>(QStringLiteral("fontSize"));
  auto *preview = dialog.findChild<QLabel *>(QStringLiteral("fontPreview"));
  auto *buttons = dialog.findChild<QDialogButtonBox *>();
  REQUIRE(family != nullptr);
  REQUIRE(size != nullptr);
  REQUIRE(preview != nullptr);
  REQUIRE(buttons != nullptr);
  auto *tabs = dialog.findChild<QTabWidget *>();
  REQUIRE(tabs != nullptr);
  REQUIRE(tabs->count() == 4);
  auto *indentMode = dialog.findChild<QComboBox *>(QStringLiteral("indentMode"));
  auto *indentSpaces = dialog.findChild<QSpinBox *>(QStringLiteral("indentSpaces"));
  REQUIRE(indentMode != nullptr);
  REQUIRE(indentSpaces != nullptr);
  REQUIRE(indentSpaces->value() == 4);
  REQUIRE_FALSE(dialog.selectedIndent().tabs);
  REQUIRE(dialog.selectedSyntax().keyword.isValid());
  REQUIRE(dialog.selectedTheme().window.isValid());

  SyntaxHighlightSettings darkSyntax;
  darkSyntax.keyword = QColor(100, 180, 255);
  darkSyntax.string = QColor(120, 220, 170);
  darkSyntax.comment = QColor(170, 175, 185);
  WindowThemeSettings darkTheme;
  darkTheme.window = QColor(35, 38, 42);
  darkTheme.base = QColor(30, 32, 36);
  darkTheme.text = QColor(235, 238, 242);
  darkTheme.button = QColor(55, 58, 62);
  darkTheme.highlight = QColor(69, 145, 210);
  darkTheme.highlightText = QColor(255, 255, 255);
  EditorSettingsDialog dark(initial, darkSyntax, darkTheme);
  auto *syntaxPreset = dark.findChild<QComboBox *>(QStringLiteral("syntaxPreset"));
  auto *themePreset = dark.findChild<QComboBox *>(QStringLiteral("themePreset"));
  REQUIRE(syntaxPreset != nullptr);
  REQUIRE(themePreset != nullptr);
  REQUIRE(syntaxPreset->currentIndex() == 1);
  REQUIRE(themePreset->currentIndex() == 1);
  REQUIRE(size->value() == 12);
  REQUIRE(QFontInfo(dialog.selectedFont()).fixedPitch());
  REQUIRE(family->count() > 0);
  family->setCurrentIndex(0);
  const QString chosenFamily = family->currentFont().family();
  REQUIRE_FALSE(chosenFamily.isEmpty());
  size->setValue(18);
  REQUIRE(dialog.selectedFont().family() == chosenFamily);
  REQUIRE(dialog.selectedFont().pointSize() == 18);
  REQUIRE(preview->font().family() == chosenFamily);
  REQUIRE(preview->font().pointSize() == 18);
  buttons->button(QDialogButtonBox::Save)->click();
  REQUIRE(dialog.result() == QDialog::Accepted);

  EditorSettingsDialog cancelled(initial);
  auto *cancelSize = cancelled.findChild<QSpinBox *>(QStringLiteral("fontSize"));
  auto *cancelButtons = cancelled.findChild<QDialogButtonBox *>();
  REQUIRE(cancelSize != nullptr);
  REQUIRE(cancelButtons != nullptr);
  cancelSize->setValue(24);
  cancelButtons->button(QDialogButtonBox::Cancel)->click();
  REQUIRE(cancelled.result() == QDialog::Rejected);
  REQUIRE(initial.pointSize() == 12);
}

TEST_CASE("Background checking uses the latest source without executing it", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "checking-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QPlainTextEdit editor;
  QEventLoop loop;
  ngl::core::RunResult result;
  int calls = 0;
  SourceChecker checker(
    &editor,
    [&](const ngl::core::RunResult &checked) {
      result = checked;
      ++calls;
      loop.quit();
    },
    nullptr, 0);
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  editor.setPlainText(QStringLiteral("написати невідоме."));
  editor.setPlainText(QStringLiteral("написати 1 поділити на 0."));
  loop.exec();
  REQUIRE(calls == 1);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(result.diagnostics.empty());

  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  editor.setPlainText(QStringLiteral("написати невідоме."));
  loop.exec();
  REQUIRE(calls == 2);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.front().line == 1);

  editor.setPlainText(QStringLiteral("написати інше."));
  checker.invalidate();
  QTimer::singleShot(50, &loop, &QEventLoop::quit);
  loop.exec();
  REQUIRE(calls == 2);
}

TEST_CASE("Background checking ignores an older result completed later", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "checking-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QThreadPool *pool = QThreadPool::globalInstance();
  const int previousThreads = pool->maxThreadCount();
  pool->setMaxThreadCount(2);
  QSemaphore started;
  QSemaphore release;
  QSemaphore finished;
  QPlainTextEdit editor;
  QEventLoop loop;
  ngl::core::RunResult result;
  int calls = 0;
  SourceChecker checker(
    &editor,
    [&](const ngl::core::RunResult &checked) {
      result = checked;
      ++calls;
      loop.quit();
    },
    nullptr, 0,
    [&](const std::string &source) {
      if (source == "старий") {
        started.release();
        release.acquire();
      }
      ngl::core::Engine engine;
      const auto checked = engine.check(source == "старий" ? "написати невідоме." : source);
      if (source == "старий") {
        finished.release();
      }
      return checked;
    });
  editor.setPlainText(QStringLiteral("старий"));
  QCoreApplication::processEvents();
  const bool oldStarted = started.tryAcquire(1, 3000);
  if (!oldStarted) {
    release.release();
  }
  REQUIRE(oldStarted);
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  editor.setPlainText(QStringLiteral("написати 1."));
  loop.exec();
  release.release();
  const bool oldFinished = finished.tryAcquire(1, 3000);
  REQUIRE(oldFinished);
  QTimer::singleShot(50, &loop, &QEventLoop::quit);
  loop.exec();
  pool->setMaxThreadCount(previousThreads);
  REQUIRE(calls == 1);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
}

TEST_CASE("Background checking reports worker failures", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "checking-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QPlainTextEdit editor;
  QEventLoop loop;
  ngl::core::RunResult result;
  int calls = 0;
  SourceChecker checker(
    &editor,
    [&](const ngl::core::RunResult &checked) {
      result = checked;
      ++calls;
      loop.quit();
    },
    nullptr, 0,
    [](const std::string &) -> ngl::core::RunResult { throw std::runtime_error("test failure"); });
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  editor.setPlainText(QStringLiteral("написати 1."));
  loop.exec();
  REQUIRE(calls == 1);
  REQUIRE(result.status == ngl::core::RunStatus::Error);
  REQUIRE(result.diagnostics.size() == 1);
  REQUIRE(result.diagnostics.front().message.find("Не вдалося перевірити") != std::string::npos);
}

TEST_CASE("Editor runs use a separate input snapshot", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "input-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  QPlainTextEdit input;
  input.setPlainText(QStringLiteral("Перший\nДругий"));
  const std::string snapshot = input.toPlainText().toStdString();
  input.setPlainText(QStringLiteral("Змінений"));
  std::ostringstream output;
  const std::string source = "написати прочитати.\nнаписати прочитати.\nнаписати прочитати.\n";
  auto result = runEditorProgram(source, snapshot, output, nullptr);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "Перший\nДругий\n\n");
  output.str("");
  output.clear();
  result = runEditorProgram(source, "", output, nullptr);
  REQUIRE(result.status == ngl::core::RunStatus::Ok);
  REQUIRE(output.str() == "\n\n\n");
}

TEST_CASE("Editor indents a new line and a closing word", "[gui]") {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  int argc = 1;
  char applicationName[] = "indent-test";
  char *argv[] = {applicationName, nullptr};
  QApplication application(argc, argv);
  CodeEditor editor;
  editor.show();
  editor.setFocus();
  editor.setIndent(false, 4);
  editor.setPlainText(QStringLiteral("якщо x тоді"));
  QTextCursor cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::End);
  editor.setTextCursor(cursor);
  QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(&editor, &enter);
  REQUIRE(editor.toPlainText() == QStringLiteral("якщо x тоді\n    "));

  editor.setIndent(true, 4);
  editor.setPlainText(QStringLiteral("якщо x тоді"));
  cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::End);
  editor.setTextCursor(cursor);
  QApplication::sendEvent(&editor, &enter);
  REQUIRE(editor.toPlainText() == QStringLiteral("якщо x тоді\n\t"));

  editor.setIndent(false, 4);
  editor.setPlainText(QStringLiteral("якщо x тоді\n    кінец"));
  cursor = editor.textCursor();
  cursor.movePosition(QTextCursor::End);
  editor.setTextCursor(cursor);
  QKeyEvent letter(QEvent::KeyPress, 0, Qt::NoModifier, QStringLiteral("ь"));
  QApplication::sendEvent(&editor, &letter);
  REQUIRE(editor.toPlainText().toStdString() == "якщо x тоді\nкінець");
}