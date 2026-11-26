#pragma once

#include "editor_settings.hpp"
#include "ui_icons.hpp"

#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPaintEvent>
#include <QPainter>
#include <QStackedLayout>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

inline constexpr int fileOpenRole = Qt::UserRole + 1;

[[nodiscard]] inline const char *fileRowIcon(const QString &name) {
  return name.endsWith(QStringLiteral(".слвб")) ? "file-code" : "file-text";
}

[[nodiscard]] inline QColor fileRowFill(const QColor &base, const QColor &accent, bool selected,
                                        bool hover) {
  if (selected) {
    return mixColors(base, accent, base.lightness() < 128 ? 28 : 16);
  }
  if (hover) {
    const QColor toward = base.lightness() < 128 ? QColor(255, 255, 255) : QColor(20, 22, 26);
    return mixColors(base, toward, 8);
  }
  return base;
}

class FileRowDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const QColor base = option.palette.color(QPalette::Base);
    painter->fillRect(option.rect, base);
    const QRect row = option.rect.adjusted(6, 2, -6, -2);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hover = option.state.testFlag(QStyle::State_MouseOver) && !selected;
    const QColor text = option.palette.color(QPalette::Text);
    const QColor accent = option.palette.color(QPalette::Highlight);
    const QColor fill = fileRowFill(base, accent, selected, hover);
    if (selected || hover) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(fill);
      painter->drawRoundedRect(row, 8, 8);
    }
    if (selected) {
      painter->setBrush(readableOn(accent, fill, 3.0));
      const QRect bar(row.left() + 4, row.top() + 8, 3, std::max(8, row.height() - 16));
      painter->drawRoundedRect(bar, 1, 1);
    }

    const QString name = index.data(Qt::DisplayRole).toString();
    const QColor iconColor = selected ? text : mutedOn(fill, text);
    const QPixmap icon = lucidePixmap(fileRowIcon(name), iconColor, 16);
    const QRect iconRect(row.left() + 12, row.center().y() - 8, 16, 16);
    if (!icon.isNull()) {
      painter->drawPixmap(iconRect, icon);
    }

    const bool opened = index.data(fileOpenRole).toBool();
    const int trailing = opened ? 22 : 10;
    const QRect textRect(iconRect.right() + 8, row.top(),
                         std::max(0, row.right() - iconRect.right() - 8 - trailing), row.height());
    painter->setPen(text);
    painter->setFont(option.font);
    painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                      option.fontMetrics.elidedText(name, Qt::ElideRight, textRect.width()));
    if (opened) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(readableOn(accent, fill, 3.0));
      painter->drawEllipse(QRect(row.right() - 16, row.center().y() - 3, 6, 6));
    }
    painter->restore();
  }

  [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem &option,
                               const QModelIndex &) const override {
    return {std::max(1, option.rect.width()), std::max(34, option.fontMetrics.height() + 16)};
  }
};

class FileSidebar : public QWidget {
public:
  explicit FileSidebar(QWidget *parent = nullptr) : QWidget(parent) {
    setObjectName(QStringLiteral("fileSidebar"));
    setMinimumWidth(196);
    setMaximumWidth(360);
    setAutoFillBackground(true);

    caption_ = new QLabel(QStringLiteral("Файли"), this);
    caption_->setObjectName(QStringLiteral("projectCaption"));
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("projectCount"));
    count_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto *captionRow = new QHBoxLayout;
    captionRow->setContentsMargins(12, 10, 12, 0);
    captionRow->addWidget(caption_);
    captionRow->addStretch(1);
    captionRow->addWidget(count_);

    folderIcon_ = new QLabel(this);
    folderIcon_->setFixedSize(16, 16);
    folder_ = new QLabel(QStringLiteral("Теку не відкрито"), this);
    folder_->setObjectName(QStringLiteral("projectFolder"));
    folder_->setTextInteractionFlags(Qt::NoTextInteraction);
    auto *folderRow = new QHBoxLayout;
    folderRow->setContentsMargins(12, 6, 12, 8);
    folderRow->setSpacing(8);
    folderRow->addWidget(folderIcon_);
    folderRow->addWidget(folder_, 1);

    rule_ = new QFrame(this);
    rule_->setObjectName(QStringLiteral("projectRule"));
    rule_->setFrameShape(QFrame::NoFrame);
    rule_->setFixedHeight(1);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("projectFiles"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setUniformItemSizes(true);
    list_->setMouseTracking(true);
    list_->viewport()->setAttribute(Qt::WA_Hover);
    list_->setItemDelegate(new FileRowDelegate(list_));
    list_->setAutoFillBackground(true);
    list_->viewport()->setAutoFillBackground(true);
    list_->viewport()->setBackgroundRole(QPalette::Base);

    empty_ = new QLabel(QStringLiteral("Відкрийте теку з програмами"), this);
    empty_->setObjectName(QStringLiteral("projectEmpty"));
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    empty_->setContentsMargins(16, 12, 16, 12);

    stack_ = new QStackedLayout;
    stack_->setContentsMargins(0, 4, 0, 8);
    stack_->addWidget(list_);
    stack_->addWidget(empty_);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(captionRow);
    layout->addLayout(folderRow);
    layout->addWidget(rule_);
    layout->addLayout(stack_, 1);
    restyle();
    showDirectory({}, 0);
  }

  [[nodiscard]] QListWidget *list() const { return list_; }

  void showDirectory(const QString &directory, int fileCount) {
    if (directory.isEmpty()) {
      folder_->setText(QStringLiteral("Теку не відкрито"));
      count_->clear();
      empty_->setText(QStringLiteral("Відкрийте теку з програмами"));
      stack_->setCurrentWidget(empty_);
      return;
    }
    folder_->setText(QFileInfo(directory).fileName());
    count_->setText(QString::number(fileCount));
    if (fileCount == 0) {
      empty_->setText(QStringLiteral("У цій теці немає файлів .слв"));
      stack_->setCurrentWidget(empty_);
      return;
    }
    stack_->setCurrentWidget(list_);
  }

protected:
  void changeEvent(QEvent *event) override {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) {
      restyle();
    }
  }

  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Base));
  }

private:
  void restyle() {
    if (restyling_) {
      return;
    }
    restyling_ = true;
    const QColor base = palette().color(QPalette::Base);
    const QColor text = palette().color(QPalette::Text);
    const QColor muted = mutedOn(base, text);

    QPalette captionPalette = caption_->palette();
    captionPalette.setColor(QPalette::WindowText, muted);
    caption_->setPalette(captionPalette);
    count_->setPalette(captionPalette);
    QPalette emptyPalette = empty_->palette();
    emptyPalette.setColor(QPalette::WindowText, muted);
    empty_->setPalette(emptyPalette);
    folder_->setPalette(palette());

    QFont title = font();
    title.setWeight(QFont::DemiBold);
    folder_->setFont(title);
    QFont small = font();
    if (small.pointSize() > 0) {
      small.setPointSize(std::max(9, small.pointSize() - 1));
    }
    caption_->setFont(small);
    count_->setFont(small);
    empty_->setFont(small);
    folderIcon_->setPixmap(lucidePixmap("folder-open", muted, 16));
    rule_->setStyleSheet(
      QStringLiteral("background-color: %1; border: none;").arg(mixColors(base, text, 18).name()));

    QPalette listPalette = list_->palette();
    listPalette.setColor(QPalette::Base, base);
    listPalette.setColor(QPalette::Text, text);
    listPalette.setColor(QPalette::Highlight, palette().color(QPalette::Highlight));
    listPalette.setColor(QPalette::Mid, palette().color(QPalette::Mid));
    list_->setPalette(listPalette);
    list_->viewport()->setPalette(listPalette);
    list_->viewport()->setAutoFillBackground(true);
    list_->viewport()->setBackgroundRole(QPalette::Base);
    list_->viewport()->update();
    restyling_ = false;
  }

  QLabel *caption_ = nullptr;
  QLabel *count_ = nullptr;
  QLabel *folderIcon_ = nullptr;
  QLabel *folder_ = nullptr;
  QLabel *empty_ = nullptr;
  QFrame *rule_ = nullptr;
  QListWidget *list_ = nullptr;
  QStackedLayout *stack_ = nullptr;
  bool restyling_ = false;
};
