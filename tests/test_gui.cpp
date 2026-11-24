#include "../apps/gui/src/line_highlighter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <QGuiApplication>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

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
}