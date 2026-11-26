#pragma once

#include <QDialog>
#include <QHash>
#include <QLineEdit>
#include <QSplitter>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <utility>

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
    browser_->setHtml(helpHtml());
    connect(browser_, &QTextBrowser::anchorClicked, this,
            [this](const QUrl &url) { showAnchor(url.fragment()); });

    addTopic(nullptr, QStringLiteral("Зміст"), QStringLiteral("contents"));
    auto *language = addTopic(nullptr, QStringLiteral("Мова"), QStringLiteral("language"));
    addTopic(language, QStringLiteral("Імена"), QStringLiteral("names"));
    addTopic(language, QStringLiteral("Значення"), QStringLiteral("types"));
    addTopic(language, QStringLiteral("Речення"), QStringLiteral("statements"));
    addTopic(language, QStringLiteral("нехай"), QStringLiteral("let"));
    addTopic(language, QStringLiteral("якщо"), QStringLiteral("if"));
    addTopic(language, QStringLiteral("Цикли"), QStringLiteral("loops"));
    addTopic(language, QStringLiteral("написати"), QStringLiteral("print"));
    addTopic(language, QStringLiteral("прочитати"), QStringLiteral("read"));
    addTopic(language, QStringLiteral("Дії"), QStringLiteral("actions"));
    addTopic(language, QStringLiteral("Кілька файлів"), QStringLiteral("include"));
    addTopic(language, QStringLiteral("Оператори"), QStringLiteral("operators"));
    addTopic(language, QStringLiteral("Списки"), QStringLiteral("lists"));
    addTopic(language, QStringLiteral("Записи"), QStringLiteral("records"));
    addTopic(language, QStringLiteral("Файли і час"), QStringLiteral("files"));
    auto *editor = addTopic(nullptr, QStringLiteral("Редактор"), QStringLiteral("editor"));
    addTopic(editor, QStringLiteral("Доповнення"), QStringLiteral("completion"));
    addTopic(editor, QStringLiteral("Налагодження"), QStringLiteral("debug"));
    toc_->expandAll();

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
      {QStringLiteral("корінь"), QStringLiteral("operators")},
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
    };
    if (word.isEmpty()) {
      return QStringLiteral("contents");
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

  [[nodiscard]] static QString helpHtml() {
    return QString::fromUtf8(R"html(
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
Імена, які вже оголошено, можна вживати у відмінках: рушій зіставляє їх за словником Hunspell,
якщо словник підключено. Нове ім'я в <code>нехай</code> і в параметрах дії записується так, як ви його написали.</p>

<a name="names"></a><h2 id="names">Імена</h2>
<p>Ім'я — це слово з українських або латинських літер, цифр і апострофа.
Дефіс усередині слова теж є частиною імені: <code>шлях-файла</code> — одне ім'я.
Щоб відняти одне ім'я від іншого, поставте пробіли: <code>ширина - висота</code>.
Після числа знак мінуса можна писати й без пробілу: <code>10-3</code>.</p>
<p>Слова <code>елемент</code>, <code>прибрати</code>, <code>далі</code>, <code>зупинити</code>
й <code>порожнє</code> можуть бути іменами. Якщо таке ім'я вже видиме, воно перемагає службове значення.
Тоді цикл керується реченнями <code>далі цикл.</code> і <code>зупинити цикл.</code>,
а порожнє значення пишуть як <code>порожнє значення</code>.</p>
<p>Ім'я, оголошене в дії, не видно зовні. Лічильник <code>для</code> видимий лише в тілі цього циклу.
Нове <code>нехай</code> з тим самим ключем замінює попереднє значення, а не створює другу змінну.
Поки обчислюється права частина <code>нехай</code>, нове ім'я ще не видиме:
<code>нехай x це x</code> для ще не оголошеного <code>x</code> є помилкою.</p>

<a name="types"></a><h2 id="types">Значення</h2>
<p>Є число, текст, логічне значення <code>так</code> або <code>ні</code>, список, запис і порожнє значення.
Десятковий дріб пишуть крапкою або комою без пробілу:
<code>нехай частка це 3.5.</code> і <code>нехай частка це 3,5.</code>
Обидва записи — це число 3.5, а крапка після нього закінчує речення.
Кома з пробілом лишається роздільником аргументів: <code>написати 1, 2.</code>
Текст беруть у «лапки» або в звичайні подвійні лапки. У подвійних лапках
<code>\n</code> — новий рядок, <code>\\</code> — зворотна скісна, <code>\"</code> — лапка.
У «лапках» символи лишаються як є.</p>
<p><code>текст значення</code> показує значення так само, як <code>написати</code>.
<code>число «42»</code> читає цілий текст як число і відхиляє зайві символи.
Істина для <code>і</code>, <code>або</code> та <code>не</code> — це не порожнє значення,
не <code>ні</code>, не нуль і не порожній текст.</p>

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
<p><code>інакше</code> можна не писати. Умова може бути порівнянням, іменем або будь-яким виразом.</p>

<a name="loops"></a><h2 id="loops">Цикли</h2>
<pre>поки залишок &gt; 0
  нехай залишок це залишок - 1.
кінець.

для кожного номера від 1 до 3
  написати номер.
кінець.</pre>
<p>Межі <code>для</code> включні: від 1 до 3 виконується тричі. Лічильник отримує наступне ціле на кожному оберті.
<code>далі.</code> переходить до наступного оберту, <code>зупинити.</code> виходить із найближчого циклу.
Усередині циклу інший цикл із тим самим ім'ям лічильника тимчасово ховає зовнішній лічильник.</p>

<a name="print"></a><h2 id="print">написати</h2>
<p><code>написати вираз.</code> друкує значення і переводить рядок.
Кілька значень підряд не з'єднуються комами: для цього є <code>+</code> між текстами.
Число і текст через <code>+</code> склеюються в текст.</p>

<a name="read"></a><h2 id="read">прочитати</h2>
<p><code>прочитати</code> бере один рядок із потоку введення. У редакторі цей потік — поле «Введення» під виводом.
Порожнє поле і кінець потоку дають порожній текст. Див. також режим у <a href="#let">нехай</a>.</p>
<p><code>прочитати файл з «шлях»</code> повертає весь текст файлу.
Шлях може стояти і одразу після слів: <code>прочитати файл «шлях»</code>.
<code>записати з «шлях» та «текст»</code> додає текст у кінець файлу.</p>

<a name="actions"></a><h2 id="actions">Дії</h2>
<pre>дія площа з шириною та висотою дає
  повернути ширина * висота.
кінець.

нехай поле це площа з 6 та 7.
нехай інше це площа з висотою = 7 та шириною = 6.</pre>
<p>Параметри перелічують після <code>з</code> і розділяють <code>та</code> або комою.
Виклик пише аргументи через кому або <code>а також</code>.
Іменований аргумент пише ім'я параметра, знак <code>=</code> і значення.
У такому виклику іменовані всі аргументи, тож їхній порядок може бути будь-яким.
Ім'я зіставляється з параметром тими самими правилами, що й у тексті дії.
Невідоме ім'я, повторення і пропущений параметр — помилка компіляції.
У дужках <code>=</code> лишається порівнянням: <code>(ширина = 6)</code>.
<code>повернути вираз.</code> завершує дію і лишає значення виклику.
Дія без <code>повернути</code> дає порожнє значення.
Дію можна оголосити нижче за виклик у тому самому тексті.</p>
<p>Вбудовані дії: <code>кількість</code> і <code>довжина</code> для списку, тексту й запису;
<code>текст</code>; <code>число</code>; <code>округлити</code>; <code>остача</code>;
<code>модуль</code>; <code>корінь</code> і <code>квадратний-корінь</code>;
<code>мінімум</code>; <code>максимум</code>; <code>донизу</code>; <code>догори</code>;
<code>пі</code>; <code>сіяти</code>; <code>випадкове</code>;
<code>прочитати файл</code>; <code>записати</code>; <code>зараз</code>.</p>

<a name="include"></a><h2 id="include">Кілька файлів</h2>
<pre>включити «фігури.слв».

написати площа з 3 та 4.</pre>
<p>Шлях у реченні <code>включити</code> відлічується від файлу, у якому це речення написане.
У діалозі команди, коли тексту ще не збережено, шлях відлічується від поточної теки.
Імена й дії включеного файлу видно далі по тексту. Однакове ім'я дії в двох файлах — помилка компіляції.
Коло включень теж помилка: у повідомленні перелічено шлях. Байткод кожного файлу збирається окремо
і зшивається перед виконанням. «Файл → Відкрити теку» показує список <code>.слв</code> і <code>.слвб</code>.
Запуск іде від поточного файлу. Помилка з іншого файлу відкриває його і ставить курсор.</p>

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
<p><code>квадратний-корінь</code> і коротша назва <code>корінь</code> беруть невід'ємне число.
<code>мінімум</code> і <code>максимум</code> порівнюють два числа.
<code>донизу</code> відкидає дробову частину в бік менших чисел, <code>догори</code> — у бік більших.
<code>пі</code> не має аргументів. <code>сіяти з 1.</code> задає початок випадкових чисел для цього запуску,
<code>випадкове з 1 та 6</code> дає ціле від першої межі до другої включно, а <code>випадкове</code> без аргументів — дробове від 0 до 1, не включаючи 1.</p>
<p>Унарний мінус слабший за степінь: <code>-2 ** 2</code> це <code>-(2 ** 2)</code>, тобто −4.
<code>2 ** -2</code> підносить до степеня −2. Мінус перед числом, іменем або дужкою є унарним.
Ділення на нуль і остача від ділення на нуль — помилка виконання. Результат, який не є скінченним числом, теж помилка.</p>
<p><code>+</code> між текстами або між текстом і іншим значенням з'єднує їх у текст.
<code>%</code> — це остача, те саме, що дія <code>остача</code>.
Дужки <code>(</code> і <code>)</code> змінюють порядок, як у математиці.</p>
<pre>нехай площа це (ширина + поле) * висота.
якщо площа &gt;= 10 і не порожньо тоді
  написати площа.
кінець.</pre>
<p>На початку речення слово <code>додати</code> і знак <code>+</code> починають зміну списку, а не додавання.
Всередині виразу <code>+</code> додає.</p>

<a name="lists"></a><h2 id="lists">Списки</h2>
<pre>нехай числа це список з 1, 2 та 3.
написати елемент 1 у числах.
додати 4 до списку чисел.
прибрати 2 з списку чисел.
нехай елемент 2 у числах це 9.</pre>
<p>Номер елемента починається з одиниці. Для тексту є окреме читання літери:
<code>літера 1 у імені</code>. Індекс має бути цілим числом в межах значення.
<code>нехай елемент номер у списку це значення.</code> записує елемент.
<code>нехай елемент це 4.</code> лишається оголошенням імені <code>елемент</code>.
Список не можна вкласти сам у себе, навіть через інший список або запис.
Кілька імен можуть указувати на один список: зміна видна через кожне таке ім'я.</p>

<a name="records"></a><h2 id="records">Записи</h2>
<pre>нехай точка це запис з x 1 та y 2.
написати поле x у точка.</pre>
<p>Запис зберігає іменовані поля. Поле читають реченням <code>поле ім'я у запису</code>.
Запис не є класом і не має методів.</p>

<a name="files"></a><h2 id="files">Файли і час</h2>
<p><code>прочитати файл з «нотатки.txt»</code> повертає вміст файлу текстом.
<code>записати з «нотатки.txt» та «рядок».</code> додає текст у кінець.
<code>зараз</code> повертає поточний час текстом <code>РРРР-ММ-ДД ГГ:ХХ:СС</code>.</p>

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
<p>«Файл → Приклади» відкриває добірку програм: арифметику, квадратне рівняння, метод Гауса,
логіку, цикли, дії, фігури,
програму з <code>включити</code>, списки, записи, текст і введення.
«Файл → Відкрити теку» показує файли <code>.слв</code> і <code>.слвб</code> обраної теки списком біля тексту.
Щойно відкритий приклад або файл ще не є зміненим текстом.</p>
<p>Кожен відкритий файл має свою вкладку. «Виконання → Зібрати» спочатку записує <code>.слвб</code>:
поруч зі збереженим джерелом або, якщо джерело ще без файлу, у теку, яку ви оберете. Потім відкриває його вкладкою.
У вкладці зібраного файлу показано розбір. Довгий текст у розборі скорочено; наведення миші показує рядок цілком.
«Запустити» виконує зібрані байти, а не текст розбору. Якщо стиснення зменшує файл,
його записано версією 2 і розгорнуто під час відкриття. Версія 1 без стиснення теж відкривається.
Чужу версію програма відхиляє текстом і не виконує.
Поки у вкладці джерело <code>.слв</code>, «Запустити» виконує саме цей текст.
Зібраний файл не форматується, не зберігається як джерело і не налагоджується.</p>
<p>Поле «Введення» під виводом є потоком <code>прочитати</code>.
<code>F1</code> або «Довідка → Довідка за словом» відкриває цей текст на темі слова чи знака під курсором.
«Довідка → Зміст довідки» відкриває початок. Поле над змістом фільтрує теми; Enter шукає ту саму фразу на сторінці.</p>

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
Той самий режим у команді: <code>nightingale --налагоджувати файл.слв --точка 12</code>,
далі слова <code>продовжити</code>, <code>крок</code>, <code>усередину</code> або <code>зупинити</code>.</p>
)html");
  }

  QLineEdit *search_ = nullptr;
  QTreeWidget *toc_ = nullptr;
  QTextBrowser *browser_ = nullptr;
  QString currentTopic_;
};
