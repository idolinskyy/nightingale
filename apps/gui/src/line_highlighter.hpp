#pragma once

#include <core/lexer.hpp>

#include "editor_settings.hpp"

#include <QColor>
#include <QFont>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

inline constexpr int nonCodeFormatProperty = QTextFormat::UserProperty + 1;

class LineHighlighter : public QSyntaxHighlighter {
public:
  explicit LineHighlighter(QTextDocument *document, const QColor &background = QColor(Qt::white))
      : QSyntaxHighlighter(document) {
    keyword_.setForeground(QColor(29, 78, 216));
    keyword_.setFontWeight(QFont::Bold);
    operator_ = keyword_;
    string_.setForeground(QColor(4, 120, 87));
    string_.setProperty(nonCodeFormatProperty, true);
    comment_.setForeground(QColor(107, 114, 128));
    comment_.setFontItalic(true);
    comment_.setProperty(nonCodeFormatProperty, true);
    number_.setForeground(QColor(194, 65, 12));
    latin_.setForeground(background.lightness() < 128 ? QColor(255, 210, 90) : QColor(136, 88, 0));
  }

  void applySyntaxSettings(const SyntaxHighlightSettings &settings,
                           const QColor &background = QColor()) {
    const QColor paper = background.isValid() ? background : QColor(Qt::white);
    keyword_.setForeground(readableOn(settings.keyword, paper));
    keyword_.setFontWeight(settings.keywordBold ? QFont::Bold : QFont::Normal);
    keyword_.setFontUnderline(settings.keywordUnderline);
    operator_ = keyword_;
    operator_.setFontUnderline(false);
    string_.setForeground(readableOn(settings.string, paper));
    string_.setFontItalic(settings.stringItalic);
    comment_.setForeground(readableOn(settings.comment, paper));
    comment_.setFontItalic(settings.commentItalic);
    number_.setForeground(readableOn(settings.number, paper));
    latin_.setForeground(readableOn(settings.latin, paper));
    rehighlight();
  }

protected:
  void highlightBlock(const QString &text) override {
    const int length = static_cast<int>(text.size());
    int index = 0;
    const int previous = previousBlockState();
    auto context = previous < 0 ? ListContext::Start : static_cast<ListContext>(previous & 0xff);
    bool afterRead = previous >= 0 && (previous & readPendingFlag) != 0;
    if (context == ListContext::Other) {
      context = ListContext::Start;
    }
    const auto noteValue = [&context] {
      if (context == ListContext::AppendStart) {
        context = ListContext::AppendValue;
      } else if (context == ListContext::RemoveStart) {
        context = ListContext::RemoveValue;
      } else if (context == ListContext::AppendSeparator) {
        context = ListContext::AppendValue;
      } else if (context == ListContext::RemoveSeparator) {
        context = ListContext::RemoveValue;
      } else if (context == ListContext::Start) {
        context = ListContext::Other;
      }
    };
    while (index < length) {
      const QChar character = text.at(index);
      if (character == QLatin1Char('/') && index + 1 < length &&
          text.at(index + 1) == QLatin1Char('/')) {
        setFormat(index, length - index, comment_);
        break;
      }
      if (character == QChar(0x00AB) || character == QLatin1Char('"')) {
        afterRead = false;
        noteValue();
        const QChar closing = character == QChar(0x00AB) ? QChar(0x00BB) : QLatin1Char('"');
        int end = index + 1;
        while (end < length && text.at(end) != closing && text.at(end) != QLatin1Char('\n')) {
          if (character == QLatin1Char('"') && text.at(end) == QLatin1Char('\\') &&
              end + 1 < length &&
              (text.at(end + 1) == QLatin1Char('"') || text.at(end + 1) == QLatin1Char('\\') ||
               text.at(end + 1) == QLatin1Char('n'))) {
            end += 2;
            continue;
          }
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
        afterRead = false;
        noteValue();
        const int start = index;
        ++index;
        while (index < length && text.at(index).isDigit()) {
          ++index;
        }
        if (index + 1 < length &&
            (text.at(index) == QLatin1Char('.') || text.at(index) == QLatin1Char(',')) &&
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
        const QString folded = word.toLower();
        const bool listWord =
          folded == QStringLiteral("списку") &&
          (context == ListContext::AppendSeparator || context == ListContext::RemoveSeparator);
        const bool fileWord = afterRead && folded == QStringLiteral("файл");
        afterRead = folded == QStringLiteral("прочитати");
        if (listWord || fileWord || ngl::core::isHighlightWord(word.toStdString())) {
          setFormat(start, index - start, keyword_);
        } else {
          for (int position = start; position < index; ++position) {
            const QChar letter = text.at(position);
            if ((letter >= QLatin1Char('a') && letter <= QLatin1Char('z')) ||
                (letter >= QLatin1Char('A') && letter <= QLatin1Char('Z'))) {
              setFormat(position, 1, latin_);
            }
          }
        }
        if (listWord) {
          context = ListContext::Other;
        } else if (context == ListContext::Start && folded == QStringLiteral("додати")) {
          context = ListContext::AppendStart;
        } else if (context == ListContext::Start && folded == QStringLiteral("прибрати")) {
          context = ListContext::RemoveStart;
        } else if (context == ListContext::AppendValue && folded == QStringLiteral("до")) {
          context = ListContext::AppendSeparator;
        } else if (context == ListContext::RemoveValue && folded == QStringLiteral("з")) {
          context = ListContext::RemoveSeparator;
        } else if (folded == QStringLiteral("тоді") || folded == QStringLiteral("інакше") ||
                   folded == QStringLiteral("дає")) {
          context = ListContext::Start;
        } else {
          noteValue();
        }
        continue;
      }
      if (QStringLiteral("+-*/%<>=!").contains(character)) {
        setFormat(index, 1, operator_);
        afterRead = false;
        noteValue();
        ++index;
        continue;
      }
      if (character == QLatin1Char('.')) {
        afterRead = false;
        context = ListContext::Start;
      } else if (!character.isSpace()) {
        afterRead = false;
        noteValue();
      }
      ++index;
    }
    setCurrentBlockState(static_cast<int>(context) | (afterRead ? readPendingFlag : 0));
  }

private:
  static constexpr int readPendingFlag = 0x100;

  enum class ListContext {
    Start,
    Other,
    AppendStart,
    RemoveStart,
    AppendValue,
    RemoveValue,
    AppendSeparator,
    RemoveSeparator
  };

  QTextCharFormat keyword_;
  QTextCharFormat operator_;
  QTextCharFormat string_;
  QTextCharFormat comment_;
  QTextCharFormat number_;
  QTextCharFormat latin_;
};