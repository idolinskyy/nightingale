#pragma once

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

struct SyntaxHighlightSettings {
  QColor keyword = QColor(29, 78, 216);
  QColor string = QColor(4, 120, 87);
  QColor comment = QColor(107, 114, 128);
  QColor number = QColor(194, 65, 12);
  QColor latin = QColor(136, 88, 0);
  bool keywordBold = true;
  bool stringItalic = false;
  bool commentItalic = true;
  bool keywordUnderline = false;
};

struct WindowThemeSettings {
  QColor window = QColor(245, 246, 248);
  QColor base = QColor(255, 255, 255);
  QColor text = QColor(35, 38, 42);
  QColor button = QColor(248, 249, 251);
  QColor highlight = QColor(45, 120, 180);
  QColor highlightText = QColor(255, 255, 255);
};

[[nodiscard]] inline double contrastRatio(const QColor &first, const QColor &second) {
  const auto channel = [](double value) {
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
  };
  const auto luminance = [&](const QColor &color) {
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) +
           0.0722 * channel(color.blueF());
  };
  const double left = luminance(first);
  const double right = luminance(second);
  const double lighter = std::max(left, right);
  const double darker = std::min(left, right);
  return (lighter + 0.05) / (darker + 0.05);
}

[[nodiscard]] inline QColor readableOn(const QColor &foreground, const QColor &background,
                                       double minimum = 4.5) {
  if (!foreground.isValid() || !background.isValid() ||
      contrastRatio(foreground, background) >= minimum) {
    return foreground;
  }
  int hue = 0;
  int saturation = 0;
  int lightness = 0;
  int alpha = 255;
  foreground.getHsl(&hue, &saturation, &lightness, &alpha);
  if (hue < 0) {
    hue = 0;
  }
  const bool towardWhite = background.lightness() < 128;
  int low = towardWhite ? lightness : 0;
  int high = towardWhite ? 255 : lightness;
  int best = towardWhite ? 255 : 0;
  while (low <= high) {
    const int mid = (low + high) / 2;
    QColor candidate;
    candidate.setHsl(hue, saturation, mid, alpha);
    if (contrastRatio(candidate, background) >= minimum) {
      best = mid;
      if (towardWhite) {
        high = mid - 1;
      } else {
        low = mid + 1;
      }
    } else if (towardWhite) {
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  QColor result;
  result.setHsl(hue, saturation, best, alpha);
  if (contrastRatio(result, background) < minimum) {
    return towardWhite ? QColor(245, 246, 248) : QColor(20, 22, 26);
  }
  return result;
}

[[nodiscard]] inline QColor inkOn(const QColor &background, const QColor &preferred,
                                  double minimum = 4.5) {
  if (contrastRatio(preferred, background) >= minimum) {
    return preferred;
  }
  const QColor light(245, 246, 248);
  const QColor dark(20, 22, 26);
  return contrastRatio(light, background) >= contrastRatio(dark, background) ? light : dark;
}

[[nodiscard]] inline QColor mixColors(const QColor &from, const QColor &to, int percent) {
  const int rest = 100 - percent;
  return QColor((from.red() * rest + to.red() * percent) / 100,
                (from.green() * rest + to.green() * percent) / 100,
                (from.blue() * rest + to.blue() * percent) / 100);
}

[[nodiscard]] inline QColor mutedOn(const QColor &background, const QColor &ink,
                                    double minimum = 4.5) {
  const QColor blended((ink.red() * 2 + background.red()) / 3,
                       (ink.green() * 2 + background.green()) / 3,
                       (ink.blue() * 2 + background.blue()) / 3);
  return readableOn(blended, background, minimum);
}

[[nodiscard]] inline QColor codeSurface(const QColor &base) {
  if (base.lightness() >= 200) {
    return QColor(248, 250, 252);
  }
  return mixColors(base, QColor(255, 255, 255), base.lightness() < 128 ? 8 : 6);
}

[[nodiscard]] inline QColor debugBand(const QColor &base) {
  if (base.lightness() >= 128) {
    return mixColors(base, QColor(255, 196, 80), 14);
  }
  return mixColors(base, QColor(186, 122, 36), 30);
}

[[nodiscard]] inline QColor currentLineBand(const QColor &base) {
  if (base.lightness() >= 128) {
    return mixColors(base, QColor(15, 23, 42), 5);
  }
  return mixColors(base, QColor(248, 250, 252), 7);
}

[[nodiscard]] inline QColor matchBand(const QColor &base) {
  if (base.lightness() >= 128) {
    return mixColors(base, QColor(14, 116, 144), 22);
  }
  return mixColors(base, QColor(103, 232, 249), 28);
}

[[nodiscard]] inline QColor debugAccent(const QColor &base) {
  return base.lightness() >= 128 ? QColor(146, 84, 0) : QColor(212, 150, 52);
}

struct SelectionColors {
  QColor background;
  QColor text;
};

[[nodiscard]] inline SelectionColors readableSelection(QColor background, QColor text) {
  const auto passes = [](const QColor &ink, const QColor &paper) {
    return contrastRatio(ink, paper) >= 4.5;
  };
  if (passes(text, background)) {
    return {background, text};
  }
  const QColor light(255, 255, 255);
  const QColor dark(20, 22, 26);
  if (passes(light, background)) {
    return {background, light};
  }
  if (passes(dark, background)) {
    return {background, dark};
  }
  int hue = 0;
  int saturation = 0;
  int lightness = 0;
  int alpha = 255;
  background.getHsl(&hue, &saturation, &lightness, &alpha);
  if (hue < 0) {
    hue = 0;
  }
  for (int value = lightness; value >= 0; --value) {
    QColor paper;
    paper.setHsl(hue, saturation, value, alpha);
    if (passes(light, paper)) {
      return {paper, light};
    }
  }
  for (int value = lightness; value <= 255; ++value) {
    QColor paper;
    paper.setHsl(hue, saturation, value, alpha);
    if (passes(dark, paper)) {
      return {paper, dark};
    }
  }
  return {QColor(0, 70, 150), light};
}

[[nodiscard]] inline SyntaxHighlightSettings darkSyntaxPreset() {
  return {QColor(100, 180, 255),
          QColor(120, 220, 170),
          QColor(170, 175, 185),
          QColor(255, 180, 90),
          QColor(255, 210, 90),
          true,
          false,
          true,
          false};
}

[[nodiscard]] inline SyntaxHighlightSettings contrastSyntaxPreset() {
  return {QColor(0, 100, 255),
          QColor(0, 110, 70),
          QColor(80, 80, 80),
          QColor(180, 50, 0),
          QColor(120, 75, 0),
          true,
          false,
          false,
          false};
}

[[nodiscard]] inline WindowThemeSettings darkThemePreset() {
  return {QColor(35, 38, 42), QColor(30, 32, 36),   QColor(235, 238, 242),
          QColor(55, 58, 62), QColor(46, 109, 189), QColor(255, 255, 255)};
}

[[nodiscard]] inline WindowThemeSettings contrastThemePreset() {
  return {QColor(255, 255, 255), QColor(255, 255, 255), QColor(0, 0, 0),
          QColor(255, 255, 255), QColor(0, 90, 180),    QColor(255, 255, 255)};
}

[[nodiscard]] inline WindowThemeSettings legacyContrastTheme() {
  return {QColor(0, 0, 0),       QColor(255, 255, 255), QColor(0, 0, 0),
          QColor(255, 255, 255), QColor(0, 90, 180),    QColor(255, 255, 255)};
}

[[nodiscard]] inline QPalette paletteForTheme(const WindowThemeSettings &theme,
                                              QPalette palette = QPalette()) {
  const QColor text = inkOn(theme.base, theme.text);
  const QColor windowText = inkOn(theme.window, theme.text);
  const QColor buttonText = inkOn(theme.button, theme.text);
  const SelectionColors selection = readableSelection(theme.highlight, theme.highlightText);
  const QColor link = readableOn(QColor(29, 78, 216), theme.base);
  const bool stark = theme.text.lightness() < 16 && theme.base.lightness() > 250 &&
                     theme.window.lightness() > 250 && theme.button.lightness() > 250;
  const QColor edge = stark ? mixColors(theme.button, text, 42) : theme.button.darker(130);
  palette.setColor(QPalette::Window, theme.window);
  palette.setColor(QPalette::Base, theme.base);
  palette.setColor(QPalette::Text, text);
  palette.setColor(QPalette::WindowText, windowText);
  palette.setColor(QPalette::Button, theme.button);
  palette.setColor(QPalette::ButtonText, buttonText);
  palette.setColor(QPalette::Highlight, selection.background);
  palette.setColor(QPalette::HighlightedText, selection.text);
  palette.setColor(QPalette::PlaceholderText, mutedOn(theme.base, text));
  palette.setColor(QPalette::AlternateBase,
                   stark ? mixColors(theme.base, text, 7) : theme.base.lighter(108));
  palette.setColor(QPalette::BrightText, windowText);
  palette.setColor(QPalette::ToolTipBase, theme.window);
  palette.setColor(QPalette::ToolTipText, windowText);
  palette.setColor(QPalette::Link, link);
  palette.setColor(QPalette::LinkVisited, link);
  palette.setColor(QPalette::Light, stark ? theme.button : theme.button.lighter(110));
  palette.setColor(QPalette::Midlight, stark ? theme.button : theme.button.lighter(105));
  palette.setColor(QPalette::Mid, stark ? edge : theme.button.darker(110));
  palette.setColor(QPalette::Dark, edge);
  palette.setColor(QPalette::Shadow, stark ? text : theme.button.darker(150));
  palette.setColor(QPalette::Disabled, QPalette::Text, mutedOn(theme.base, text, 3.0));
  palette.setColor(QPalette::Disabled, QPalette::WindowText,
                   mutedOn(theme.window, windowText, 3.0));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                   mutedOn(theme.button, buttonText, 3.0));
  return palette;
}

[[nodiscard]] inline QString chromeStyleSheet() {
  return QStringLiteral(
    "QMenuBar { background-color: palette(window); color: palette(window-text); }"
    "QMenuBar::item { background: transparent; color: palette(window-text); padding: 4px 8px; }"
    "QMenuBar::item:selected { background: palette(highlight); color: palette(highlighted-text); }"
    "QMenuBar::item:disabled { color: palette(disabled, window-text); }"
    "QMenu { background-color: palette(base); color: palette(text); border: 1px solid "
    "palette(mid); }"
    "QMenu::item { background: transparent; color: palette(text); padding: 4px 16px; }"
    "QMenu::item:selected { background-color: palette(highlight); color: "
    "palette(highlighted-text); }"
    "QMenu::item:disabled { color: palette(disabled, text); }"
    "QToolBar { background-color: palette(window); border: none; spacing: 4px; }"
    "QToolButton { background: transparent; color: palette(window-text); padding: 4px; }"
    "QToolButton:hover, QToolButton:pressed { background: palette(mid); }"
    "QStatusBar { background: palette(window); color: palette(window-text); }"
    "QStatusBar QLabel { background: transparent; color: palette(window-text); }"
    "QDialog QTabWidget::pane { background-color: palette(base); }"
    "QDialog QTabWidget > QStackedWidget > QWidget { background-color: palette(base); color: "
    "palette(text); }"
    "QDialog QLabel, QDialog QCheckBox, QDialog QRadioButton { color: palette(text); }"
    "QMessageBox { background-color: palette(base); color: palette(text); }");
}

[[nodiscard]] inline QString chromeStyleSheetFor(const QPalette &palette) {
  const auto weak = [](const QColor &ink, const QColor &paper) {
    return contrastRatio(ink, paper) < 4.5;
  };
  const QColor windowText = palette.color(QPalette::WindowText);
  const QColor text = palette.color(QPalette::Text);
  const QColor buttonText = palette.color(QPalette::ButtonText);
  const bool split = weak(windowText, palette.color(QPalette::Button)) ||
                     weak(windowText, palette.color(QPalette::Base)) ||
                     weak(text, palette.color(QPalette::Window)) ||
                     weak(buttonText, palette.color(QPalette::Window)) ||
                     weak(text, palette.color(QPalette::Button));
  return split ? chromeStyleSheet() : QString();
}

[[nodiscard]] inline QFont defaultEditorFont() {
  QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  font.setPointSize(12);
  font.setStyleHint(QFont::Monospace);
  return font;
}

[[nodiscard]] inline QFont loadEditorFont(const QSettings &settings) {
  QFont font = defaultEditorFont();
  const QString family = settings.value(QStringLiteral("editor/fontFamily")).toString();
  if (!family.trimmed().isEmpty()) {
    font.setFamily(family);
  }
  bool valid = false;
  const int size = settings.value(QStringLiteral("editor/fontSize")).toInt(&valid);
  if (valid && size >= 6 && size <= 72) {
    font.setPointSize(size);
  }
  return font;
}

inline bool saveEditorFont(QSettings &settings, const QFont &font) {
  settings.setValue(QStringLiteral("editor/fontFamily"), font.family());
  settings.setValue(QStringLiteral("editor/fontSize"), font.pointSize());
  settings.sync();
  return settings.status() == QSettings::NoError;
}

struct IndentSettings {
  bool tabs = false;
  int spaces = 4;
};

[[nodiscard]] inline IndentSettings loadIndentSettings(const QSettings &settings) {
  IndentSettings value;
  value.tabs = settings.value(QStringLiteral("editor/indentTabs"), false).toBool();
  bool valid = false;
  const int spaces = settings.value(QStringLiteral("editor/indentSpaces"), 4).toInt(&valid);
  if (valid && spaces >= 1 && spaces <= 16) {
    value.spaces = spaces;
  }
  return value;
}

inline bool saveIndentSettings(QSettings &settings, const IndentSettings &value) {
  settings.setValue(QStringLiteral("editor/indentTabs"), value.tabs);
  settings.setValue(QStringLiteral("editor/indentSpaces"), std::clamp(value.spaces, 1, 16));
  settings.sync();
  return settings.status() == QSettings::NoError;
}

inline SyntaxHighlightSettings loadSyntaxHighlightSettings(const QSettings &settings) {
  SyntaxHighlightSettings value;
  value.keyword = settings.value("highlight/keyword", value.keyword).value<QColor>();
  value.string = settings.value("highlight/string", value.string).value<QColor>();
  value.comment = settings.value("highlight/comment", value.comment).value<QColor>();
  value.number = settings.value("highlight/number", value.number).value<QColor>();
  value.latin = settings.value("highlight/latin", value.latin).value<QColor>();
  value.keywordBold = settings.value("highlight/keywordBold", true).toBool();
  value.stringItalic = settings.value("highlight/stringItalic", false).toBool();
  value.commentItalic = settings.value("highlight/commentItalic", true).toBool();
  value.keywordUnderline = settings.value("highlight/keywordUnderline", false).toBool();
  return value;
}

inline void saveSyntaxHighlightSettings(QSettings &settings, const SyntaxHighlightSettings &value) {
  settings.setValue("highlight/keyword", value.keyword);
  settings.setValue("highlight/string", value.string);
  settings.setValue("highlight/comment", value.comment);
  settings.setValue("highlight/number", value.number);
  settings.setValue("highlight/latin", value.latin);
  settings.setValue("highlight/keywordBold", value.keywordBold);
  settings.setValue("highlight/stringItalic", value.stringItalic);
  settings.setValue("highlight/commentItalic", value.commentItalic);
  settings.setValue("highlight/keywordUnderline", value.keywordUnderline);
}

inline WindowThemeSettings loadWindowThemeSettings(const QSettings &settings) {
  WindowThemeSettings value;
  value.window = settings.value("theme/window", value.window).value<QColor>();
  value.base = settings.value("theme/base", value.base).value<QColor>();
  value.text = settings.value("theme/text", value.text).value<QColor>();
  value.button = settings.value("theme/button", value.button).value<QColor>();
  value.highlight = settings.value("theme/highlight", value.highlight).value<QColor>();
  value.highlightText = settings.value("theme/highlightText", value.highlightText).value<QColor>();
  const WindowThemeSettings legacy = legacyContrastTheme();
  if (value.window == legacy.window && value.base == legacy.base && value.text == legacy.text &&
      value.button == legacy.button) {
    WindowThemeSettings migrated = contrastThemePreset();
    migrated.highlight = value.highlight;
    migrated.highlightText = value.highlightText;
    return migrated;
  }
  return value;
}

inline void saveWindowThemeSettings(QSettings &settings, const WindowThemeSettings &value);

inline bool saveAppearanceSettings(QSettings &settings, const SyntaxHighlightSettings &syntax,
                                   const WindowThemeSettings &theme) {
  saveSyntaxHighlightSettings(settings, syntax);
  saveWindowThemeSettings(settings, theme);
  settings.sync();
  return settings.status() == QSettings::NoError;
}

inline void saveWindowThemeSettings(QSettings &settings, const WindowThemeSettings &value) {
  settings.setValue("theme/window", value.window);
  settings.setValue("theme/base", value.base);
  settings.setValue("theme/text", value.text);
  settings.setValue("theme/button", value.button);
  settings.setValue("theme/highlight", value.highlight);
  settings.setValue("theme/highlightText", value.highlightText);
}

class EditorSettingsDialog : public QDialog {
public:
  explicit EditorSettingsDialog(const QFont &font, QWidget *parent = nullptr)
      : EditorSettingsDialog(font, SyntaxHighlightSettings{}, WindowThemeSettings{},
                             IndentSettings{}, parent) {}

  explicit EditorSettingsDialog(const QFont &font, const SyntaxHighlightSettings &syntax,
                                const WindowThemeSettings &theme, const IndentSettings &indent = {},
                                QWidget *parent = nullptr)
      : QDialog(parent) {
    setWindowTitle(QStringLiteral("Налаштування"));
    resize(560, 440);
    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);

    auto *fontTab = new QWidget(tabs);
    auto *fontLayout = new QVBoxLayout(fontTab);
    auto *form = new QFormLayout;
    family_ = new QFontComboBox(fontTab);
    family_->setObjectName(QStringLiteral("fontFamily"));
    family_->setCurrentFont(font);
    size_ = new QSpinBox(fontTab);
    size_->setObjectName(QStringLiteral("fontSize"));
    size_->setRange(6, 72);
    size_->setValue(font.pointSize() > 0 ? font.pointSize() : 12);
    form->addRow(QStringLiteral("Шрифт програми"), family_);
    form->addRow(QStringLiteral("Розмір, пт"), size_);
    fontLayout->addLayout(form);
    preview_ = new QLabel(QStringLiteral("нехай поле це «приклад»"), fontTab);
    preview_->setObjectName(QStringLiteral("fontPreview"));
    preview_->setMinimumHeight(80);
    preview_->setWordWrap(true);
    fontLayout->addWidget(preview_);
    tabs->addTab(fontTab, QStringLiteral("Шрифт"));

    auto *syntaxTab = new QWidget(tabs);
    auto *syntaxLayout = new QVBoxLayout(syntaxTab);
    syntaxPreset_ = new QComboBox(syntaxTab);
    syntaxPreset_->setObjectName(QStringLiteral("syntaxPreset"));
    syntaxPreset_->addItems({QStringLiteral("Світлий"), QStringLiteral("Темний"),
                             QStringLiteral("Контрастний"), QStringLiteral("Власний")});
    syntaxLayout->addWidget(syntaxPreset_);
    syntaxKeywordBold_ = new QCheckBox(QStringLiteral("Ключові слова жирним"), syntaxTab);
    syntaxKeywordUnderline_ = new QCheckBox(QStringLiteral("Ключові слова підкреслено"), syntaxTab);
    syntaxStringItalic_ = new QCheckBox(QStringLiteral("Текст курсивом"), syntaxTab);
    syntaxCommentItalic_ = new QCheckBox(QStringLiteral("Коментарі курсивом"), syntaxTab);
    syntaxKeywordBold_->setChecked(syntax.keywordBold);
    syntaxKeywordUnderline_->setChecked(syntax.keywordUnderline);
    syntaxStringItalic_->setChecked(syntax.stringItalic);
    syntaxCommentItalic_->setChecked(syntax.commentItalic);
    syntaxLayout->addWidget(syntaxKeywordBold_);
    syntaxLayout->addWidget(syntaxKeywordUnderline_);
    syntaxLayout->addWidget(syntaxStringItalic_);
    syntaxLayout->addWidget(syntaxCommentItalic_);
    syntaxKeyword_ = addColorRow(syntaxLayout, QStringLiteral("Ключові слова"), syntax.keyword);
    syntaxString_ = addColorRow(syntaxLayout, QStringLiteral("Текст і рядки"), syntax.string);
    syntaxComment_ = addColorRow(syntaxLayout, QStringLiteral("Коментарі"), syntax.comment);
    syntaxNumber_ = addColorRow(syntaxLayout, QStringLiteral("Числа"), syntax.number);
    syntaxLatin_ = addColorRow(syntaxLayout, QStringLiteral("Латинські літери"), syntax.latin);
    syntaxPreset_->setCurrentIndex(detectSyntaxPreset(syntax));
    tabs->addTab(syntaxTab, QStringLiteral("Підсвітка"));

    auto *themeTab = new QWidget(tabs);
    auto *themeLayout = new QVBoxLayout(themeTab);
    themePreset_ = new QComboBox(themeTab);
    themePreset_->setObjectName(QStringLiteral("themePreset"));
    themePreset_->addItems({QStringLiteral("Світла"), QStringLiteral("Темна"),
                            QStringLiteral("Контрастна"), QStringLiteral("Власна")});
    themeLayout->addWidget(themePreset_);
    themeWindow_ = addColorRow(themeLayout, QStringLiteral("Вікно"), theme.window);
    themeBase_ = addColorRow(themeLayout, QStringLiteral("Редактор і поля"), theme.base);
    themeText_ = addColorRow(themeLayout, QStringLiteral("Текст"), theme.text);
    themeButton_ = addColorRow(themeLayout, QStringLiteral("Кнопки"), theme.button);
    themeHighlight_ = addColorRow(themeLayout, QStringLiteral("Виділення"), theme.highlight);
    themeHighlightText_ =
      addColorRow(themeLayout, QStringLiteral("Текст виділення"), theme.highlightText);
    themePreset_->setCurrentIndex(detectThemePreset(theme));
    tabs->addTab(themeTab, QStringLiteral("Тема вікна"));

    auto *indentTab = new QWidget(tabs);
    auto *indentLayout = new QVBoxLayout(indentTab);
    auto *indentForm = new QFormLayout;
    indentMode_ = new QComboBox(indentTab);
    indentMode_->setObjectName(QStringLiteral("indentMode"));
    indentMode_->addItems({QStringLiteral("Пробіли"), QStringLiteral("Табуляція")});
    indentMode_->setCurrentIndex(indent.tabs ? 1 : 0);
    indentSpaces_ = new QSpinBox(indentTab);
    indentSpaces_->setObjectName(QStringLiteral("indentSpaces"));
    indentSpaces_->setRange(1, 16);
    indentSpaces_->setValue(std::clamp(indent.spaces, 1, 16));
    indentForm->addRow(QStringLiteral("Відступ"), indentMode_);
    indentForm->addRow(QStringLiteral("Кількість пробілів"), indentSpaces_);
    indentLayout->addLayout(indentForm);
    auto *indentHint = new QLabel(
      QStringLiteral("Enter повторює рівень блоку. Tab додає один рівень, Shift+Tab забирає. "
                     "У режимі табуляції кількість пробілів задає ширину таба на екрані."),
      indentTab);
    indentHint->setWordWrap(true);
    indentLayout->addWidget(indentHint);
    indentLayout->addStretch(1);
    tabs->addTab(indentTab, QStringLiteral("Відступи"));

    layout->addWidget(tabs);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Зберегти"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Скасувати"));
    layout->addWidget(buttons);

    connect(family_, &QFontComboBox::currentFontChanged, this, [this] { updatePreview(); });
    connect(size_, &QSpinBox::valueChanged, this, [this] { updatePreview(); });
    connect(syntaxPreset_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (index < 3)
        applySyntaxPreset(index);
    });
    connect(themePreset_, &QComboBox::currentIndexChanged, this, [this](int index) {
      if (index < 3)
        applyThemePreset(index);
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    updatePreview();
  }

  [[nodiscard]] QFont selectedFont() const {
    QFont font = family_->currentFont();
    font.setPointSize(size_->value());
    return font;
  }

  [[nodiscard]] SyntaxHighlightSettings selectedSyntax() const {
    SyntaxHighlightSettings value;
    value.keyword = colorOf(syntaxKeyword_);
    value.string = colorOf(syntaxString_);
    value.comment = colorOf(syntaxComment_);
    value.number = colorOf(syntaxNumber_);
    value.latin = colorOf(syntaxLatin_);
    value.keywordBold = syntaxKeywordBold_->isChecked();
    value.keywordUnderline = syntaxKeywordUnderline_->isChecked();
    value.stringItalic = syntaxStringItalic_->isChecked();
    value.commentItalic = syntaxCommentItalic_->isChecked();
    return value;
  }

  [[nodiscard]] WindowThemeSettings selectedTheme() const {
    WindowThemeSettings value;
    value.window = colorOf(themeWindow_);
    value.base = colorOf(themeBase_);
    value.text = colorOf(themeText_);
    value.button = colorOf(themeButton_);
    value.highlight = colorOf(themeHighlight_);
    value.highlightText = colorOf(themeHighlightText_);
    return value;
  }

  [[nodiscard]] IndentSettings selectedIndent() const {
    IndentSettings value;
    value.tabs = indentMode_->currentIndex() == 1;
    value.spaces = indentSpaces_->value();
    return value;
  }

private:
  QPushButton *addColorRow(QVBoxLayout *layout, const QString &label, const QColor &color) {
    auto *row = new QWidget(this);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    auto *labelWidget = new QLabel(label, row);
    labelWidget->setFixedWidth(180);
    rowLayout->addWidget(labelWidget);
    auto *button = new QPushButton(row);
    button->setProperty("color", color);
    button->setFixedWidth(96);
    rowLayout->addWidget(button);
    rowLayout->addStretch(1);
    layout->addWidget(row);
    updateColorButton(button, color);
    connect(button, &QPushButton::clicked, this, [this, button] {
      const QColor chosen = QColorDialog::getColor(colorOf(button), this);
      if (chosen.isValid()) {
        button->setProperty("color", chosen);
        updateColorButton(button, chosen);
        if (button == syntaxKeyword_ || button == syntaxString_ || button == syntaxComment_ ||
            button == syntaxNumber_ || button == syntaxLatin_) {
          syntaxPreset_->setCurrentIndex(3);
        } else {
          themePreset_->setCurrentIndex(3);
        }
      }
    });
    return button;
  }

  static QColor colorOf(const QPushButton *button) {
    return button->property("color").value<QColor>();
  }

  static void updateColorButton(QPushButton *button, const QColor &color) {
    button->setStyleSheet(QStringLiteral("background:%1; color:%2;")
                            .arg(color.name(), color.lightness() < 128
                                                 ? QStringLiteral("#ffffff")
                                                 : QStringLiteral("#202020")));
  }

  static int detectSyntaxPreset(const SyntaxHighlightSettings &value) {
    const SyntaxHighlightSettings light;
    if (value.keyword == light.keyword && value.string == light.string &&
        value.comment == light.comment) {
      return 0;
    }
    if (value.keyword == QColor(100, 180, 255) && value.string == QColor(120, 220, 170) &&
        value.comment == QColor(170, 175, 185)) {
      return 1;
    }
    const SyntaxHighlightSettings contrast = contrastSyntaxPreset();
    if ((value.keyword == contrast.keyword || value.keyword == QColor(0, 110, 255)) &&
        value.string == contrast.string && value.comment == contrast.comment) {
      return 2;
    }
    return 3;
  }

  static int detectThemePreset(const WindowThemeSettings &value) {
    const WindowThemeSettings light;
    if (value.window == light.window && value.base == light.base && value.text == light.text &&
        value.button == light.button && value.highlight == light.highlight &&
        value.highlightText == light.highlightText) {
      return 0;
    }
    if (value.window == QColor(35, 38, 42) && value.base == QColor(30, 32, 36) &&
        value.text == QColor(235, 238, 242)) {
      return 1;
    }
    const WindowThemeSettings contrast = contrastThemePreset();
    if (value.window == contrast.window && value.base == contrast.base &&
        value.text == contrast.text) {
      return 2;
    }
    const WindowThemeSettings legacy = legacyContrastTheme();
    if (value.window == legacy.window && value.base == legacy.base && value.text == legacy.text) {
      return 2;
    }
    return 3;
  }

  void applySyntaxPreset(int index) {
    SyntaxHighlightSettings preset;
    if (index == 0) {
      preset = SyntaxHighlightSettings{};
    } else if (index == 1) {
      preset = darkSyntaxPreset();
    } else if (index == 2) {
      preset = contrastSyntaxPreset();
    }
    setSyntaxPreset(preset);
  }

  void setSyntaxPreset(const SyntaxHighlightSettings &preset) {
    struct Pair {
      QPushButton *button;
      QColor color;
    };
    for (const Pair pair :
         {Pair{syntaxKeyword_, preset.keyword}, Pair{syntaxString_, preset.string},
          Pair{syntaxComment_, preset.comment}, Pair{syntaxNumber_, preset.number},
          Pair{syntaxLatin_, preset.latin}}) {
      pair.button->setProperty("color", pair.color);
      updateColorButton(pair.button, pair.color);
    }
    syntaxKeywordBold_->setChecked(preset.keywordBold);
    syntaxKeywordUnderline_->setChecked(preset.keywordUnderline);
    syntaxStringItalic_->setChecked(preset.stringItalic);
    syntaxCommentItalic_->setChecked(preset.commentItalic);
  }

  void applyThemePreset(int index) {
    WindowThemeSettings preset;
    if (index == 0) {
      preset = WindowThemeSettings{};
    } else if (index == 1) {
      preset = darkThemePreset();
    } else if (index == 2) {
      preset = contrastThemePreset();
    }
    setThemePreset(preset);
  }

  void setThemePreset(const WindowThemeSettings &preset) {
    struct Pair {
      QPushButton *button;
      QColor color;
    };
    for (const Pair pair : {Pair{themeWindow_, preset.window}, Pair{themeBase_, preset.base},
                            Pair{themeText_, preset.text}, Pair{themeButton_, preset.button},
                            Pair{themeHighlight_, preset.highlight},
                            Pair{themeHighlightText_, preset.highlightText}}) {
      pair.button->setProperty("color", pair.color);
      updateColorButton(pair.button, pair.color);
    }
  }

  void updatePreview() { preview_->setFont(selectedFont()); }

  QFontComboBox *family_ = nullptr;
  QSpinBox *size_ = nullptr;
  QLabel *preview_ = nullptr;
  QComboBox *syntaxPreset_ = nullptr;
  QComboBox *themePreset_ = nullptr;
  QCheckBox *syntaxKeywordBold_ = nullptr;
  QCheckBox *syntaxKeywordUnderline_ = nullptr;
  QCheckBox *syntaxStringItalic_ = nullptr;
  QCheckBox *syntaxCommentItalic_ = nullptr;
  QPushButton *syntaxKeyword_ = nullptr;
  QPushButton *syntaxString_ = nullptr;
  QPushButton *syntaxComment_ = nullptr;
  QPushButton *syntaxNumber_ = nullptr;
  QPushButton *syntaxLatin_ = nullptr;
  QPushButton *themeWindow_ = nullptr;
  QPushButton *themeBase_ = nullptr;
  QPushButton *themeText_ = nullptr;
  QPushButton *themeButton_ = nullptr;
  QPushButton *themeHighlight_ = nullptr;
  QPushButton *themeHighlightText_ = nullptr;
  QComboBox *indentMode_ = nullptr;
  QSpinBox *indentSpaces_ = nullptr;
};