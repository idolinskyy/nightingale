#pragma once

#include <core/lexer.hpp>

#include "editor_settings.hpp"
#include "help_catalog.hpp"

#include <QClipboard>
#include <QDialog>
#include <QGuiApplication>
#include <QHash>
#include <QLineEdit>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <utility>
#include <vector>

class LanguageHelp : public QDialog {
public:
  explicit LanguageHelp(QWidget *parent = nullptr) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Довідка Солов'я"));
    setModal(false);
    resize(920, 680);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(QStringLiteral("Знайти в змісті або на сторінці"));
    search_->setClearButtonEnabled(true);

    toc_ = new QTreeWidget(this);
    toc_->setHeaderHidden(true);
    toc_->setMinimumWidth(220);

    browser_ = new QTextBrowser(this);
    browser_->setOpenLinks(false);
    connect(browser_, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
      const QString fragment = url.fragment();
      if (fragment.startsWith(QStringLiteral("copy-"))) {
        bool ok = false;
        const int index = fragment.mid(5).toInt(&ok);
        if (ok) {
          copyExample(index);
        }
        return;
      }
      showAnchor(fragment);
    });

    addTopic(nullptr, QStringLiteral("Зміст"), QStringLiteral("contents"));
    auto *language = addTopic(nullptr, QStringLiteral("Мова"), QStringLiteral("language"));
    addTopic(language, QStringLiteral("Імена"), QStringLiteral("names"));
    addTopic(language, QStringLiteral("Значення"), QStringLiteral("types"));
    addTopic(language, QStringLiteral("Речення"), QStringLiteral("statements"));
    addTopic(language, QStringLiteral("нехай"), QStringLiteral("let"));
    addTopic(language, QStringLiteral("якщо"), QStringLiteral("if"));
    addTopic(language, QStringLiteral("Цикли"), QStringLiteral("loops"));
    addTopic(language, QStringLiteral("Вкладеність"), QStringLiteral("nesting"));
    addTopic(language, QStringLiteral("написати"), QStringLiteral("print"));
    addTopic(language, QStringLiteral("прочитати"), QStringLiteral("read"));
    addTopic(language, QStringLiteral("Дії"), QStringLiteral("actions"));
    addTopic(language, QStringLiteral("Кілька файлів"), QStringLiteral("include"));
    addTopic(language, QStringLiteral("Оператори"), QStringLiteral("operators"));
    addTopic(language, QStringLiteral("Математика"), QStringLiteral("math"));
    addTopic(language, QStringLiteral("Списки"), QStringLiteral("lists"));
    addTopic(language, QStringLiteral("Записи"), QStringLiteral("records"));
    addTopic(language, QStringLiteral("Словники"), QStringLiteral("maps"));
    addTopic(language, QStringLiteral("Файли і час"), QStringLiteral("files"));
    auto *catalog = addTopic(language, QStringLiteral("Слова і дії"), QStringLiteral("catalog"));
    for (const HelpArticle &article : helpArticles()) {
      addTopic(catalog, QString::fromUtf8(article.title), QString::fromUtf8(article.anchor));
    }
    auto *editor = addTopic(nullptr, QStringLiteral("Редактор"), QStringLiteral("editor"));
    addTopic(editor, QStringLiteral("Мовний сервер"), QStringLiteral("lsp"));
    addTopic(editor, QStringLiteral("Доповнення"), QStringLiteral("completion"));
    addTopic(editor, QStringLiteral("Налагодження"), QStringLiteral("debug"));
    toc_->expandAll();
    catalog->setExpanded(false);

    connect(toc_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem *item) { showAnchor(item->data(0, Qt::UserRole).toString()); });
    connect(toc_, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem *item) { showAnchor(item->data(0, Qt::UserRole).toString()); });
    connect(search_, &QLineEdit::textChanged, this,
            [this](const QString &text) { filterTopics(text); });
    connect(search_, &QLineEdit::returnPressed, this, [this] {
      if (!browser_->find(search_->text())) {
        browser_->moveCursor(QTextCursor::Start);
        browser_->find(search_->text());
      }
    });

    auto *split = new QSplitter(this);
    split->addWidget(toc_);
    split->addWidget(browser_);
    split->setStretchFactor(1, 1);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(search_);
    layout->addWidget(split);
    applyAppearance(WindowThemeSettings{}, SyntaxHighlightSettings{});
  }

  void applyAppearance(const WindowThemeSettings &theme, const SyntaxHighlightSettings &syntax) {
    const QColor page = theme.base;
    const QColor ink = inkOn(page, theme.text);
    const QColor code = codeSurface(page);
    const QColor link = readableOn(syntax.keyword, page);
    pageColor_ = page.name();
    inkColor_ = ink.name();
    codeColor_ = code.name();
    linkColor_ = link.name();
    keywordColor_ = readableOn(syntax.keyword, code).name();
    stringColor_ = readableOn(syntax.string, code).name();
    commentColor_ = readableOn(syntax.comment, code).name();
    numberColor_ = readableOn(syntax.number, code).name();
    keywordBold_ = syntax.keywordBold;
    keywordUnderline_ = syntax.keywordUnderline;
    commentItalic_ = syntax.commentItalic;

    QPalette palette = browser_->palette();
    palette.setColor(QPalette::Base, page);
    palette.setColor(QPalette::Text, ink);
    palette.setColor(QPalette::Window, page);
    palette.setColor(QPalette::WindowText, ink);
    palette.setColor(QPalette::Link, link);
    palette.setColor(QPalette::LinkVisited, link);
    browser_->setPalette(palette);
    const QString sheet =
      QStringLiteral("body, p, li, h1, h2, h3 { color: %1; background-color: %2; }"
                     "a { color: %3; }"
                     "code, pre { color: %1; background-color: %4; }")
        .arg(inkColor_, pageColor_, linkColor_, codeColor_);
    browser_->document()->setDefaultStyleSheet(sheet);
    const QString topic = currentTopic_;
    browser_->setHtml(QStringLiteral("<body style=\"color:%1;background-color:%2\">%3</body>")
                        .arg(inkColor_, pageColor_, decorateExamples(helpHtml())));
    if (!topic.isEmpty() && topic != QStringLiteral("search")) {
      showAnchor(topic);
    }
  }

  [[nodiscard]] QColor paragraphInk() const {
    for (QTextBlock block = browser_->document()->begin(); block.isValid(); block = block.next()) {
      if (block.text().trimmed().isEmpty()) {
        continue;
      }
      const QBrush brush = block.charFormat().foreground();
      if (brush.style() != Qt::NoBrush) {
        return brush.color();
      }
      for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
        if (range.format.foreground().style() != Qt::NoBrush) {
          return range.format.foreground().color();
        }
      }
    }
    return browser_->palette().color(QPalette::Text);
  }

  void showTopic(const QString &query) {
    const QString folded = query.trimmed().toLower();
    const QString anchor = anchorFor(folded);
    show();
    raise();
    activateWindow();
    if (!anchor.isEmpty()) {
      showAnchor(anchor);
      return;
    }
    if (folded.isEmpty()) {
      showAnchor(QStringLiteral("contents"));
      return;
    }
    showAnchor(QStringLiteral("contents"));
    browser_->moveCursor(QTextCursor::Start);
    browser_->find(query.trimmed());
    currentTopic_ = QStringLiteral("search");
  }

  [[nodiscard]] QString currentTopic() const { return currentTopic_; }
  [[nodiscard]] QString pageText() const { return browser_->toPlainText(); }
  [[nodiscard]] QString pageHtml() const { return browser_->toHtml(); }
  [[nodiscard]] int exampleCount() const { return static_cast<int>(examples_.size()); }
  [[nodiscard]] QString exampleSource(int index) const {
    return index >= 0 && index < exampleCount() ? examples_[static_cast<std::size_t>(index)]
                                                : QString{};
  }

  void copyExample(int index) {
    if (index < 0 || index >= exampleCount()) {
      return;
    }
    if (QClipboard *clipboard = QGuiApplication::clipboard()) {
      clipboard->setText(examples_[static_cast<std::size_t>(index)]);
    }
  }

private:
  QTreeWidgetItem *addTopic(QTreeWidgetItem *parent, const QString &title, const QString &anchor) {
    auto *item = parent == nullptr ? new QTreeWidgetItem(toc_) : new QTreeWidgetItem(parent);
    item->setText(0, title);
    item->setData(0, Qt::UserRole, anchor);
    return item;
  }

  void showAnchor(const QString &anchor) {
    if (anchor.isEmpty()) {
      return;
    }
    browser_->scrollToAnchor(anchor);
    currentTopic_ = anchor;
    const auto items = toc_->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive);
    for (QTreeWidgetItem *item : items) {
      if (item->data(0, Qt::UserRole).toString() == anchor) {
        toc_->setCurrentItem(item);
        break;
      }
    }
  }

  void filterTopics(const QString &text) {
    const QString folded = text.trimmed().toLower();
    const auto items = toc_->findItems(QString(), Qt::MatchContains | Qt::MatchRecursive);
    for (QTreeWidgetItem *item : items) {
      const bool match = folded.isEmpty() || item->text(0).toLower().contains(folded);
      item->setHidden(!match && item->childCount() == 0);
    }
    for (QTreeWidgetItem *item : items) {
      if (item->childCount() == 0) {
        continue;
      }
      bool childVisible = false;
      for (int index = 0; index < item->childCount(); ++index) {
        childVisible = childVisible || !item->child(index)->isHidden();
      }
      const bool self = folded.isEmpty() || item->text(0).toLower().contains(folded);
      item->setHidden(!self && !childVisible);
    }
  }

  [[nodiscard]] static QString anchorFor(const QString &word) {
    static const QHash<QString, QString> topics = {
      {QStringLiteral("нехай"), QStringLiteral("let")},
      {QStringLiteral("це"), QStringLiteral("let")},
      {QStringLiteral("якщо"), QStringLiteral("if")},
      {QStringLiteral("тоді"), QStringLiteral("if")},
      {QStringLiteral("інакше"), QStringLiteral("if")},
      {QStringLiteral("кінець"), QStringLiteral("statements")},
      {QStringLiteral("поки"), QStringLiteral("loops")},
      {QStringLiteral("для"), QStringLiteral("loops")},
      {QStringLiteral("кожного"), QStringLiteral("loops")},
      {QStringLiteral("від"), QStringLiteral("loops")},
      {QStringLiteral("до"), QStringLiteral("loops")},
      {QStringLiteral("далі"), QStringLiteral("loops")},
      {QStringLiteral("зупинити"), QStringLiteral("loops")},
      {QStringLiteral("написати"), QStringLiteral("print")},
      {QStringLiteral("прочитати"), QStringLiteral("read")},
      {QStringLiteral("дія"), QStringLiteral("actions")},
      {QStringLiteral("включити"), QStringLiteral("include")},
      {QStringLiteral("повернути"), QStringLiteral("actions")},
      {QStringLiteral("дає"), QStringLiteral("actions")},
      {QStringLiteral("список"), QStringLiteral("lists")},
      {QStringLiteral("елемент"), QStringLiteral("lists")},
      {QStringLiteral("додати"), QStringLiteral("lists")},
      {QStringLiteral("прибрати"), QStringLiteral("lists")},
      {QStringLiteral("запис"), QStringLiteral("records")},
      {QStringLiteral("поле"), QStringLiteral("records")},
      {QStringLiteral("nightingale-lsp"), QStringLiteral("lsp")},
      {QStringLiteral("файл"), QStringLiteral("files")},
      {QStringLiteral("зараз"), QStringLiteral("files")},
      {QStringLiteral("+"), QStringLiteral("operators")},
      {QStringLiteral("-"), QStringLiteral("operators")},
      {QStringLiteral("*"), QStringLiteral("operators")},
      {QStringLiteral("/"), QStringLiteral("operators")},
      {QStringLiteral("**"), QStringLiteral("operators")},
      {QStringLiteral("%"), QStringLiteral("operators")},
      {QStringLiteral("="), QStringLiteral("operators")},
      {QStringLiteral("=="), QStringLiteral("operators")},
      {QStringLiteral("!="), QStringLiteral("operators")},
      {QStringLiteral("<>"), QStringLiteral("operators")},
      {QStringLiteral(">"), QStringLiteral("operators")},
      {QStringLiteral("<"), QStringLiteral("operators")},
      {QStringLiteral(">="), QStringLiteral("operators")},
      {QStringLiteral("<="), QStringLiteral("operators")},
      {QStringLiteral("відняти"), QStringLiteral("operators")},
      {QStringLiteral("помножити"), QStringLiteral("operators")},
      {QStringLiteral("поділити"), QStringLiteral("operators")},
      {QStringLiteral("дорівнює"), QStringLiteral("operators")},
      {QStringLiteral("і"), QStringLiteral("operators")},
      {QStringLiteral("або"), QStringLiteral("operators")},
      {QStringLiteral("не"), QStringLiteral("operators")},
      {QStringLiteral("так"), QStringLiteral("types")},
      {QStringLiteral("ні"), QStringLiteral("types")},
      {QStringLiteral("порожнє"), QStringLiteral("types")},
      {QStringLiteral("кількість"), QStringLiteral("lists")},
      {QStringLiteral("довжина"), QStringLiteral("lists")},
      {QStringLiteral("текст"), QStringLiteral("types")},
      {QStringLiteral("число"), QStringLiteral("types")},
      {QStringLiteral("округлити"), QStringLiteral("operators")},
      {QStringLiteral("квадратний-корінь"), QStringLiteral("operators")},
      {QStringLiteral("мінімум"), QStringLiteral("operators")},
      {QStringLiteral("максимум"), QStringLiteral("operators")},
      {QStringLiteral("донизу"), QStringLiteral("operators")},
      {QStringLiteral("догори"), QStringLiteral("operators")},
      {QStringLiteral("пі"), QStringLiteral("operators")},
      {QStringLiteral("випадкове"), QStringLiteral("operators")},
      {QStringLiteral("сіяти"), QStringLiteral("operators")},
      {QStringLiteral("остача"), QStringLiteral("operators")},
      {QStringLiteral("модуль"), QStringLiteral("operators")},
      {QStringLiteral("підрядок"), QStringLiteral("lists")},
      {QStringLiteral("замінити"), QStringLiteral("lists")},
      {QStringLiteral("розділити"), QStringLiteral("lists")},
      {QStringLiteral("великими"), QStringLiteral("lists")},
      {QStringLiteral("малими"), QStringLiteral("lists")},
      {QStringLiteral("починається"), QStringLiteral("lists")},
      {QStringLiteral("закінчується"), QStringLiteral("lists")},
    };
    if (word.isEmpty()) {
      return QStringLiteral("contents");
    }
    if (const QString catalog = helpCatalogAnchor(word); !catalog.isEmpty()) {
      return catalog;
    }
    const auto found = topics.constFind(word);
    if (found != topics.cend()) {
      return found.value();
    }
    if (word.startsWith(QStringLiteral("додати")) || word.startsWith(QStringLiteral("помножити")) ||
        word.startsWith(QStringLiteral("поділити")) || word.startsWith(QStringLiteral("більш")) ||
        word.startsWith(QStringLiteral("менш")) || word.startsWith(QStringLiteral("дорівнює"))) {
      return QStringLiteral("operators");
    }
    return {};
  }

  QString decorateExamples(QString html) {
    examples_.clear();
    QString result;
    qsizetype cursor = 0;
    while (cursor < html.size()) {
      const qsizetype start = html.indexOf(QStringLiteral("<pre>"), cursor);
      if (start < 0) {
        result += html.mid(cursor);
        break;
      }
      result += html.mid(cursor, start - cursor);
      const qsizetype end = html.indexOf(QStringLiteral("</pre>"), start);
      if (end < 0) {
        result += html.mid(start);
        break;
      }
      QString plain = html.mid(start + 5, end - (start + 5));
      plain.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
      plain.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
      plain.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
      plain.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
      if (plain.startsWith(QLatin1Char('\n'))) {
        plain.remove(0, 1);
      }
      if (plain.endsWith(QLatin1Char('\n'))) {
        plain.chop(1);
      }
      const auto index = static_cast<int>(examples_.size());
      examples_.push_back(plain);
      result +=
        QStringLiteral(
          "<p style=\"margin:0 0 4px 0\"><a href=\"#copy-%1\" style=\"color:%2\">Копіювати</a></p>"
          "<pre style=\"font-family:monospace;background:%3;color:%4;padding:8px\">")
          .arg(index)
          .arg(linkColor_, codeColor_, inkColor_);
      result += highlightSource(plain);
      result += QStringLiteral("</pre>");
      cursor = end + 6;
    }
    return result;
  }

  [[nodiscard]] QString highlightSource(const QString &source) const {
    const auto lexed = ngl::core::lex(source.toStdString());
    const QStringList rows = source.split(QLatin1Char('\n'));
    QString html;
    for (int line = 0; line < rows.size(); ++line) {
      if (line != 0) {
        html += QLatin1Char('\n');
      }
      const QList<uint> points = rows.at(line).toUcs4();
      QVector<QString> colors(points.size());
      const auto paint = [&](int start, int end, const QString &color) {
        for (int index = start; index < end && index < colors.size(); ++index) {
          if (index >= 0) {
            colors[index] = color;
          }
        }
      };
      for (const ngl::core::Token &token : lexed.tokens) {
        if (token.line != line + 1 || token.endLine != token.line) {
          continue;
        }
        QString color;
        if (token.kind == ngl::core::TokenKind::String) {
          color = stringColor_;
        } else if (token.kind == ngl::core::TokenKind::Number) {
          color = numberColor_;
        } else if (ngl::core::isHighlightWord(token.text)) {
          color = keywordColor_;
        }
        if (!color.isEmpty()) {
          paint(token.column - 1, token.endColumn - 1, color);
        }
      }
      int comment = -1;
      for (int index = 0; index + 1 < points.size(); ++index) {
        if (points.at(index) == '/' && points.at(index + 1) == '/' && colors.at(index).isEmpty()) {
          comment = index;
          break;
        }
      }
      if (comment >= 0) {
        paint(comment, static_cast<int>(points.size()), commentColor_);
      }
      QString open;
      for (int index = 0; index < points.size(); ++index) {
        if (colors.at(index) != open) {
          if (!open.isEmpty()) {
            html += QStringLiteral("</span>");
          }
          open = colors.at(index);
          if (!open.isEmpty()) {
            html += spanFor(open);
          }
        }
        html += escapeChar(static_cast<char32_t>(points.at(index)));
      }
      if (!open.isEmpty()) {
        html += QStringLiteral("</span>");
      }
    }
    return html;
  }

  [[nodiscard]] QString spanFor(const QString &color) const {
    QString style = QStringLiteral("color:%1").arg(color);
    if (keywordBold_ && color == keywordColor_) {
      style += QStringLiteral(";font-weight:700");
    }
    if (keywordUnderline_ && color == keywordColor_) {
      style += QStringLiteral(";text-decoration:underline");
    }
    if (commentItalic_ && color == commentColor_) {
      style += QStringLiteral(";font-style:italic");
    }
    return QStringLiteral("<span style=\"%1\">").arg(style);
  }

  [[nodiscard]] static QString escapeChar(char32_t code) {
    if (code == '<') {
      return QStringLiteral("&lt;");
    }
    if (code == '>') {
      return QStringLiteral("&gt;");
    }
    if (code == '&') {
      return QStringLiteral("&amp;");
    }
    return QString::fromUcs4(&code, 1);
  }

  [[nodiscard]] static QString helpHtml() {
    QString html = QString::fromUtf8(R"html(
<a name="contents"></a><h1 id="contents">Довідка мови Соловей</h1>
<p>Соловей — мова, у якій програма складається з українських речень.
Кожне речення закінчується крапкою. Блок <code>якщо</code>, <code>поки</code>,
<code>для</code> або <code>дія</code> закривається окремим реченням <code>кінець.</code>
Порожні рядки нічого не змінюють. Коментар починається з <code>//</code> і триває до кінця рядка.
Один символ <code>/</code> — це ділення, тож коментар завжди пишіть двома скісними рисками.</p>
<p>Поруч зі словами-операторами можна писати звичні знаки:
<code>+ - * / ** % = == != &lt;&gt; &gt; &lt; &gt;= &lt;=</code>.
Слова й знаки означають те саме. Присвоєння лишається реченням
<code>нехай ім'я це вираз.</code>: знак <code>=</code> порівнює, а не записує значення.</p>

<a name="language"></a><h2 id="language">Як читається програма</h2>
<p>Текст проходить через розбір на слова, дерево речень, компіляцію в байткод і стекову машину.
Імена, які вже оголошено, можна вживати у відмінках. Рушій шукає словник Hunspell
<code>uk_UA.aff</code> і <code>uk_UA.dic</code> під час запуску: спочатку файли зі змінних
<code>NIGHTINGALE_HUNSPELL_AFF</code> і <code>NIGHTINGALE_HUNSPELL_DIC</code>, потім ці файли
поруч із програмою, далі в <code>/usr/share/hunspell</code>, <code>/usr/local/share/hunspell</code>
і <code>/usr/share/myspell/dicts</code>. Шлях часів збірки береться лише якщо нічого з цього немає.
Словник має бути в UTF-8. Якщо його немає, лишаються закінчення, вшиті в програму.
Рядок стану редактора показує «відмінки: словник» або «відмінки: закінчення».
Нове ім'я в <code>нехай</code> і в параметрах дії записується так, як ви його написали.</p>

<a name="names"></a><h2 id="names">Імена</h2>
<p>Ім'я — це слово з українських або латинських літер, цифр і апострофа.
Дефіс усередині слова теж є частиною імені: <code>шлях-файла</code> — одне ім'я.
Щоб відняти одне ім'я від іншого, поставте пробіли: <code>ширина - висота</code>.
Після числа знак мінуса можна писати й без пробілу: <code>10-3</code>.</p>
<p>Застереження щодо відмінків. Надійно спрацьовує те саме написання, що в оголошенні:
параметр <code>першого</code> і далі в тексті теж <code>першого</code>.
Інша форма підходить лише тоді, коли словник дає рівно одну спільну основу.
<code>перший</code> упізнає <code>першого</code>, а <code>перше</code> ні:
обидві форми словник розкладає на <code>перше</code> і <code>перший</code>,
тому рушій повідомляє «Неоднозначне ім'я» і не вибирає одну.
У назві з дефісом відмінюється лише кінець. <code>першого-значенню</code>
є тим самим ім'ям, що <code>першого-значення</code>, а <code>перше-значення</code> — іншим.</p>
<p>Застереження щодо службових слів. Слова, які будують речення, пишуться в одній формі з цієї довідки:
<code>написати</code>, <code>нехай</code>, <code>якщо</code>, <code>для</code>, <code>список</code>,
<code>повернути</code>, <code>елемент</code>, <code>кількість</code>, <code>текст</code> і <code>число</code>.
<code>напиши 1.</code> нічого не друкує, <code>кількості числа</code> не рахує елементи,
а <code>нехай елемента це 4.</code> оголошує окреме ім'я.
Деякі вбудовані дії, як <code>довжина</code>, приймають коротке закінчення,
тому <code>довжини числа</code> працює. На каркас речення це не поширюється.</p>
<p>Слова <code>елемент</code>, <code>прибрати</code>, <code>далі</code>, <code>зупинити</code>
й <code>порожнє</code> можуть бути іменами. Якщо таке ім'я вже видиме, воно перемагає службове значення.
Тоді цикл керується реченнями <code>далі цикл.</code> і <code>зупинити цикл.</code>,
а порожнє значення пишуть як <code>порожнє значення</code>.</p>
<p>Ім'я, оголошене в дії, не видно зовні. Лічильник <code>для</code> видимий лише в тілі цього циклу.
Нове <code>нехай</code> з тим самим ключем замінює попереднє значення, а не створює другу змінну.
Поки обчислюється права частина <code>нехай</code>, нове ім'я ще не видиме:
<code>нехай x це x</code> для ще не оголошеного <code>x</code> є помилкою.</p>

<a name="types"></a><h2 id="types">Значення</h2>
<p>Є число, текст, логічне значення <code>так</code> або <code>ні</code>, список, запис, словник і порожнє значення.
Десятковий дріб пишуть крапкою або комою без пробілу:
<code>нехай частка це 3.5.</code> і <code>нехай частка це 3,5.</code>
Обидва записи — це число 3.5, а крапка після нього закінчує речення.
Кома з пробілом лишається роздільником аргументів: <code>написати 1, 2.</code>
Текст беруть у «лапки» або в звичайні подвійні лапки. У подвійних лапках
<code>\n</code> — новий рядок, <code>\\</code> — зворотна скісна, <code>\"</code> — лапка.
У «лапках» символи лишаються як є.</p>
<p><code>текст значення</code> показує значення так само, як <code>написати</code>.
<code>число «42»</code> читає цілий текст як число і відхиляє зайві символи.
<code>і</code>, <code>або</code> і <code>не</code> завжди дають <code>так</code> або <code>ні</code>, а не саме значення.
Хибними для них є <code>ні</code>, <code>порожнє</code>, нуль, порожній текст, порожній список, запис без полів і порожній словник.
Усе інше для них істинне. Другий бік <code>і</code> читається лише коли перший істинний,
другий бік <code>або</code> — лише коли перший хибний.</p>

<a name="statements"></a><h2 id="statements">Речення</h2>
<p>Речення або стоїть саме по собі, або входить у блок. Блок відступами не задається:
його межі — це початок конструкції і <code>кінець.</code>
<code>інакше</code> належить найближчому незакритому <code>якщо</code>.</p>

<a name="let"></a><h2 id="let">нехай</h2>
<p><code>нехай ім'я це вираз.</code> створює ім'я або замінює значення вже наявного імені з тим самим ключем.
Це стосується і параметра дії: <code>нехай ширину це 4.</code> після параметра <code>шириною</code>
записує нове значення в цей параметр.</p>
<p>Якщо вся права частина — це лише <code>прочитати</code>, компілятор обирає режим читання за ім'ям.
Ім'я з <code>число</code>, <code>кількість</code>, <code>індекс</code> або <code>номер</code> читає число.
Ім'я з <code>так</code>, <code>ні</code>, <code>логіч</code> або <code>прапор</code> читає <code>так</code> чи <code>ні</code>.
Інакше рядок лишається текстом. Щойно справа є ще дія, наприклад
<code>нехай число це прочитати додати 0</code>, режим текстовий.</p>

<a name="if"></a><h2 id="if">якщо</h2>
<pre>якщо ширина &gt; 0 тоді
  написати ширина.
інакше
  написати «порожньо».
кінець.</pre>
<p><code>інакше</code> можна не писати. Перед <code>тоді</code> можна поставити кому.
Умова має дати <code>так</code> або <code>ні</code>:
порівняння, ім'я логічного значення чи вираз <code>і</code>, <code>або</code>, <code>не</code>.
Число, текст, список, запис, словник і порожнє значення самі по собі зупиняють програму з «Очікувалося так або ні».
<code>і</code>, <code>або</code> і <code>не</code> спершу перетворюють такі значення на <code>так</code> або <code>ні</code>,
тож <code>якщо 1 і 2</code> і <code>якщо не 0</code> допустимі, а <code>якщо 1</code> — ні.
Те саме правило діє для умови <code>поки</code>.
Усередині гілки можна знову писати <code>якщо</code>, <code>поки</code> і <code>для</code>.
Внутрішній <code>кінець.</code> закриває внутрішній блок.</p>

<a name="loops"></a><h2 id="loops">Цикли</h2>
<pre>поки залишок &gt; 0
  нехай залишок це залишок - 1.
кінець.

для кожного номера від 1 до 3
  написати номер.
кінець.</pre>
<p>Межі <code>для</code> включні: від 1 до 3 виконується тричі. Без <code>кроком</code> до лічильника додається 1.
<code>для кожного року від 1 до 10 кроком 2</code> дає 1, 3, 5, 7, 9. Межі і крок обчислюються один раз перед циклом.
Крок 0 зупиняє програму. Від'ємний крок зменшує лічильник: <code>від 10 до 1 кроком -1</code>.
Якщо крок одразу веде повз межу, тіло не виконується.
<code>далі.</code> переходить до наступного оберту, <code>зупинити.</code> виходить із найближчого циклу.
Усередині циклу можна писати інший цикл і <code>якщо</code>.
Усередині циклу інший цикл із тим самим ім'ям лічильника тимчасово ховає зовнішній лічильник.</p>

<a name="nesting"></a><h2 id="nesting">Вкладеність</h2>
<pre>нехай n це 1.
поки n &lt;= 2
    якщо n = 1 тоді
        написати «перший».
    інакше
        для кожного k від 1 до 2
            написати k.
        кінець.
    кінець.
    нехай n це n + 1.
кінець.</pre>
<p>Блоки входять один в один на будь-яку глибину: <code>якщо</code> в <code>поки</code>,
<code>для</code> в гілці <code>інакше</code>, цикл у тілі дії. Кожен <code>кінець.</code>
закриває найближчий ще відкритий блок, а <code>інакше</code> належить найближчому
<code>якщо</code>. <code>зупинити</code> і <code>далі</code> стосуються найближчого циклу.
<code>дія</code>, шаблон <code>запис … має</code> і <code>включити</code> стоять на верхньому
рівні файлу, не всередині умови чи циклу.</p>

<a name="print"></a><h2 id="print">написати</h2>
<p><code>написати вираз.</code> друкує значення і переводить рядок.
<code>написати.</code> друкує порожній рядок.
Кілька значень в одному реченні розділяють комою і друкують підряд, без пробілу між ними:
<code>написати «разом », 2 + 2.</code> дає рядок <code>разом 4</code>.
<code>та</code> ці значення не розділяє.
Кома після незакритого виклику лишається його аргументом. Наступне значення друку починають, закривши виклик дужками:
<code>написати (площа з 3 та 4), « см».</code>
<code>+</code> між текстами або між текстом і іншим значенням склеює їх в один текст.</p>

<a name="read"></a><h2 id="read">прочитати</h2>
<p><code>прочитати</code> бере один рядок із потоку введення. У редакторі цей потік — поле «Введення» під виводом.
Рядки, уже вписані до запуску, читаються спочатку. Далі виконання чекає: Enter надсилає наступний рядок,
порожній Enter дає порожній текст, а зупинка перериває очікування. У консолі кінець потоку теж дає порожній текст.
Див. також режим у <a href="#let">нехай</a>.</p>
<p><code>прочитати файл з «шлях»</code> повертає текст файлу, доки він не більший за 16 МіБ.
Шлях може стояти і одразу після слів: <code>прочитати файл «шлях»</code>.
<code>записати з «шлях» та «текст»</code> додає текст у кінець файлу.
Відносний шлях цих дій відлічується від теки програми: теки головного файлу, а без нього — від поточної теки.
Шлях після розв'язання, зокрема через <code>..</code> чи симлінк, має лишатися в цій теці.
Інакше програма зупиняється з «Шлях виходить за межі теки програми.»
Файл або підсумок запису понад 16 МіБ зупиняє виконання.</p>

<a name="actions"></a><h2 id="actions">Дії</h2>
<pre>дія площа з шириною та висотою дає
  повернути ширина * висота.
кінець.

нехай поле це площа з 6 та 7.
нехай інше це площа з висотою = 7 та шириною = 6.</pre>
<p>Дія без параметрів не пише <code>з</code>: <code>дія привітання дає</code> і виклик <code>привітання</code>.
Метод запису теж може бути без параметрів: <code>дія показати дає</code> і виклик <code>показати у а</code>.
Параметри після <code>з</code> і аргументи виклику розділяють однаково: словом <code>та</code> або комою, і в тому самому порядку.
Довша фраза на кшталт «а також» роздільником не є.
Іменований аргумент пише ім'я параметра, знак <code>=</code> і значення.
У такому виклику іменовані всі аргументи, тож їхній порядок може бути будь-яким.
Ім'я зіставляється з параметром тими самими правилами, що й у тексті дії.
Невідоме ім'я, повторення і пропущений параметр — помилка компіляції.
У дужках <code>=</code> лишається порівнянням: <code>(ширина = 6)</code>.
<code>повернути вираз.</code> завершує дію і лишає значення виклику.
Дія без <code>повернути</code> дає порожнє значення.
Понад 256 вкладених викликів програма зупиняється з «Забагато вкладених викликів.»
Дію можна оголосити нижче за виклик у тому самому тексті.
<code>дає</code> відкриває тіло, але його можна не писати: тіло починається й без цього слова.
Дія з одним аргументом приймає його після <code>з</code> або одразу після назви:
<code>довжина з «а»</code> і <code>довжина «а»</code>. Так само <code>модуль</code>, <code>округлити</code>,
<code>квадратний-корінь</code>, <code>донизу</code>, <code>догори</code>, <code>сіяти</code>,
<code>кількість</code>, <code>текст</code> і <code>число</code>.
Так само дії математики з одним аргументом: <code>синус 30</code> і <code>синус з 30</code>.
Шлях у <code>прочитати файл</code> теж стоїть після <code>з</code> або одразу.</p>
<p>Вбудовані дії: <code>кількість</code> і <code>довжина</code> для списку, тексту й запису;
<code>текст</code>; <code>число</code>; <code>округлити</code>; <code>остача</code>;
<code>модуль</code>; <code>квадратний-корінь</code>;
<code>мінімум</code>; <code>максимум</code>; <code>донизу</code>; <code>догори</code>;
<code>пі</code>; <code>сіяти</code>; <code>випадкове</code>;
<code>прочитати файл</code>; <code>записати</code>; <code>зараз</code>.
Синус, логарифми, корені, факторіал і решта шкільної математики зібрані в розділі «Математика».</p>

<a name="include"></a><h2 id="include">Кілька файлів</h2>
<pre>включити «фігури.слв».

написати площа з 3 та 4.</pre>
<p>Шлях у реченні <code>включити</code> відлічується від файлу, у якому це речення написане.
У діалозі команди, коли тексту ще не збережено, шлях відлічується від поточної теки.
Після розв'язання шлях має лишатися в теці програми: теці головного файлу, а без нього — поточній теці.
<code>..</code>, абсолютний шлях назовні і симлінк за межі цієї теки є помилкою компіляції.
Імена й дії включеного файлу видно далі по тексту. Однакове ім'я дії в двох файлах — помилка компіляції.
Коло включень теж помилка: у повідомленні перелічено шлях. Байткод кожного файлу збирається окремо
і зшивається перед виконанням. «Файл → Відкрити теку» показує список <code>.слв</code> і <code>.слвб</code>.
Запуск іде від поточного файлу. Помилка з іншого файлу відкриває його і ставить курсор.
Перевірка щоразу знову читає включені файли з диска. Зміна такого файлу з’являється в діагностиці,
навіть якщо відкритий текст із <code>включити</code> не редагували.</p>

<a name="operators"></a><h2 id="operators">Оператори</h2>
<p>Від слабшого зв'язку до сильнішого:</p>
<ol>
<li><code>або</code></li>
<li><code>і</code></li>
<li><code>не</code> перед значенням</li>
<li>порівняння: <code>=</code> <code>==</code> <code>дорівнює</code>,
<code>!=</code> <code>&lt;&gt;</code> <code>не дорівнює</code>,
<code>&gt;</code> <code>більша за</code> <code>більше ніж</code>,
<code>&lt;</code> <code>менша за</code> <code>менше ніж</code>,
<code>&gt;=</code> <code>не менша за</code> <code>не менше ніж</code>,
<code>&lt;=</code> <code>не більша за</code> <code>не більше ніж</code></li>
<li><code>+</code> <code>додати</code> і <code>-</code> <code>відняти</code></li>
<li><code>*</code> <code>помножити на</code>, <code>/</code> <code>поділити на</code> і <code>%</code> <code>остача</code></li>
<li><code>**</code> — степінь, праворуч: <code>2 ** 3 ** 2</code> це <code>2 ** (3 ** 2)</code>, тобто 512</li>
</ol>
<p><code>квадратний-корінь</code> бере невід'ємне число.
<code>мінімум</code> і <code>максимум</code> порівнюють два числа.
<code>донизу</code> відкидає дробову частину в бік менших чисел, <code>догори</code> — у бік більших.
<code>пі</code> не має аргументів. <code>сіяти з 1.</code> задає початок випадкових чисел для цього запуску,
<code>випадкове з 1 та 6</code> дає ціле від першої межі до другої включно, а <code>випадкове</code> без аргументів — дробове від 0 до 1, не включаючи 1.
Шкільні функції від синуса до логарифма описані в розділі «Математика».</p>
<p>Перо належить запуску. <code>опустити перо.</code> і <code>підняти перо.</code> керують слідом.
<code>колір пера «синій».</code> приймає назву або <code>#rrggbb</code>.
<code>товщина пера 4.</code> задає додатну товщину лінії.
<code>полотно 400 на 400.</code> задає розмір один раз на верхньому рівні: перше число — ширина, друге — висота. Без цього речення полотно 640 на 480.
<code>уперед 80.</code>, <code>назад 40.</code>, <code>праворуч 90.</code> і <code>ліворуч 90.</code> рухають і повертають.
<code>додому.</code> ставить перо в центр напрямком угору, <code>очистити малюнок.</code> стирає картину і повертає перо додому.
Власне ім'я ховає цю дію. Понад 100 000 відрізків малюнок зупиняє виконання з «Малюнок завеликий.»</p>
<p>Унарний мінус слабший за степінь: <code>-2 ** 2</code> це <code>-(2 ** 2)</code>, тобто −4.
<code>2 ** -2</code> підносить до степеня −2. Мінус перед числом, іменем або дужкою є унарним.
Ділення на нуль і остача від ділення на нуль — помилка виконання. Результат, який не є скінченним числом, теж помилка.
Точне ціле, яке вже більше за звичайне число, описано в розділі «Математика».
Помилка всередині дії показує, звідки її викликали: спершу найближчий виклик, далі зовнішні.</p>
<p><code>+</code> між текстами або між текстом і іншим значенням з'єднує їх у текст.
Текст довший за 16 МіБ зупиняє виконання з «Текст завеликий для цієї дії.»
<code>%</code> — це остача, те саме, що дія <code>остача</code>.
Дужки <code>(</code> і <code>)</code> змінюють порядок, як у математиці.</p>
<pre>нехай площа це (ширина + поле) * висота.
якщо площа &gt;= 10 і не порожньо тоді
  написати площа.
кінець.</pre>
<p>На початку речення слово <code>додати</code> і знак <code>+</code> починають зміну списку, а не додавання.
Всередині виразу <code>+</code> додає.</p>

<a name="math"></a><h2 id="math">Математика</h2>
<p>Ці дії доступні в кожній програмі. Власна дія з тією самою назвою ховає вбудовану.</p>
<p>Кути <code>синус</code>, <code>косинус</code>, <code>тангенс</code> і <code>котангенс</code> вимірюють у градусах:
<code>синус 30</code> дає 0.5. Дія з одним аргументом приймає його після <code>з</code> або одразу.
<code>радіани</code> переводять градуси в радіани, <code>градуси</code> — радіани в градуси.
<code>градуси пі</code> дає 180. <code>арксинус</code>, <code>арккосинус</code>, <code>арктангенс</code>
і <code>арккотангенс</code> теж відповідають градусами.
Тангенс кута, у якого косинус дорівнює нулю, і котангенс кута, у якого синус дорівнює нулю, зупиняють програму.</p>
<p><code>е</code> — основа натурального логарифма, аргументів немає.
<code>експонента</code>, <code>натуральний-логарифм</code> і <code>десятковий-логарифм</code> мають один аргумент.
Логарифм і десятковий логарифм беруть додатне число.
<code>логарифм з числа та основи</code>: перший аргумент — число, другий — основа. Основа додатна і відмінна від 1.</p>
<p><code>корінь з числа та степеня</code>: перший аргумент — число, другий — цілий додатний степінь.
Парний степінь бере невід'ємне число, непарний бере і від'ємне.
<code>квадратний-корінь</code> лишається окремою дією з одним аргументом.
<code>округлити</code> з одним аргументом дає ціле, половина відходить від нуля.
Другий аргумент — кількість знаків після коми, від −12 до 12.
Від'ємне число округлює до десятків і далі: <code>округлити з 123 та -1</code> дає 120.</p>
<p><code>нсд</code> і <code>нск</code> беруть два цілі числа в межах звичайного числа. Знак відкидається.
НСД пари нулів і НСК з нулем зупиняють програму.
<code>факторіал</code>, <code>перестановки</code>, <code>комбінації</code>, <code>розміщення</code> і <code>нск</code>
дають точне ціле, навіть коли воно більше за звичайне число.
Аргумент кожної з цих дій має бути звичайним цілим. Великим може вийти результат.
Таке число додають, віднімають, множать і підносять до степеня з іншим цілим, ділять націло, беруть остачу і порівнюють.
Частка, яка не є цілим і вже не вміщується у звичайне число, зупиняє програму.
Від'ємний показник лишає звичайний дріб, доки обидва числа вміщуються у звичайне число.
Показник степеня понад 100000 і результат понад 200000 цифр теж зупиняють обчислення.
<code>синус</code>, <code>середнє</code> й інші дії звичайного числа приймають точне ціле, доки воно в це число вміщується.
Інакше програма зупиняється з «Число завелике для цієї дії.»
Аргумент факторіала й перестановок — ціле від 0; число понад 10000 зупиняє обчислення, щоб програма не зависала.
<code>комбінації з 5 та 2</code> і <code>розміщення з 5 та 2</code>: перший аргумент — скільки елементів є, другий — скільки з них беруть.
Другий від 0 до першого включно. Понад 100000 множників зупиняє обчислення.</p>
<p><code>знак</code> дає −1, 0 або 1. <code>гіпотенуза з катета та катета</code> бере два рівноправні катети.
<code>середнє</code> бере непорожній список чисел.
<code>відсоток з 80 та 20</code>: перший аргумент — число, другий — відсотки від нього, відповідь 16.
Два аргументи пишуть після <code>з</code> і розділяють <code>та</code> або комою.
Форма на кшталт <code>синуса з 30</code> знаходить ту саму дію.</p>

<a name="lists"></a><h2 id="lists">Списки</h2>
<pre>нехай числа це список з 1, 2 та 3.
написати елемент 1 у числах.
додати 4 до списку чисел.
прибрати 2 з списку чисел.
нехай елемент 2 у числах це 9.</pre>
<p>Номер елемента починається з одиниці. Перед списком або текстом <code>у</code> і <code>в</code> означають те саме.
Для тексту є окреме читання літери:
<code>літера 1 у імені</code>. Індекс має бути цілим числом в межах значення.
<code>підрядок з «Соловей» та 1 та 4</code>: спершу текст, потім початок і кінець, обидва краї входять.
<code>замінити з тексту та «а» та «б»</code>: спершу текст, потім що шукати, потім на що замінити.
<code>розділити з тексту та «,»</code>: спершу текст, потім роздільник; порожній роздільник — помилка.
<code>великими</code> і <code>малими</code> міняють регістр українських і латинських літер.
<code>починається з тексту та «Со»</code> і <code>закінчується з тексту та «ей»</code>: спершу текст, потім шуканий шматок. Відповідь — <code>так</code> або <code>ні</code>.
<code>нехай елемент номер у списку це значення.</code> записує елемент.
<code>нехай елемент це 4.</code> лишається оголошенням імені <code>елемент</code>.
Список не можна вкласти сам у себе, навіть через інший список або запис.
Понад 1 000 000 елементів програма зупиняється з «Список завеликий.»
Кілька імен можуть указувати на один список: зміна видна через кожне таке ім'я.
Внутрішній <code>список з</code> без дужок забирає подальші елементи собі.
Дужки лишають його одним елементом: <code>список з (список з 1) та 2</code>.</p>
<pre>дія парне з числа дає
    повернути (остача з числа та 2) = 0.
кінець.
дія менше з першого та другого дає
    повернути першого &lt; другого.
кінець.
нехай числа це список з 3, 1, 4 та 1.
нехай відібрані це відібрати числа дією парне.
нехай за-зростанням це впорядкувати числа дією менше.
написати числа.
написати відібрані.
написати за-зростанням.</pre>
<p><code>відібрати</code>, <code>впорядкувати</code> і <code>перетворити</code> будують новий список.
Список-джерело не змінюється. Дія з одним параметром отримує елемент, з двома — спершу елемент, потім його номер з одиниці.
Упорядкування завжди передає два значення і лишає рівні елементи в попередньому порядку.
Дія впорядкування має повернути <code>так</code> або <code>ні</code>.
<code>знайти дію парне у числах</code> дає перший підхожий елемент або <code>порожнє</code>,
<code>номер дії парне у числах</code> — його номер, <code>номер 4 у числах</code> — номер значення,
<code>містить 4 у числах</code> — <code>так</code> або <code>ні</code>.
<code>обернути</code>, <code>з'єднати</code> й <code>унікальні</code> теж дають новий список.
<code>скласти числа дією сума від 0</code> згортає список; без <code>від</code> початок — перший елемент,
а порожній список тоді є помилкою. <code>усі</code> і <code>якесь</code> відповідають <code>так</code> або <code>ні</code>.</p>

<a name="records"></a><h2 id="records">Записи</h2>
<pre>запис точка має
    дія зсунути з dx та dy дає
        нехай поле x у собі це поле x у собі + dx.
        нехай поле y у собі це поле y у собі + dy.
        повернути себе.
    кінець.
    дія показати дає
        повернути поле x у собі.
    кінець.
кінець.
нехай точка це запис з x 2 та y 5.
нехай а це точка.
нехай б це а.
зсунути у а з dx = 3 та dy = 4.
написати поле x у б.</pre>
<p>Шаблон і зразок із тим самим іменем працюють разом.
<code>запис точка має … кінець.</code> описує дії. Кілька дій пишуть в одному шаблоні
підряд: кожна починається з <code>дія</code> і закривається своїм <code>кінець.</code>
Останній <code>кінець.</code> закриває сам шаблон. Другий <code>запис точка має</code>
не додає дій до першого: шаблон із цим іменем уже оголошено.
Та сама назва дії в одному шаблоні вдруге теж є помилкою.
<code>нехай точка це запис з x 2 та y 5</code>
задає початкові поля, а не другу змінну. <code>нехай а це точка</code> створює новий запис:
зі зразком це <code>x 2</code> та <code>y 5</code>, без зразка поля, згадані в діях шаблону, є
<code>порожнє</code>. <code>точка з x 1</code> замінює названі поля і лишає решті значення зі зразка.
Кожне таке створення дає окремий запис. <code>нехай б це а</code> і далі бачить той самий запис.
Без шаблону <code>нехай точка це запис з …</code> лишається одним спільним записом без дій.
<code>себе</code> і <code>собі</code> у дії — це сам запис. Перед записом <code>у</code> і <code>в</code> означають те саме.
Назву поля, яку інакше прочитано б як дію, беруть у дужки: <code>запис з (кількість) 3</code>.
Запис не може містити сам себе.
Окремі слова розписано в розділі «Слова і дії».</p>

<a name="maps"></a><h2 id="maps">Словники</h2>
<pre>нехай оцінки це словник з «Олена» 12 та «Іван» 10.
написати значення «Олена» у оцінках.
нехай значення «Олена» у оцінках це 11.
прибрати «Іван» з словника оцінок.
написати ключі оцінок.
написати містить ключ «Олена» у оцінках.</pre>
<p>Порожній словник пишуть <code>словник</code> або <code>порожній словник</code>.
Ключ — скінченне число, текст, <code>так</code>, <code>ні</code> або <code>порожнє</code>.
Повтор ключа в літералі лишає останнє значення. Порядок ключів — порядок першої появи.
Перед словником <code>у</code> і <code>в</code> означають те саме.
Кілька імен можуть указувати на один словник: зміна видна через кожне таке ім'я.
Словник не можна вкласти сам у себе, навіть через список або запис.
Понад 1 000 000 ключів програма зупиняється з «Словник завеликий.»
<code>кількість</code> і <code>довжина</code> рахують ключі.
<code>містить ключ</code> перевіряє словник; <code>містить</code> без <code>ключ</code> лишається перевіркою списку.
Метод запису з назвою <code>значення</code> викликають як <code>значення у запис</code>, а не як читання словника.</p>

<a name="files"></a><h2 id="files">Файли і час</h2>
<p><code>прочитати файл з «нотатки.txt»</code> повертає вміст файлу текстом, доки файл не більший за 16 МіБ.
<code>записати з «нотатки.txt» та «рядок».</code> додає текст у кінець, доки файл після запису не більший за 16 МіБ.
Відносний шлях відлічується від теки програми. Шлях за її межами, зокрема через симлінк, зупиняє виконання.
<code>зараз</code> повертає поточний час текстом <code>РРРР-ММ-ДД ГГ:ХХ:СС</code>.</p>

)html");
    html += helpCatalogHtml();
    html += QString::fromUtf8(R"html(
<a name="editor"></a><h2 id="editor">Редактор</h2>
<p>Редактор підсвічує службові слова, знаки операторів, текст, коментарі, числа
і латинські літери в іменах. Хвилясте підкреслення показує діагностику.
Список помилок ставить курсор на відповідне місце. Помилка з іншого файлу відкриває його.
<code>F12</code> переходить до оголошення імені під курсором.
<code>Ctrl+F</code> шукає, <code>Ctrl+H</code> замінює, <code>Ctrl+Shift+I</code> вирівнює відступи й пробіли між словами,
не змінюючи написання імен і не переписуючи знак на слово.
Ширину рівня задає «Налаштування → Відступи»: пробіли або таб, від 1 до 16 пробілів. Типово чотири пробіли.
Enter ставить новий рядок на рівень блоку. Tab додає рівень, Shift+Tab забирає.
<code>кінець</code> і <code>інакше</code> на початку рядка зсуваються ліворуч на свій рівень.
Пробіли не задають блок: його закриває <code>кінець.</code></p>
<p>«Файл → Приклади» відкриває добірку програм: гру «Підземелля», привітання і побутові задачі,
арифметику, математику, квадратне рівняння, метод Гауса, логіку, цикли, дії, фігури,
кілька файлів, списки, записи, словники, відбір, текст, введення і черепаху.
«Файл → Відкрити теку» показує файли <code>.слв</code> і <code>.слвб</code> обраної теки списком біля тексту.
Щойно відкритий приклад або файл ще не є зміненим текстом.</p>
<p>Кожен відкритий файл має свою вкладку. «Виконання → Зібрати» спочатку записує <code>.слвб</code>:
поруч зі збереженим джерелом або, якщо джерело ще без файлу, у теку, яку ви оберете. Потім відкриває його вкладкою.
У вкладці зібраного файлу показано розбір. Довгий текст у розборі скорочено; наведення миші показує рядок цілком.
«Запустити» виконує зібрані байти, а не текст розбору. Файл без шаблонів запису, якщо стиснення його зменшує, записано версією 2 і розгорнуто під час відкриття.
Версія 1 без стиснення теж відкривається.
Якщо у програмі є шаблон запису, файл має версію 3.
Незжатий файл і файл із шаблонами запису більші за 64 МіБ програма відхиляє як пошкоджені.
Іншу версію програма відхиляє текстом і не виконує.
Поки у вкладці джерело <code>.слв</code>, «Запустити» виконує саме цей текст.
Зібраний файл не форматується і не зберігається як джерело.
«Налагодити» працює і для нього, якщо в байтах збережено позиції джерела: пауза, крок, крок усередину і зупинка ті самі.
Якщо позицій немає, програма повідомляє про це і не починає виконання.</p>
<a name="lsp"></a><h2 id="lsp">Мовний сервер</h2>
<p>Це вікно сервер не запускає. Підсвітка, список помилок, доповнення, <code>F12</code> і вирівнювання
тут ідуть напряму з рушія. <code>nightingale-lsp</code> — окрема команда для іншого редактора,
який розуміє протокол LSP: її вказують у його налаштуваннях, і вона сама не вмикається.
Сервер говорить через стандартні потоки і кличе той самий рушій, що це вікно й команда.
Той редактор отримує діагностики, доповнення, перехід до оголошення, підказку при наведенні
й вирівнювання тексту. Пауза перед перевіркою — 350 мс; старіший результат не затирає новіший.
Налагодження лишається в цьому вікні.</p>
<pre>нехай відповідь це 42.
написати відповідь.</pre>
<p>Позиції в протоколі рахуються в одиницях UTF-16 від нуля. Діагностика з <code>включити</code> лишається
у файлі, де її знайдено. Сервер знову читає включені файли з диска під час кожної перевірки,
тому зміна на диску видна без нового <code>didChange</code> відкритого буфера.
Відступи форматування беруться з <code>tabSize</code> і <code>insertSpaces</code>.</p>

<p>Поле «Введення» під виводом є потоком <code>прочитати</code>.
Рядки, вписані до запуску, читаються спочатку; далі програма чекає, і Enter надсилає наступний рядок.
<code>F1</code> або «Довідка → Довідка за словом» відкриває цей текст на темі слова чи знака під курсором.
«Довідка → Зміст довідки» відкриває початок. Поле над змістом фільтрує теми; Enter шукає ту саму фразу на сторінці.
«Довідка → Про програму» показує версію і ліцензію.</p>

<a name="completion"></a><h2 id="completion">Доповнення</h2>
<p>Список доповнення відкривається, коли ви набираєте початок імені або службового слова,
і показує лише рядки з цим початком. Пробіл список не відкриває.
<code>Ctrl+Пробіл</code> відкриває доповнення в місці курсора, навіть якщо префікс порожній.
У тексті в лапках і в коментарі список не з'являється.
Вибір дії вставляє її ім'я; параметри в рядку списку показано так, як їх оголошено.</p>

<a name="debug"></a><h2 id="debug">Налагодження</h2>
<p>«Налагодити» запускає програму і зупиняється на точках у жолобі номерів рядків.
Поки виконання стоїть, поточний рядок підсвічено на всю ширину, а курсор переходить на нього.
У панелі видно глобальні й локальні значення та стек викликів.
<code>F5</code> продовжує, <code>F10</code> іде до наступного речення на тій самій глибині,
<code>F11</code> заходить у дію. Підсвітка зникає, коли запуск завершено або зупинено.
Той самий режим у команді: <code>nightingale --налагоджувати файл.слв --точка 12</code>
або <code>nightingale --налагоджувати файл.слвб</code>, коли зібраний файл має позиції джерела.
У паузі запрошення <code>налагоджувач&gt;</code> приймає <code>продовжити</code>, <code>крок</code>,
<code>усередину</code>, <code>зупинити</code>, <code>де</code>, <code>змінні</code>, <code>стек</code>,
<code>точки</code>, <code>точка N</code>, <code>прибрати N</code> і <code>до N</code>.
<code>допомога</code> друкує цей список. Порожній рядок повторює останній рух.
У терміналі стрілки гортають історію команд, а Tab доповнює команду.
Діалог без аргументів так само пам'ятає рядки й доповнює слова мови; <code>допомога</code> там показує підказку діалогу.</p>
)html");
    return html;
  }

  QLineEdit *search_ = nullptr;
  QTreeWidget *toc_ = nullptr;
  QTextBrowser *browser_ = nullptr;
  QString currentTopic_;
  std::vector<QString> examples_;
  QString pageColor_ = QStringLiteral("#ffffff");
  QString inkColor_ = QStringLiteral("#23262a");
  QString codeColor_ = QStringLiteral("#f8fafc");
  QString linkColor_ = QStringLiteral("#1d4ed8");
  QString keywordColor_ = QStringLiteral("#1d4ed8");
  QString stringColor_ = QStringLiteral("#047857");
  QString commentColor_ = QStringLiteral("#6b7280");
  QString numberColor_ = QStringLiteral("#c2410c");
  bool keywordBold_ = true;
  bool keywordUnderline_ = false;
  bool commentItalic_ = true;
};
