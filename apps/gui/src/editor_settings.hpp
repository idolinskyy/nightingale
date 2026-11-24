#pragma once

#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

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

class EditorSettingsDialog : public QDialog {
public:
  explicit EditorSettingsDialog(const QFont &font, QWidget *parent = nullptr) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Налаштування"));
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    family_ = new QFontComboBox(this);
    family_->setObjectName(QStringLiteral("fontFamily"));
    family_->setCurrentFont(font);
    size_ = new QSpinBox(this);
    size_->setObjectName(QStringLiteral("fontSize"));
    size_->setRange(6, 72);
    size_->setValue(font.pointSize() > 0 ? font.pointSize() : 12);
    form->addRow(QStringLiteral("Шрифт програми"), family_);
    form->addRow(QStringLiteral("Розмір, пт"), size_);
    layout->addLayout(form);

    preview_ = new QLabel(QStringLiteral("поле x у точці"), this);
    preview_->setObjectName(QStringLiteral("fontPreview"));
    preview_->setWordWrap(true);
    layout->addWidget(preview_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Зберегти"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Скасувати"));
    layout->addWidget(buttons);

    connect(family_, &QFontComboBox::currentFontChanged, this, [this] { updatePreview(); });
    connect(size_, &QSpinBox::valueChanged, this, [this] { updatePreview(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    updatePreview();
  }

  [[nodiscard]] QFont selectedFont() const {
    QFont font = family_->currentFont();
    font.setPointSize(size_->value());
    return font;
  }

private:
  void updatePreview() { preview_->setFont(selectedFont()); }

  QFontComboBox *family_ = nullptr;
  QSpinBox *size_ = nullptr;
  QLabel *preview_ = nullptr;
};