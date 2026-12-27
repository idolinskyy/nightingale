#pragma once

#include <core/diagnostic.hpp>
#include <core/engine.hpp>
#include <core/lexer.hpp>

#include "editor_settings.hpp"
#include "line_highlighter.hpp"

#include <QAbstractItemView>
#include <QCompleter>
#include <QEvent>
#include <QFontMetrics>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStringList>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QToolTip>

#include <algorithm>
#include <functional>
#include <optional>
#include <set>
#include <vector>

class CodeEditor;

class LineNumberArea : public QWidget {
public:
  explicit LineNumberArea(CodeEditor *editor);
  QSize sizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void leaveEvent(QEvent *event) override;

private:
  CodeEditor *editor_;
};

class CodeEditor : public QPlainTextEdit {
public:
  explicit CodeEditor(QWidget *parent = nullptr) : QPlainTextEdit(parent) {
    lineNumbers_ = new LineNumberArea(this);
    lineNumbers_->setObjectName(QStringLiteral("lineNumberArea"));
    completionModel_ = new QStandardItemModel(this);
    completionModel_->setObjectName(QStringLiteral("completionModel"));
    completer_ = new QCompleter(completionModel_, this);
    completer_->setWidget(this);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setCompletionMode(QCompleter::PopupCompletion);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    completer_->popup()->installEventFilter(this);
    connect(completer_, QOverload<const QModelIndex &>::of(&QCompleter::activated), this,
            [this](const QModelIndex &index) {
              QTextCursor cursor = textCursor();
              const int position = cursor.positionInBlock();
              if (position > 0 && !cursor.block().text().at(position - 1).isSpace()) {
                cursor.select(QTextCursor::WordUnderCursor);
              }
              cursor.insertText(index.data(Qt::UserRole).toString());
              setTextCursor(cursor);
            });
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutterWidth(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int delta) {
      if (delta != 0) {
        lineNumbers_->scroll(0, delta);
      } else {
        lineNumbers_->update(0, rect.y(), lineNumbers_->width(), rect.height());
      }
      if (rect.contains(viewport()->rect())) {
        updateGutterWidth();
      }
    });
    setTabChangesFocus(false);
    updateGutterWidth();
    updateTabStop();
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { applySelections(); });
    connect(this, &QPlainTextEdit::textChanged, this, [this] { applySelections(); });
    connect(document(), &QTextDocument::contentsChange, this,
            [this](int, int, int) { invalidateLexCache(); });
  }

  void setFontZoomHandler(std::function<void(const QFont &)> handler) {
    fontZoomed_ = std::move(handler);
  }

  void zoomFont(int steps) {
    QFont next = font();
    int size = next.pointSize();
    if (size <= 0) {
      size = 12;
    }
    size = steps == 0 ? 12 : std::clamp(size + steps, 6, 72);
    next.setPointSize(size);
    setFont(next);
    if (fontZoomed_) {
      fontZoomed_(next);
    }
  }

  [[nodiscard]] int indentGuideCount(const QString &line) const {
    if (indentSpaces_ <= 0) {
      return 0;
    }
    int spaces = 0;
    for (const QChar character : line) {
      if (character == QLatin1Char(' ')) {
        ++spaces;
      } else if (character == QLatin1Char('\t')) {
        spaces += indentSpaces_;
      } else {
        break;
      }
    }
    return spaces / indentSpaces_;
  }

  struct TextSpan {
    int line = 0;
    int column = 0;
    int endLine = 0;
    int endColumn = 0;
  };

  struct PairedSpan {
    TextSpan here;
    TextSpan match;
  };

  [[nodiscard]] std::optional<PairedSpan> pairedSpanAt(int line, int column) const {
    const ngl::core::LexResult &result = cachedLex();
    struct Piece {
      bool block = false;
      bool open = false;
      ngl::core::Token token;
    };
    std::vector<Piece> pieces;
    for (const ngl::core::Token &token : result.tokens) {
      const bool block =
        token.kind == ngl::core::TokenKind::If || token.kind == ngl::core::TokenKind::While ||
        token.kind == ngl::core::TokenKind::For || token.kind == ngl::core::TokenKind::Action ||
        token.kind == ngl::core::TokenKind::EndBlock;
      const bool paren = token.kind == ngl::core::TokenKind::LeftParen ||
                         token.kind == ngl::core::TokenKind::RightParen;
      if (!block && !paren) {
        continue;
      }
      Piece piece;
      piece.block = block;
      piece.open = token.kind != ngl::core::TokenKind::EndBlock &&
                   token.kind != ngl::core::TokenKind::RightParen;
      piece.token = token;
      pieces.push_back(piece);
    }
    std::vector<int> partner(pieces.size(), -1);
    std::vector<int> blocks;
    std::vector<int> parens;
    for (int index = 0; index < static_cast<int>(pieces.size()); ++index) {
      std::vector<int> &stack = pieces[static_cast<size_t>(index)].block ? blocks : parens;
      if (pieces[static_cast<size_t>(index)].open) {
        stack.push_back(index);
        continue;
      }
      if (stack.empty()) {
        continue;
      }
      const int open = stack.back();
      stack.pop_back();
      partner[static_cast<size_t>(index)] = open;
      partner[static_cast<size_t>(open)] = index;
    }
    int best = -1;
    int rank = -1;
    for (int index = 0; index < static_cast<int>(pieces.size()); ++index) {
      const ngl::core::Token &token = pieces[static_cast<size_t>(index)].token;
      const bool inside =
        (line > token.line || (line == token.line && column > token.column)) &&
        (line < token.endLine || (line == token.endLine && column < token.endColumn));
      const bool after = line == token.endLine && column == token.endColumn;
      const bool before = line == token.line && column == token.column;
      const int next = inside ? 2 : after ? 1 : before ? 0 : -1;
      if (next > rank) {
        rank = next;
        best = index;
      }
    }
    if (best < 0 || partner[static_cast<size_t>(best)] < 0) {
      return std::nullopt;
    }
    const ngl::core::Token &here = pieces[static_cast<size_t>(best)].token;
    const ngl::core::Token &match =
      pieces[static_cast<size_t>(partner[static_cast<size_t>(best)])].token;
    return PairedSpan{TextSpan{here.line, here.column, here.endLine, here.endColumn},
                      TextSpan{match.line, match.column, match.endLine, match.endColumn}};
  }

  void setIndent(bool tabs, int spaces) {
    indentTabs_ = tabs;
    indentSpaces_ = std::clamp(spaces, 1, 16);
    updateTabStop();
  }

  [[nodiscard]] ngl::core::IndentStyle indentStyle() const {
    ngl::core::IndentStyle style;
    style.tabs = indentTabs_;
    style.spaces = indentSpaces_;
    return style;
  }

  [[nodiscard]] int breakpointLaneWidth() const { return std::max(18, fontMetrics().height()); }

  [[nodiscard]] int lineNumberAreaWidth() const {
    int digits = 1;
    for (int lines = std::max(1, blockCount()); lines >= 10; lines /= 10) {
      ++digits;
    }
    return breakpointLaneWidth() + 6 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
  }

  [[nodiscard]] int lineAtViewportY(int y) const {
    const QTextCursor cursor = cursorForPosition(QPoint(0, y));
    if (cursor.isNull() || !cursor.block().isValid()) {
      return 0;
    }
    return cursor.blockNumber() + 1;
  }

  void toggleBreakpointAt(int y) { toggleBreakpoint(lineAtViewportY(y)); }

  void setGutterHoverLine(int line) {
    if (gutterHoverLine_ == line) {
      return;
    }
    gutterHoverLine_ = line;
    lineNumbers_->update();
  }

  [[nodiscard]] int sourcePosition(int line, int column) const {
    const QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid()) {
      return document()->characterCount() - 1;
    }
    const QString text = block.text();
    int offset = 0;
    for (int codepoint = 1; codepoint < column && offset < text.size(); ++codepoint) {
      if (text.at(offset).isHighSurrogate() && offset + 1 < text.size() &&
          text.at(offset + 1).isLowSurrogate()) {
        ++offset;
      }
      ++offset;
    }
    return block.position() + offset;
  }

  void setDiagnostics(const std::vector<ngl::core::Diagnostic> &diagnostics) {
    diagnostics_ = diagnostics;
    applySelections();
  }

  void setHoverLines(const QStringList &lines) { hoverLines_ = lines; }

  void setDebugLine(int line) {
    debugLine_ = line;
    applySelections();
    if (line <= 0) {
      return;
    }
    QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid()) {
      return;
    }
    QTextCursor cursor(block);
    setTextCursor(cursor);
    centerCursor();
  }

  [[nodiscard]] int debugLine() const { return debugLine_; }

  void applySelections() {
    if (applyingSelections_) {
      return;
    }
    applyingSelections_ = true;
    QList<QTextEdit::ExtraSelection> selections;
    const QColor paper = palette().color(QPalette::Base);
    const int currentLine = textCursor().blockNumber() + 1;
    if (currentLine > 0 && currentLine != debugLine_) {
      QTextBlock block = document()->findBlockByNumber(currentLine - 1);
      if (block.isValid()) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(block);
        selection.cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        selection.format.setBackground(currentLineBand(paper));
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.push_back(selection);
      }
    }
    for (const auto &diagnostic : diagnostics_) {
      const auto &span = diagnostic.span;
      int start = sourcePosition(span.startLine, span.startColumn);
      int end = sourcePosition(span.endLine, span.endColumn);
      if (end < start) {
        continue;
      }
      if (end == start) {
        const int documentEnd = document()->characterCount() - 1;
        if (start < documentEnd) {
          ++end;
        } else if (start > 0) {
          --start;
        } else {
          continue;
        }
      }
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(document());
      selection.cursor.setPosition(start);
      selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
      selection.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
      selection.format.setUnderlineColor(
        readableOn(QColor(176, 32, 32), palette().color(QPalette::Base)));
      selections.push_back(selection);
    }
    if (debugLine_ > 0) {
      QTextBlock block = document()->findBlockByNumber(debugLine_ - 1);
      if (block.isValid()) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(block);
        selection.cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        selection.format.setBackground(debugBand(paper));
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.push_back(selection);
      }
    }
    const int column =
      static_cast<int>(
        textCursor().block().text().left(textCursor().positionInBlock()).toUcs4().size()) +
      1;
    if (const std::optional<PairedSpan> pair = pairedSpanAt(currentLine, column)) {
      const QColor band = matchBand(paper);
      for (const TextSpan &span : {pair->here, pair->match}) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(document());
        selection.cursor.setPosition(sourcePosition(span.line, span.column));
        selection.cursor.setPosition(sourcePosition(span.endLine, span.endColumn),
                                     QTextCursor::KeepAnchor);
        selection.format.setBackground(band);
        selections.push_back(selection);
      }
    }
    setExtraSelections(selections);
    applyingSelections_ = false;
  }

  [[nodiscard]] QString detailedTooltipText(const QString &word, int line = 0,
                                            int column = 0) const {
    if (word.isEmpty()) {
      return {};
    }

    static const QHash<QString, std::pair<QString, QString>> builtins = {
      {QStringLiteral("довжина"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кількість елементів у тексті, списку, записі чи словнику. Аргументів: 1.")}},
      {QStringLiteral("прочитати"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Зчитати рядок із введення. Аргументів немає.")}},
      {QStringLiteral("прочитати файл"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Зчитати текст із шляху в теці програми, до 16 МіБ. Аргументів: 1.")}},
      {QStringLiteral("кількість"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кількість елементів списку, літер тексту, полів запису або ключів словника. Аргументів: 1.")}},
      {QStringLiteral("словник"),
       {QStringLiteral("Словник"),
        QStringLiteral("Пари ключ–значення. Порожній словник пишуть без «з».")}},
      {QStringLiteral("значення"),
       {QStringLiteral("Словник"),
        QStringLiteral("Читає або записує значення за ключем: значення KEY у MAP.")}},
      {QStringLiteral("ключі"),
       {QStringLiteral("Словник"), QStringLiteral("Список ключів словника в порядку появи.")}},
      {QStringLiteral("ключ"),
       {QStringLiteral("Словник"),
        QStringLiteral("Разом із «містить» перевіряє ключ словника.")}},
      {QStringLiteral("текст"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Перетворити значення на текст. Аргументів: 1.")}},
      {QStringLiteral("число"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Перетворити значення на число. Аргументів: 1.")}},
      {QStringLiteral("округлити"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral(
          "Округлити число. Другий аргумент — кількість знаків. Аргументів: 1 або 2.")}},
      {QStringLiteral("остача"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу ділене, потім дільник. Аргументів: 2.")}},
      {QStringLiteral("модуль"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Абсолютне значення числа. Аргументів: 1.")}},
      {QStringLiteral("квадратний-корінь"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Квадратний корінь невід'ємного числа. Аргументів: 1.")}},
      {QStringLiteral("мінімум"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Два рівноправні числа, відповідь — менше. Аргументів: 2.")}},
      {QStringLiteral("максимум"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Два рівноправні числа, відповідь — більше. Аргументів: 2.")}},
      {QStringLiteral("донизу"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Ціле не більше за число. Аргументів: 1.")}},
      {QStringLiteral("догори"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Ціле не менше за число. Аргументів: 1.")}},
      {QStringLiteral("пі"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Число пі. Аргументів: 0.")}},
      {QStringLiteral("е"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Число e. Аргументів немає.")}},
      {QStringLiteral("синус"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Синус кута в градусах. Аргументів: 1.")}},
      {QStringLiteral("косинус"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Косинус кута в градусах. Аргументів: 1.")}},
      {QStringLiteral("тангенс"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Тангенс кута в градусах. Аргументів: 1.")}},
      {QStringLiteral("котангенс"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Котангенс кута в градусах. Аргументів: 1.")}},
      {QStringLiteral("арксинус"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кут у градусах за синусом. Аргументів: 1.")}},
      {QStringLiteral("арккосинус"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кут у градусах за косинусом. Аргументів: 1.")}},
      {QStringLiteral("арктангенс"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кут у градусах за тангенсом. Аргументів: 1.")}},
      {QStringLiteral("арккотангенс"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Кут у градусах за котангенсом. Аргументів: 1.")}},
      {QStringLiteral("радіани"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Градуси на радіани. Аргументів: 1.")}},
      {QStringLiteral("градуси"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Радіани на градуси. Аргументів: 1.")}},
      {QStringLiteral("експонента"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("e у степені. Аргументів: 1.")}},
      {QStringLiteral("натуральний-логарифм"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Натуральний логарифм. Аргументів: 1.")}},
      {QStringLiteral("десятковий-логарифм"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Десятковий логарифм. Аргументів: 1.")}},
      {QStringLiteral("логарифм"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу число, потім основа. Аргументів: 2.")}},
      {QStringLiteral("корінь"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу число, потім степінь. Аргументів: 2.")}},
      {QStringLiteral("нсд"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Два рівноправні цілі. Аргументів: 2.")}},
      {QStringLiteral("нск"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Точне НСК двох рівноправних цілих. Аргументів: 2.")}},
      {QStringLiteral("факторіал"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Точний факторіал цілого від 0. Аргументів: 1.")}},
      {QStringLiteral("перестановки"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Точна кількість перестановок цілого від 0. Аргументів: 1.")}},
      {QStringLiteral("комбінації"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу скільки є, потім скільки вибрати. Аргументів: 2.")}},
      {QStringLiteral("розміщення"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу скільки є, потім скільки взяти з порядком. Аргументів: 2.")}},
      {QStringLiteral("знак"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("−1, 0 або 1. Аргументів: 1.")}},
      {QStringLiteral("гіпотенуза"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Два рівноправні катети. Аргументів: 2.")}},
      {QStringLiteral("середнє"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Середнє арифметичне списку чисел. Аргументів: 1.")}},
      {QStringLiteral("відсоток"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу число, потім відсотки від нього. Аргументів: 2.")}},
      {QStringLiteral("сіяти"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Початок випадкових чисел цього запуску. Аргументів: 1.")}},
      {QStringLiteral("випадкове"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Без аргументів від 0 до 1. З двома: спершу нижня межа, потім верхня.")}},
      {QStringLiteral("відібрати"),
       {QStringLiteral("Список"),
        QStringLiteral("Новий список з елементів, для яких дія дала так.")}},
      {QStringLiteral("впорядкувати"),
       {QStringLiteral("Список"),
        QStringLiteral("Новий список. Дія порівнює два значення і зберігає порядок рівних.")}},
      {QStringLiteral("перетворити"),
       {QStringLiteral("Список"), QStringLiteral("Новий список зі значень, які повернула дія.")}},
      {QStringLiteral("себе"),
       {QStringLiteral("Запис"), QStringLiteral("Сам запис у дії шаблону. Те саме, що собі.")}},
      {QStringLiteral("записати"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу шлях у теці програми, потім текст у кінець файлу, до 16 МіБ. Аргументів: 2.")}},
      {QStringLiteral("зараз"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Поточні дата й час. Аргументів немає.")}},
      {QStringLiteral("підрядок"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Текст, потім початок і кінець включно. Аргументів: 3.")}},
      {QStringLiteral("замінити"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Текст, що шукати, на що замінити. Аргументів: 3.")}},
      {QStringLiteral("розділити"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу текст, потім роздільник. Аргументів: 2.")}},
      {QStringLiteral("великими"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Текст великими літерами. Аргументів: 1.")}},
      {QStringLiteral("малими"),
       {QStringLiteral("Вбудована дія"), QStringLiteral("Текст малими літерами. Аргументів: 1.")}},
      {QStringLiteral("починається"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу текст, потім шуканий початок. Аргументів: 2.")}},
      {QStringLiteral("закінчується"),
       {QStringLiteral("Вбудована дія"),
        QStringLiteral("Спершу текст, потім шукане закінчення. Аргументів: 2.")}},
      {QStringLiteral("уперед"),
       {QStringLiteral("Перо"), QStringLiteral("Провести перо вперед на вказану відстань.")}},
      {QStringLiteral("назад"),
       {QStringLiteral("Перо"), QStringLiteral("Провести перо назад на вказану відстань.")}},
      {QStringLiteral("праворуч"),
       {QStringLiteral("Перо"), QStringLiteral("Повернути перо праворуч на градуси.")}},
      {QStringLiteral("ліворуч"),
       {QStringLiteral("Перо"), QStringLiteral("Повернути перо ліворуч на градуси.")}},
      {QStringLiteral("додому"),
       {QStringLiteral("Перо"), QStringLiteral("Повернути перо в центр, напрямок угору.")}},
      {QStringLiteral("товщина"),
       {QStringLiteral("Перо"), QStringLiteral("Додатна товщина лінії пера.")}},
      {QStringLiteral("полотно"),
       {QStringLiteral("Перо"),
        QStringLiteral("Спершу ширина, потім висота. Один раз на верхньому рівні.")}},
    };

    if (!tooltipSource_.isEmpty() && line > 0 && column > 0) {
      ngl::core::Engine engine;
      if (const auto resolved = engine.declaration(tooltipSource_.toStdString(), line, column)) {
        QString kind;
        QString details;
        if (resolved->kind == ngl::core::SymbolKind::Action) {
          kind = QStringLiteral("Дія");
          QStringList parameters;
          for (const std::string &parameter : resolved->parameters) {
            parameters.push_back(QString::fromStdString(parameter).toHtmlEscaped());
          }
          details = parameters.isEmpty()
                      ? QStringLiteral("Аргументів немає")
                      : QStringLiteral("Аргументів: %1<br>Параметри: ").arg(parameters.size()) +
                          QStringLiteral("<code>") +
                          parameters.join(QStringLiteral("</code>, <code>")) +
                          QStringLiteral("</code>");
        } else if (resolved->kind == ngl::core::SymbolKind::Parameter) {
          kind = QStringLiteral("Параметр дії");
          details = QStringLiteral("Видимий у рядках %1–%2")
                      .arg(resolved->scope.startLine)
                      .arg(resolved->scope.endLine);
        } else if (resolved->kind == ngl::core::SymbolKind::Record) {
          kind = QStringLiteral("Запис");
          QStringList members;
          for (const std::string &member : resolved->members) {
            members.push_back(QString::fromStdString(member).toHtmlEscaped());
          }
          details = members.isEmpty() ? QStringLiteral("Поля не оголошені")
                                      : QStringLiteral("Поля: <code>") +
                                          members.join(QStringLiteral("</code>, <code>")) +
                                          QStringLiteral("</code>");
        } else {
          kind = resolved->local ? QStringLiteral("Локальна змінна") : QStringLiteral("Змінна");
          details = resolved->local ? QStringLiteral("Значення доступне всередині дії")
                                    : QStringLiteral("Глобальне значення програми");
        }
        const QString name = QString::fromStdString(resolved->name).toHtmlEscaped();
        const QString declaration = QStringLiteral("рядок %1, стовпець %2")
                                      .arg(resolved->declaration.startLine)
                                      .arg(resolved->declaration.startColumn);
        const QColor note =
          mutedOn(palette().color(QPalette::ToolTipBase), palette().color(QPalette::ToolTipText));
        return QStringLiteral(
                 "<div style='padding:6px'><table cellspacing='0' "
                 "cellpadding='3'><tr><td><b>%1</b></td><td>&nbsp;&nbsp;<b>%2</b></td></tr><tr><td "
                 "colspan='2' style='padding-top:4px'>%3</td></tr><tr><td colspan='2'><small "
                 "style='color:%5'>Оголошення: %4</small></td></tr></table></div>")
          .arg(name, kind.toHtmlEscaped(), details, declaration, note.name());
      }
    }

    for (const auto &symbol : symbols_) {
      const QString name = QString::fromStdString(symbol.name);
      if (name.compare(word, Qt::CaseInsensitive) != 0) {
        continue;
      }
      QString kind;
      QString details;
      if (symbol.kind == ngl::core::SymbolKind::Action) {
        kind = QStringLiteral("Дія");
        QStringList parameters;
        for (const std::string &parameter : symbol.parameters) {
          parameters.push_back(QString::fromStdString(parameter));
        }
        if (parameters.isEmpty()) {
          details = QStringLiteral("Аргументів немає.");
        } else {
          details = QStringLiteral("Аргументів: %1. Перелік: ").arg(parameters.size()) +
                    parameters.join(QStringLiteral(" · ")) + QStringLiteral(".");
        }
      } else if (symbol.kind == ngl::core::SymbolKind::Parameter) {
        kind = QStringLiteral("Параметр дії");
        details = QStringLiteral("Область: рядки %1–%2.")
                    .arg(symbol.scope.startLine)
                    .arg(symbol.scope.endLine);
      } else if (symbol.kind == ngl::core::SymbolKind::Record) {
        kind = QStringLiteral("Запис");
        QStringList members;
        for (const std::string &member : symbol.members) {
          members.push_back(QString::fromStdString(member));
        }
        details = members.isEmpty() ? QStringLiteral("Поля не оголошені.")
                                    : QStringLiteral("Поля: ") +
                                        members.join(QStringLiteral(" · ")) + QStringLiteral(".");
      } else {
        kind = QStringLiteral("Змінна");
        details = symbol.local ? QStringLiteral("Локальна змінна дії.")
                               : QStringLiteral("Глобальна змінна.");
      }
      const QString declaration = QStringLiteral("Оголошення: рядок %1, стовпець %2.")
                                    .arg(symbol.declaration.startLine)
                                    .arg(symbol.declaration.startColumn);
      return QStringLiteral("<b>%1</b> — %2<br>%3<br>%4")
        .arg(name.toHtmlEscaped(), kind.toHtmlEscaped(), details.toHtmlEscaped(), declaration);
    }

    const auto found = builtins.find(word);
    if (found != builtins.end()) {
      return QStringLiteral("<b>%1</b> — %2<br>%3")
        .arg(word.toHtmlEscaped(), found.value().first.toHtmlEscaped(),
             found.value().second.toHtmlEscaped());
    }
    if (std::find(keywords_.begin(), keywords_.end(), word.toStdString()) != keywords_.end()) {
      return QStringLiteral("<b>%1</b> — Ключове слово мови.").arg(word.toHtmlEscaped());
    }
    return {};
  }

  void setCompletionData(const std::vector<std::string> &keywords,
                         const std::vector<ngl::core::Symbol> &symbols,
                         std::string_view source = {}) {
    const bool visible = completer_->popup()->isVisible();
    const QString prefix = completer_->completionPrefix();
    keywords_ = keywords;
    symbols_ = symbols;
    tooltipSource_ = source.empty()
                       ? QString()
                       : QString::fromUtf8(source.data(), static_cast<qsizetype>(source.size()));
    updateCompletionModel();
    if (visible) {
      completer_->setCompletionPrefix(prefix);
      if (completer_->completionCount() > 0) {
        showCompletion();
      }
    }
  }

  void updateCompletionModel() {
    completionModel_->clear();
    const QTextCursor cursor = textCursor();
    const int line = cursor.blockNumber() + 1;
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    const auto add = [this](const QString &label, const QString &insertion, const QString &detail,
                            const QString &kind) {
      auto *item = new QStandardItem(label);
      item->setData(insertion, Qt::UserRole);
      item->setData(detail, Qt::UserRole + 1);
      item->setData(kind, Qt::UserRole + 2);
      item->setData(detail, Qt::ToolTipRole);
      completionModel_->appendRow(item);
    };
    for (const std::string &word : keywords_) {
      const QString name = QString::fromStdString(word);
      static const QHash<QString, std::pair<QString, QString>> builtins = {
        {QStringLiteral("довжина"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кількість елементів у тексті, списку, записі чи словнику · 1 аргумент")}},
        {QStringLiteral("прочитати"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Зчитати рядок із введення · без аргументів")}},
        {QStringLiteral("прочитати файл"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Зчитати текст із шляху в теці програми, до 16 МіБ · 1 аргумент")}},
        {QStringLiteral("кількість"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кількість елементів списку, літер, полів або ключів · 1 аргумент")}},
        {QStringLiteral("словник"),
         {QStringLiteral("Словник"), QStringLiteral("Пари ключ–значення")}},
        {QStringLiteral("значення"),
         {QStringLiteral("Словник"), QStringLiteral("Значення за ключем у словнику")}},
        {QStringLiteral("ключі"),
         {QStringLiteral("Словник"), QStringLiteral("Список ключів словника")}},
        {QStringLiteral("ключ"),
         {QStringLiteral("Словник"), QStringLiteral("Перевірка ключа разом із «містить»")}},
        {QStringLiteral("текст"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Перетворити значення на текст · 1 аргумент")}},
        {QStringLiteral("число"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Перетворити значення на число · 1 аргумент")}},
        {QStringLiteral("округлити"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Округлити число · 1 або 2 аргументи")}},
        {QStringLiteral("остача"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу ділене, потім дільник · 2 аргументи")}},
        {QStringLiteral("модуль"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Абсолютне значення числа · 1 аргумент")}},
        {QStringLiteral("квадратний-корінь"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Квадратний корінь невід'ємного числа · 1 аргумент")}},
        {QStringLiteral("мінімум"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Два рівноправні числа, відповідь — менше · 2 аргументи")}},
        {QStringLiteral("максимум"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Два рівноправні числа, відповідь — більше · 2 аргументи")}},
        {QStringLiteral("донизу"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Ціле не більше за число · 1 аргумент")}},
        {QStringLiteral("догори"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Ціле не менше за число · 1 аргумент")}},
        {QStringLiteral("пі"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Число пі · без аргументів")}},
        {QStringLiteral("е"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Число e · без аргументів")}},
        {QStringLiteral("синус"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Синус кута в градусах · 1 аргумент")}},
        {QStringLiteral("косинус"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Косинус кута в градусах · 1 аргумент")}},
        {QStringLiteral("тангенс"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Тангенс кута в градусах · 1 аргумент")}},
        {QStringLiteral("котангенс"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Котангенс кута в градусах · 1 аргумент")}},
        {QStringLiteral("арксинус"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кут у градусах за синусом · 1 аргумент")}},
        {QStringLiteral("арккосинус"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кут у градусах за косинусом · 1 аргумент")}},
        {QStringLiteral("арктангенс"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кут у градусах за тангенсом · 1 аргумент")}},
        {QStringLiteral("арккотангенс"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Кут у градусах за котангенсом · 1 аргумент")}},
        {QStringLiteral("радіани"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Градуси на радіани · 1 аргумент")}},
        {QStringLiteral("градуси"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Радіани на градуси · 1 аргумент")}},
        {QStringLiteral("експонента"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("e у степені · 1 аргумент")}},
        {QStringLiteral("натуральний-логарифм"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Натуральний логарифм · 1 аргумент")}},
        {QStringLiteral("десятковий-логарифм"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Десятковий логарифм · 1 аргумент")}},
        {QStringLiteral("логарифм"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу число, потім основа · 2 аргументи")}},
        {QStringLiteral("корінь"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу число, потім степінь · 2 аргументи")}},
        {QStringLiteral("нсд"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Два рівноправні цілі · 2 аргументи")}},
        {QStringLiteral("нск"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Точне НСК двох рівноправних цілих · 2 аргументи")}},
        {QStringLiteral("факторіал"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Точний факторіал цілого від 0 · 1 аргумент")}},
        {QStringLiteral("перестановки"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Точна кількість перестановок цілого від 0 · 1 аргумент")}},
        {QStringLiteral("комбінації"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу скільки є, потім скільки вибрати · 2 аргументи")}},
        {QStringLiteral("розміщення"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу скільки є, потім скільки взяти з порядком · 2 аргументи")}},
        {QStringLiteral("знак"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("−1, 0 або 1 · 1 аргумент")}},
        {QStringLiteral("гіпотенуза"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Два рівноправні катети · 2 аргументи")}},
        {QStringLiteral("середнє"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Середнє арифметичне списку чисел · 1 аргумент")}},
        {QStringLiteral("відсоток"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу число, потім відсотки від нього · 2 аргументи")}},
        {QStringLiteral("сіяти"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Початок випадкових чисел цього запуску · 1 аргумент")}},
        {QStringLiteral("випадкове"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Без аргументів від 0 до 1. З двома: спершу нижня межа, потім верхня")}},
        {QStringLiteral("відібрати"),
         {QStringLiteral("Список"),
          QStringLiteral("Новий список елементів, для яких дія дала так")}},
        {QStringLiteral("впорядкувати"),
         {QStringLiteral("Список"),
          QStringLiteral("Новий стабільний порядок за дією з двох значень")}},
        {QStringLiteral("перетворити"),
         {QStringLiteral("Список"), QStringLiteral("Новий список зі значень дії")}},
        {QStringLiteral("себе"),
         {QStringLiteral("Запис"), QStringLiteral("Сам запис у дії шаблону")}},
        {QStringLiteral("записати"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу шлях у теці програми, потім текст у кінець файлу, до 16 МіБ · 2 аргументи")}},
        {QStringLiteral("зараз"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Поточні дата й час · без аргументів")}},
        {QStringLiteral("підрядок"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Текст, потім початок і кінець включно · 3 аргументи")}},
        {QStringLiteral("замінити"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Текст, що шукати, на що замінити · 3 аргументи")}},
        {QStringLiteral("розділити"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу текст, потім роздільник · 2 аргументи")}},
        {QStringLiteral("великими"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Текст великими літерами · 1 аргумент")}},
        {QStringLiteral("малими"),
         {QStringLiteral("Вбудована дія"), QStringLiteral("Текст малими літерами · 1 аргумент")}},
        {QStringLiteral("починається"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу текст, потім шуканий початок · 2 аргументи")}},
        {QStringLiteral("закінчується"),
         {QStringLiteral("Вбудована дія"),
          QStringLiteral("Спершу текст, потім шукане закінчення · 2 аргументи")}},
        {QStringLiteral("уперед"),
         {QStringLiteral("Перо"), QStringLiteral("Провести перо вперед")}},
        {QStringLiteral("назад"), {QStringLiteral("Перо"), QStringLiteral("Провести перо назад")}},
        {QStringLiteral("праворуч"),
         {QStringLiteral("Перо"), QStringLiteral("Повернути перо праворуч")}},
        {QStringLiteral("ліворуч"),
         {QStringLiteral("Перо"), QStringLiteral("Повернути перо ліворуч")}},
        {QStringLiteral("додому"),
         {QStringLiteral("Перо"), QStringLiteral("Перо в центр, напрямок угору")}},
        {QStringLiteral("товщина"),
         {QStringLiteral("Перо"), QStringLiteral("Додатна товщина лінії пера")}},
        {QStringLiteral("полотно"),
         {QStringLiteral("Перо"), QStringLiteral("Спершу ширина, потім висота")}},
      };
      const auto found = builtins.find(name);
      if (found == builtins.end()) {
        add(name, name, QStringLiteral("Ключове слово мови"), QStringLiteral("Ключове слово"));
      } else {
        add(name, name, found.value().second, found.value().first);
      }
    }
    for (const auto &symbol : symbols_) {
      if (symbol.local && (line < symbol.scope.startLine || line > symbol.scope.endLine ||
                           (line == symbol.scope.startLine && column < symbol.scope.startColumn) ||
                           (line == symbol.scope.endLine && column > symbol.scope.endColumn))) {
        continue;
      }
      if (symbol.kind != ngl::core::SymbolKind::Action &&
          (line < symbol.declaration.startLine ||
           (line == symbol.declaration.startLine && column < symbol.declaration.startColumn))) {
        continue;
      }
      const QString name = QString::fromStdString(symbol.name);
      QString label = name;
      QString detail;
      QString kind;
      if (symbol.kind == ngl::core::SymbolKind::Action) {
        QStringList parameters;
        for (const std::string &parameter : symbol.parameters) {
          parameters.push_back(QString::fromStdString(parameter));
        }
        if (!parameters.isEmpty()) {
          label += QStringLiteral(" з ") + parameters.join(QStringLiteral(" та "));
          detail = QStringLiteral("Аргументи: ") + parameters.join(QStringLiteral(" · "));
        } else {
          detail = QStringLiteral("Дія без аргументів");
        }
        kind = QStringLiteral("Дія");
      } else if (symbol.kind == ngl::core::SymbolKind::Parameter) {
        detail = QStringLiteral("Параметр дії · область: рядок ") +
                 QString::number(symbol.scope.startLine) + QStringLiteral("–") +
                 QString::number(symbol.scope.endLine);
        kind = QStringLiteral("Параметр");
      } else if (symbol.kind == ngl::core::SymbolKind::Record) {
        QStringList members;
        for (const std::string &member : symbol.members) {
          members.push_back(QString::fromStdString(member));
        }
        detail = members.isEmpty()
                   ? QStringLiteral("Запис · поля не оголошені")
                   : QStringLiteral("Запис · поля: ") + members.join(QStringLiteral(" · "));
        kind = QStringLiteral("Запис");
      } else {
        detail = QStringLiteral("Змінна · оголошена на рядку ") +
                 QString::number(symbol.declaration.startLine);
        kind = QStringLiteral("Змінна");
      }
      if (!detail.isEmpty()) {
        detail +=
          QStringLiteral(" · рядок оголошення ") + QString::number(symbol.declaration.startLine);
      }
      add(label, name, detail, kind);
    }
    completionModel_->sort(0, Qt::AscendingOrder);
  }

  static QTextDocument::FindFlags textSearchFlags(bool backward = false, bool matchCase = false,
                                                  bool wholeWord = false) {
    QTextDocument::FindFlags flags;
    if (backward) {
      flags |= QTextDocument::FindBackward;
    }
    if (matchCase) {
      flags |= QTextDocument::FindCaseSensitively;
    }
    if (wholeWord) {
      flags |= QTextDocument::FindWholeWords;
    }
    return flags;
  }

  bool findText(const QString &text, bool backward = false, bool matchCase = false,
                bool wholeWord = false) {
    if (text.isEmpty()) {
      return false;
    }
    const QTextDocument::FindFlags flags = textSearchFlags(backward, matchCase, wholeWord);
    if (find(text, flags)) {
      return true;
    }
    const QTextCursor original = textCursor();
    QTextCursor wrapped = original;
    wrapped.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
    setTextCursor(wrapped);
    if (find(text, flags)) {
      return true;
    }
    setTextCursor(original);
    return false;
  }

  void applyFormattedText(const QString &text) {
    if (text == toPlainText()) {
      return;
    }
    QTextCursor cursor = textCursor();
    const int position = cursor.position();
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    cursor.endEditBlock();
    cursor.setPosition(std::min(position, document()->characterCount() - 1));
    setTextCursor(cursor);
  }

  [[nodiscard]] std::set<int> breakpoints() const { return breakpoints_; }

  [[nodiscard]] bool hasBreakpoint(int line) const { return breakpoints_.contains(line); }

  void toggleBreakpoint(int line) {
    if (line < 1) {
      return;
    }
    if (!breakpoints_.insert(line).second) {
      breakpoints_.erase(line);
    }
    lineNumbers_->update();
  }

  void paintLineNumbers(QPaintEvent *event) {
    QPainter painter(lineNumbers_);
    painter.fillRect(event->rect(), palette().alternateBase());
    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const QColor ink = palette().color(QPalette::Text);
    const int lane = breakpointLaneWidth();
    const int dot = std::min(10, std::max(8, lane - 8));
    while (block.isValid() && top <= event->rect().bottom()) {
      if (block.isVisible() && bottom >= event->rect().top()) {
        const bool debugHere = number + 1 == debugLine_;
        const bool marked = breakpoints_.contains(number + 1);
        QColor gutter = palette().color(QPalette::AlternateBase);
        if (debugHere) {
          gutter = debugAccent(palette().color(QPalette::Base));
          painter.fillRect(0, top, lineNumbers_->width(), std::max(1, bottom - top), gutter);
        }
        painter.setPen(debugHere ? inkOn(gutter, ink) : ink);
        painter.drawText(lane, top, lineNumbers_->width() - lane - 4, fontMetrics().height(),
                         Qt::AlignRight, QString::number(number + 1));
        if (marked || number + 1 == gutterHoverLine_) {
          painter.save();
          painter.setRenderHint(QPainter::Antialiasing);
          const QColor mark = readableOn(QColor(176, 32, 32), gutter);
          const QRect circle((lane - dot) / 2, top + (fontMetrics().height() - dot) / 2, dot, dot);
          if (marked) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(mark);
          } else {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(mark, 1));
          }
          painter.drawEllipse(circle);
          painter.restore();
        }
      }
      block = block.next();
      top = bottom;
      bottom = top + qRound(blockBoundingRect(block).height());
      ++number;
    }
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (watched == completer_->popup() && event->type() == QEvent::Wheel) {
      completer_->popup()->hide();
      auto *wheel = static_cast<QWheelEvent *>(event);
      QPlainTextEdit::wheelEvent(wheel);
      event->accept();
      return true;
    }
    return QPlainTextEdit::eventFilter(watched, event);
  }

  void paintEvent(QPaintEvent *event) override {
    QPlainTextEdit::paintEvent(event);
    QPainter painter(viewport());
    const qreal step = indentTabs_ ? tabStopDistance()
                                   : QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' ')) *
                                       static_cast<qreal>(std::max(1, indentSpaces_));
    if (step < 1.0) {
      return;
    }
    QColor guide = palette().color(QPalette::Text);
    guide.setAlpha(48);
    painter.setPen(QPen(guide, 1));
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const QRect area = viewport()->rect();
    while (block.isValid() && top <= area.bottom()) {
      if (block.isVisible() && bottom >= area.top()) {
        const int guides = indentGuideCount(block.text());
        const qreal left = blockBoundingGeometry(block).translated(contentOffset()).left();
        for (int level = 1; level <= guides; ++level) {
          const int x = qRound(left + step * static_cast<qreal>(level));
          painter.drawLine(x, top, x, bottom);
        }
      }
      block = block.next();
      top = bottom;
      bottom = top + qRound(blockBoundingRect(block).height());
    }
  }

  void keyPressEvent(QKeyEvent *event) override {
    const Qt::KeyboardModifiers modifiers = event->modifiers();
    if ((modifiers & Qt::ControlModifier) != 0 &&
        (modifiers & (Qt::AltModifier | Qt::MetaModifier)) == 0 &&
        (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal ||
         event->key() == Qt::Key_Minus || event->key() == Qt::Key_Underscore ||
         event->key() == Qt::Key_0)) {
      if (event->key() == Qt::Key_0) {
        zoomFont(0);
      } else if (event->key() == Qt::Key_Minus || event->key() == Qt::Key_Underscore) {
        zoomFont(-1);
      } else {
        zoomFont(1);
      }
      return;
    }
    if (completer_->popup()->isVisible()) {
      switch (event->key()) {
      case Qt::Key_Enter:
      case Qt::Key_Return:
      case Qt::Key_Escape:
      case Qt::Key_Tab:
      case Qt::Key_Backtab:
        event->ignore();
        return;
      default:
        break;
      }
    }
    if (isReadOnly()) {
      QPlainTextEdit::keyPressEvent(event);
      return;
    }
    const bool plainEnter =
      (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
      (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) ==
        Qt::NoModifier;
    if (plainEnter) {
      insertNewlineWithIndent();
      return;
    }
    if (event->key() == Qt::Key_Backtab ||
        (event->key() == Qt::Key_Tab && event->modifiers() == Qt::ShiftModifier)) {
      shiftIndent(false);
      return;
    }
    if (event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
      shiftIndent(true);
      return;
    }
    const bool force = event->key() == Qt::Key_Space && event->modifiers() == Qt::ControlModifier;
    if (force) {
      if (!completionAllowed()) {
        completer_->popup()->hide();
        return;
      }
      updateCompletionModel();
      completer_->setCompletionPrefix(completionPrefix());
      if (completer_->completionCount() == 0) {
        completer_->popup()->hide();
      } else {
        showCompletion();
      }
      return;
    }
    const QString typed = event->text();
    const bool typedWord = typed.size() == 1 && isCompletionChar(typed.at(0));
    QPlainTextEdit::keyPressEvent(event);
    if (event->key() == Qt::Key_Backspace || typedWord) {
      adjustClosingIndent();
    }
    if (!completionAllowed()) {
      completer_->popup()->hide();
      return;
    }
    if (!typedWord && !completer_->popup()->isVisible()) {
      return;
    }
    const QString prefix = completionPrefix();
    if (prefix.isEmpty()) {
      completer_->popup()->hide();
      return;
    }
    updateCompletionModel();
    completer_->setCompletionPrefix(prefix);
    if (completer_->completionCount() == 0 ||
        (completer_->completionCount() == 1 && completer_->currentCompletion() == prefix)) {
      completer_->popup()->hide();
      return;
    }
    showCompletion();
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    QPlainTextEdit::mouseMoveEvent(event);
    const QPoint local = viewport()->mapFromGlobal(event->globalPosition().toPoint());
    const QTextCursor place = cursorForPosition(local);
    const int blockNumber = place.blockNumber();
    if (blockNumber >= 0 && blockNumber < hoverLines_.size()) {
      const QString full = hoverLines_.at(blockNumber);
      if (!full.isEmpty() && full != place.block().text()) {
        QToolTip::showText(event->globalPosition().toPoint(), full, this);
        return;
      }
    }
    const QString word = wordAt(local);
    if (word.isEmpty()) {
      QToolTip::hideText();
      return;
    }
    QTextCursor cursor =
      cursorForPosition(viewport()->mapFromGlobal(event->globalPosition().toPoint()));
    const int line = cursor.blockNumber() + 1;
    const int column =
      static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
    const QString tooltip = detailedTooltipText(word, line, column);
    if (tooltip.isEmpty()) {
      QToolTip::hideText();
    } else {
      QToolTip::showText(event->globalPosition().toPoint(), tooltip, this);
    }
  }

  void mousePressEvent(QMouseEvent *event) override {
    QPlainTextEdit::mousePressEvent(event);
    if (event->button() == Qt::LeftButton) {
      const QString word = wordAt(viewport()->mapFromGlobal(event->globalPosition().toPoint()));
      QTextCursor cursor =
        cursorForPosition(viewport()->mapFromGlobal(event->globalPosition().toPoint()));
      const int line = cursor.blockNumber() + 1;
      const int column =
        static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) + 1;
      const QString tooltip = detailedTooltipText(word, line, column);
      if (!tooltip.isEmpty()) {
        QToolTip::showText(event->globalPosition().toPoint(), tooltip, this);
      }
    }
  }

  void leaveEvent(QEvent *event) override {
    QPlainTextEdit::leaveEvent(event);
    QToolTip::hideText();
  }

  void resizeEvent(QResizeEvent *event) override {
    QPlainTextEdit::resizeEvent(event);
    const QRect contents = contentsRect();
    lineNumbers_->setGeometry(contents.left(), contents.top(), lineNumberAreaWidth(),
                              contents.height());
  }

  void changeEvent(QEvent *event) override {
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
      updateGutterWidth();
      updateTabStop();
    }
  }

private:
  // Результат лексування документа кешується й перераховується лише після зміни тексту.
  // Це прибирає повне лексування всього документа на кожен рух курсора та натискання клавіші.
  [[nodiscard]] const ngl::core::LexResult &cachedLex() const {
    const int revision = document()->revision();
    if (!lexCache_.has_value() || lexCacheRevision_ != revision) {
      lexCache_ = ngl::core::lex(toPlainText().toStdString());
      lexCacheRevision_ = revision;
    }
    return *lexCache_;
  }

  void invalidateLexCache() {
    lexCache_.reset();
    lexCacheRevision_ = -1;
  }

  void showCompletion() {
    QRect area = cursorRect();
    area.setWidth(std::max(220, completer_->popup()->sizeHintForColumn(0) +
                                  completer_->popup()->verticalScrollBar()->sizeHint().width()));
    completer_->complete(area);
  }

  [[nodiscard]] QString wordAt(const QPoint &viewportPosition) const {
    QTextCursor cursor = cursorForPosition(viewportPosition);
    const QTextBlock block = cursor.block();
    if (!block.isValid()) {
      return {};
    }
    const QString text = block.text();
    int index = cursor.positionInBlock();
    if (index > 0 && index < text.size() && !text.at(index).isLetterOrNumber() &&
        text.at(index) != QChar('\'') && text.at(index) != QChar(0x02BC)) {
      --index;
    }
    if (index < 0 || index >= text.size()) {
      return {};
    }
    const auto isWordChar = [](const QChar character) {
      return character.isLetterOrNumber() || character == QChar('\'') || character == QChar(0x02BC);
    };
    if (!isWordChar(text.at(index))) {
      return {};
    }
    int start = index;
    int end = index + 1;
    while (start > 0 && isWordChar(text.at(start - 1))) {
      --start;
    }
    while (end < text.size() && isWordChar(text.at(end))) {
      ++end;
    }
    return text.mid(start, end - start);
  }

  [[nodiscard]] static bool isCompletionChar(QChar character) {
    return character.isLetterOrNumber() || character == QLatin1Char('\'') ||
           character == QChar(0x2019) || character == QChar(0x02BC) ||
           character == QLatin1Char('-');
  }

  [[nodiscard]] QString completionPrefix() const {
    const QTextCursor cursor = textCursor();
    const int position = cursor.positionInBlock();
    const QString text = cursor.block().text();
    int start = position;
    while (start > 0 && isCompletionChar(text.at(start - 1))) {
      --start;
    }
    return text.mid(start, position - start);
  }

  [[nodiscard]] bool completionAllowed() const {
    const QTextCursor cursor = textCursor();
    const int position = cursor.positionInBlock() - 1;
    const auto formats = cursor.block().layout()->formats();
    for (const auto &range : formats) {
      if (position >= range.start && position < range.start + range.length &&
          range.format.property(nonCodeFormatProperty).toBool()) {
        return false;
      }
    }
    return true;
  }

  void updateTabStop() {
    const qreal width = QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' '));
    setTabStopDistance(std::max(1.0, width) * indentSpaces_);
  }

  [[nodiscard]] QString indentUnit() const {
    return indentTabs_ ? QStringLiteral("\t") : QString(indentSpaces_, QLatin1Char(' '));
  }

  [[nodiscard]] QString indentText(int levels) const {
    QString text;
    for (int level = 0; level < levels; ++level) {
      text += indentUnit();
    }
    return text;
  }

  [[nodiscard]] static int cursorColumn(const QTextCursor &cursor) {
    return static_cast<int>(cursor.block().text().left(cursor.positionInBlock()).toUcs4().size()) +
           1;
  }

  [[nodiscard]] int indentBefore(int line, int column) const {
    const ngl::core::LexResult &lexed = cachedLex();
    int indent = 0;
    for (const ngl::core::Token &token : lexed.tokens) {
      if (token.kind == ngl::core::TokenKind::End || token.line > line ||
          (token.line == line && token.endColumn > column)) {
        break;
      }
      if (token.kind == ngl::core::TokenKind::EndBlock ||
          token.kind == ngl::core::TokenKind::Else) {
        indent = std::max(0, indent - 1);
      }
      if (token.kind == ngl::core::TokenKind::If || token.kind == ngl::core::TokenKind::While ||
          token.kind == ngl::core::TokenKind::For || token.kind == ngl::core::TokenKind::Action ||
          token.kind == ngl::core::TokenKind::Else) {
        ++indent;
      }
    }
    return indent;
  }

  void insertNewlineWithIndent() {
    QTextCursor cursor = textCursor();
    const int level = indentBefore(cursor.blockNumber() + 1, cursorColumn(cursor));
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
      cursor.removeSelectedText();
    }
    cursor.insertText(QStringLiteral("\n") + indentText(level));
    cursor.endEditBlock();
    setTextCursor(cursor);
  }

  void shiftIndent(bool add) {
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection() && add) {
      const QString text = cursor.block().text();
      int leading = 0;
      while (leading < text.size() &&
             (text.at(leading) == QLatin1Char(' ') || text.at(leading) == QLatin1Char('\t'))) {
        ++leading;
      }
      if (cursor.positionInBlock() > leading) {
        cursor.insertText(indentUnit());
        setTextCursor(cursor);
        return;
      }
    }
    int start = cursor.selectionStart();
    int end = cursor.selectionEnd();
    if (start > end) {
      std::swap(start, end);
    }
    cursor.setPosition(start);
    const int first = cursor.blockNumber();
    cursor.setPosition(end);
    int last = cursor.blockNumber();
    if (end > start && cursor.positionInBlock() == 0) {
      --last;
    }
    cursor.beginEditBlock();
    for (int number = first; number <= last; ++number) {
      const QTextBlock block = document()->findBlockByNumber(number);
      if (!block.isValid()) {
        continue;
      }
      const QString text = block.text();
      int width = 0;
      if (indentTabs_) {
        if (!text.isEmpty() && text.at(0) == QLatin1Char('\t')) {
          width = 1;
        }
      } else {
        while (width < text.size() && width < indentSpaces_ && text.at(width) == QLatin1Char(' ')) {
          ++width;
        }
      }
      QTextCursor edit(block);
      if (add) {
        edit.insertText(indentUnit());
      } else if (width > 0) {
        edit.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, width);
        edit.removeSelectedText();
      }
    }
    cursor.endEditBlock();
  }

  void adjustClosingIndent() {
    if (indentAdjusting_) {
      return;
    }
    QTextCursor cursor = textCursor();
    const QString text = cursor.block().text();
    const int column = cursorColumn(cursor);
    const ngl::core::LexResult lexed = ngl::core::lex(text.toStdString());
    if (lexed.tokens.empty() || lexed.tokens.front().kind == ngl::core::TokenKind::End) {
      return;
    }
    const ngl::core::Token &first = lexed.tokens.front();
    if (first.kind != ngl::core::TokenKind::EndBlock && first.kind != ngl::core::TokenKind::Else) {
      return;
    }
    if (column > first.endColumn) {
      return;
    }
    const int level = std::max(0, indentBefore(cursor.blockNumber() + 1, 1) - 1);
    const QString desired = indentText(level);
    int existing = 0;
    while (existing < text.size() &&
           (text.at(existing) == QLatin1Char(' ') || text.at(existing) == QLatin1Char('\t'))) {
      ++existing;
    }
    if (text.left(existing) == desired) {
      return;
    }
    indentAdjusting_ = true;
    const int contentColumn = std::max(0, cursor.positionInBlock() - existing);
    QTextCursor edit(cursor.block());
    edit.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, existing);
    edit.insertText(desired);
    edit.setPosition(static_cast<int>(edit.block().position()) + static_cast<int>(desired.size()) +
                     contentColumn);
    setTextCursor(edit);
    indentAdjusting_ = false;
  }

  void updateGutterWidth() { setViewportMargins(lineNumberAreaWidth(), 0, 0, 0); }
  LineNumberArea *lineNumbers_ = nullptr;
  QStandardItemModel *completionModel_ = nullptr;
  QCompleter *completer_ = nullptr;
  std::vector<std::string> keywords_;
  QString tooltipSource_;
  std::set<int> breakpoints_;
  int gutterHoverLine_ = 0;
  std::vector<ngl::core::Symbol> symbols_;
  std::vector<ngl::core::Diagnostic> diagnostics_;
  QStringList hoverLines_;
  int debugLine_ = 0;
  bool applyingSelections_ = false;
  mutable std::optional<ngl::core::LexResult> lexCache_;
  mutable int lexCacheRevision_ = -1;
  std::function<void(const QFont &)> fontZoomed_;
  bool indentTabs_ = false;
  int indentSpaces_ = 4;
  bool indentAdjusting_ = false;
};

inline LineNumberArea::LineNumberArea(CodeEditor *editor) : QWidget(editor), editor_(editor) {
  setMouseTracking(true);
  setCursor(Qt::PointingHandCursor);
}
inline QSize LineNumberArea::sizeHint() const { return QSize(editor_->lineNumberAreaWidth(), 0); }
inline void LineNumberArea::paintEvent(QPaintEvent *event) { editor_->paintLineNumbers(event); }
inline void LineNumberArea::mousePressEvent(QMouseEvent *event) {
  if (event->button() == Qt::LeftButton) {
    editor_->toggleBreakpointAt(static_cast<int>(event->position().y()));
    const int line = editor_->lineAtViewportY(static_cast<int>(event->position().y()));
    QToolTip::showText(event->globalPosition().toPoint(),
                       editor_->hasBreakpoint(line)
                         ? QStringLiteral("Точка зупинки. Налагодження зупиниться тут.")
                         : QStringLiteral("Поставити точку зупинки на цей рядок."),
                       this);
  }
}
inline void LineNumberArea::mouseMoveEvent(QMouseEvent *event) {
  const int line = editor_->lineAtViewportY(static_cast<int>(event->position().y()));
  editor_->setGutterHoverLine(line);
  QToolTip::showText(event->globalPosition().toPoint(),
                     editor_->hasBreakpoint(line)
                       ? QStringLiteral("Точка зупинки. Налагодження зупиниться тут.")
                       : QStringLiteral("Поставити точку зупинки на цей рядок."),
                     this);
}
inline void LineNumberArea::leaveEvent(QEvent *event) {
  QWidget::leaveEvent(event);
  editor_->setGutterHoverLine(0);
  QToolTip::hideText();
}