#include "../apps/gui/src/editor_settings.hpp"
#include "../apps/gui/src/line_highlighter.hpp"
#include "../apps/gui/src/run_program.hpp"
#include "../apps/gui/src/source_checker.hpp"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QEventLoop>
#include <QFontInfo>
#include <QGuiApplication>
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