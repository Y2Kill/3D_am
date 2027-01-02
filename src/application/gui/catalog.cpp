#ifdef AM_GUI_CONTAINER
#include "inspector.hpp"
#include "draft_queue.hpp"
#endif
#include "catalog.hpp"
#include "palette.hpp"
#include "window_rules.hpp"
#include "search.hpp"
#include "window.hpp"
#include <QApplication>
#include <QActionGroup>
#include <QClipboard>
#include <QHeaderView>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QHelpEvent>
#include <QDockWidget>
#include <QMouseEvent>
#include <QToolTip>
#include <QTextDocument>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

static QImage obscuredPicture(const QImage& image) {
  if (image.isNull()) return {};
  if (image.format() != QImage::Format_RGBA8888 && image.format() != QImage::Format_RGBA8888_Premultiplied)
    return obscuredPicture(image.convertToFormat(QImage::Format_RGBA8888_Premultiplied));
  // Hypothesis: eight area averages across the long edge, then soften
  // adjacent cells. Keep all intermediate pixels premultiplied.
  constexpr int cells = 8;
  const auto grid = image.size().scaled(cells, cells, Qt::KeepAspectRatio).expandedTo({1, 1});
  QImage small(grid, QImage::Format_ARGB32_Premultiplied);
  const bool premultiplied = image.format() == QImage::Format_RGBA8888_Premultiplied;
  for (int y = 0; y < grid.height(); ++y) {
    const int y0 = y * image.height() / grid.height();
    const int y1 = std::max(y0 + 1, (y + 1) * image.height() / grid.height());
    for (int x = 0; x < grid.width(); ++x) {
      const int x0 = x * image.width() / grid.width();
      const int x1 = std::max(x0 + 1, (x + 1) * image.width() / grid.width());
      quint64 red = 0, green = 0, blue = 0, alpha = 0;
      for (int j = y0; j < y1; ++j) {
        const auto* p = image.constScanLine(j) + 4 * x0;
        for (int i = x0; i < x1; ++i, p += 4) {
          const auto weight = premultiplied ? 255 : p[3];
          red += p[0] * weight;
          green += p[1] * weight;
          blue += p[2] * weight;
          alpha += p[3];
        }
      }
      const quint64 n = quint64(x1 - x0) * (y1 - y0);
      small.setPixel(x, y, qRgba(int(red / (255 * n)), int(green / (255 * n)),
                                 int(blue / (255 * n)), int(alpha / n)));
    }
  }
  return small.scaled((grid / 2).expandedTo({1, 1}), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

#ifdef AM_HELP_TESTING
std::function<void(PicturePlace, const QImage&, const QImage&)> observePicture;
#endif

QImage pictureForPaint(const QImage& image, bool obscure, PicturePlace place) {
  auto result = obscure ? obscuredPicture(image) : image;
#ifdef AM_HELP_TESTING
  if (observePicture) observePicture(place, image, result);
#else
  Q_UNUSED(place);
#endif
  return result;
}

namespace {
using Model = AssetListModel;
constexpr std::array<int, 5> sortable{Model::Title, Model::Size, Model::Files, Model::Added, Model::Modified};
constexpr std::array<const char*, 5> names{"title", "size", "files", "added", "modified"};
int sortIndex(int column) {
  return static_cast<int>(std::find(sortable.begin(), sortable.end(), column) - sortable.begin());
}

// QListView selects column zero. Expand to complete rows so QTableView sees
// exactly the same selection, even when the first column is hidden.
class SharedSelection final : public QItemSelectionModel {
public:
  using QItemSelectionModel::QItemSelectionModel;
  void select(const QItemSelection& items, SelectionFlags flags) override {
    QItemSelectionModel::select(items, flags | Rows);
  }
};

class AssetTable final : public QTableView {
 public:
  using QTableView::QTableView;
  bool automatic = true, adjusting = false;
  // Widest content met so far. Columns may grow while scrolling but never jitter.
  std::array<int, Model::Columns> widest{};
  int widestUnit = 0;

  void fitColumns(int first, int last) {
    if (!automatic || !isVisible() || adjusting) return;
    QScopedValueRollback guard(adjusting, true);
    auto* h = horizontalHeader();
    const auto metrics = fontMetrics();
    const int unit = metrics.averageCharWidth();
    if (std::exchange(widestUnit, unit) != unit) widest = {};
    const int available = viewport()->width();
    const int minimum = h->minimumSectionSize();
    const int preferredTitle = std::max(minimum, 12 * unit);
    int remaining = available - preferredTitle;
    int headerSlack = 0;
    int expandable = 0;
    std::array<int, Model::Columns> base{}, extra{};
    for (int col = 1; col < Model::Columns; ++col) {
      if (isColumnHidden(col)) continue;
      base[col] = std::max(h->minimumSectionSize(), h->sectionSizeHint(col));
      headerSlack += base[col] - minimum;
      int content = std::max(base[col], widest[col]);
      for (int row = first; row <= last; ++row) {
        auto value = model()->index(row, col).data().toString().left(80).section('\n', 0, 0);
        content = std::max(content, metrics.horizontalAdvance(value) + 2 * unit);
      }
      widest[col] = content;
      // Hypothesis: cap long sources and tag lists at 24 average characters.
      extra[col] = std::clamp(content - base[col], 0, std::max(0, 24 * unit - base[col]));
      expandable += extra[col];
      remaining -= base[col];
    }
    // At large fonts even the header hints can exceed the viewport. Keep the
    // section minimum and share the deficit across the remaining header widths.
    const int deficit = std::clamp(minimum - preferredTitle - remaining, 0, headerSlack);
    int title = available;
    for (int col = 1; col < Model::Columns; ++col) {
      if (!base[col]) continue;
      const int reduction = headerSlack ? ((base[col] - minimum) * deficit + headerSlack - 1) / headerSlack : 0;
      const int width = base[col] - reduction + extra[col] * std::clamp(remaining, 0, expandable) / std::max(1, expandable);
      h->resizeSection(col, width);
      title -= width;
    }
    h->resizeSection(Model::Title, std::max(minimum, title));
  }
};

class CardList final : public QListView {
public:
  using QListView::QListView;
  int availableSpan() const {
    return std::max(0, contentsRect().width() - verticalScrollBar()->sizeHint().width());
  }

  int columns = 1;
  void distribute(int edge, int extra, QSize& cell) {
    const int span = availableSpan();
    // IconMode wraps at equality. Split spare whole pixels across the cells
    // and center the remaining fraction of a column in the outer margins.
    const int available = std::max(1, span - 2);
    const int count = std::max(1, available / (edge + 26));
    const int step = available / count;
    const QSize next(step, std::max(1, step - 26) + extra);
    const int spare = span - count * step;
    const QMargins margins(spare / 2, 0, std::max(0, spare - spare / 2 - 1), 0);
    const int oldHeight = std::max(1, cell.height());
    auto* bar = verticalScrollBar();
    const int anchor = bar->value() / oldHeight * columns;
    const int offset = bar->value() % oldHeight;
    const bool changed = next != cell || count != columns;
    columns = count;
    cell = next;
    if (viewportMargins() != margins) setViewportMargins(margins);
    if (changed) {
      setGridSize(cell);
      doItemsLayout();
      bar->setValue(anchor / count * cell.height() + std::min(offset, cell.height() - 1));
    }
  }
};

int captionLines(const app::CardFields& fields, bool tags) {
  return fields.title + (fields.formats || fields.file_count) + fields.size + tags;
}

void paintPreview(QPainter* p, const QStyleOptionViewItem& option, QRect preview,
                  const AssetRow& a, const Cover* cover, bool obscure, PicturePlace place) {
  const auto& pal = option.palette;
  p->setPen(Qt::NoPen);
  p->setBrush(pal.alternateBase());
  p->drawRoundedRect(preview, 4, 4);
  if (cover && !cover->image.isNull()) {
    auto size = cover->image.size().scaled(preview.size(), Qt::KeepAspectRatio);
    const auto scale = p->device()->devicePixelRatioF();
    auto scaled = pictureForPaint(cover->image, obscure, place).scaled(
        size * scale, obscure ? Qt::IgnoreAspectRatio : Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(scale);
    p->drawImage(preview.center() - QPoint(size.width()/2, size.height()/2), scaled);
  } else {
    const int extent = std::min(preview.width(), preview.height());
    const int side = extent < app::min_thumbnail ? extent - 4 : extent / 2;
    QRect sheet(0, 0, side, side);
    sheet.moveCenter(preview.center());
    p->setPen(QPen(Catalog::frameColor(pal), 2));
    p->setBrush(pal.base());
    p->drawRoundedRect(sheet, 5, 5);
    auto font = option.font;
    font.setBold(true);
    if (side < 32) font.setPixelSize(9);
    p->setFont(font);
    p->setPen(pal.text().color());
    const QString label = a.formats.isEmpty() ? QStringLiteral("◇") : a.formats.section(',', 0, 0);
    p->drawText(sheet, Qt::AlignCenter, p->fontMetrics().elidedText(label, Qt::ElideRight, side-4));
  }
}

void drawFlag(QPainter* p, const QRect& box, const QColor& ink) {
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  const auto size = std::min(box.width(), box.height());
  p->translate(box.center());
  p->scale(size / 20., size / 20.);
  p->setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
  p->drawLine(-5, -6, -5, 7);
  p->setPen(Qt::NoPen);
  p->setBrush(ink);
  p->drawPolygon(QPolygon({{-5, -6}, {7, -6}, {4, -2}, {7, 2}, {-5, 2}}));
  p->restore();
}

class TitleDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
    QStyledItemDelegate::initStyleOption(option, index);
    const auto& model = *static_cast<const Model*>(index.model());
    if (!model.row(index.row()).marked) return;
    const int edge = option->fontMetrics.height();
    QPixmap flag(edge, edge);
    flag.fill(Qt::transparent);
    QPainter p(&flag);
    const bool selected = option->state.testFlag(QStyle::State_Selected);
    drawFlag(&p, flag.rect(), selected ? option->palette.highlightedText().color() : option->palette.text().color());
    p.end();
    option->features |= QStyleOptionViewItem::HasDecoration;
    option->decorationSize = flag.size();
    option->icon = QIcon();
    option->icon.addPixmap(flag, selected ? QIcon::Selected : QIcon::Normal);
  }
};

class ThumbnailDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& idx) const override {
    QStyledItemDelegate::paint(p, option, idx);
    const auto& model = *static_cast<const Model*>(idx.model());
    const auto box = option.rect.adjusted(2, 2, -2, -2);
    const int side = std::min(box.width(), box.height());
    if (side < 1) return;
    QRect preview(0, 0, side, side);
    preview.moveCenter(box.center());
    p->save();
    p->setClipRect(preview);
    p->setRenderHint(QPainter::Antialiasing);
    paintPreview(p, option, preview, model.row(idx.row()), model.cover(idx.row()),
                 model.pictureState(idx.row()) != PictureState::clear, PicturePlace::table);
    p->restore();
  }
};

class CardDelegate final : public QStyledItemDelegate {
public:
  CardDelegate(QListView* list, Catalog* owner) : QStyledItemDelegate(list), catalog(owner) {}
  Catalog* catalog;
  QSize cell;
  bool tags = false;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return cell; }
  void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& idx) const override {
    const auto& m = *static_cast<const Model*>(idx.model());
    draw(p, option, m.row(idx.row()), catalog->cardFields(), catalog->thumbnailSize(), tags,
         tags ? m.details(idx.row()) : nullptr, catalog, idx.row());
  }
  static void draw(QPainter* p, const QStyleOptionViewItem& option, const AssetRow& a,
                   const app::CardFields& fields, int edge, bool tags, const AssetDetails* details,
                   Catalog* catalog = nullptr, int row = 0) {
    const bool trace = catalog && bool(catalog->observePaint);
    QElapsedTimer watch;
    if (trace) watch.start();
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool focus = option.state.testFlag(QStyle::State_HasFocus) && rules::showFocus();
    const auto& pal = option.palette;
    const auto ink = selected ? pal.highlightedText().color() : pal.text().color();
    const auto accent = pal.accent().color();
    const CardLayout z(option.rect, option.font, a, fields, edge, tags);
    const auto border = Catalog::frameColor(pal);
    p->save();
    p->setClipRect(option.rect);
    p->setRenderHint(QPainter::Antialiasing);
    p->setBrush(selected ? pal.highlight() : pal.base());
    p->setPen(QPen(selected ? accent : border, selected ? 2 : 1));
    p->drawRoundedRect(z.card, 7, 7);
    if (focus) rules::drawFocus(p, z.card.adjusted(3, 3, -3, -3), accent, 4);
    const auto lookup = trace ? watch.nsecsElapsed() : 0;
    const auto* cover = catalog ? catalog->model->cover(row) : nullptr;
    const auto previewStart = trace ? watch.nsecsElapsed() : 0;
    paintPreview(p, option, z.preview, a, cover, catalog && catalog->model->pictureState(row) != PictureState::clear,
                 PicturePlace::card);
    if (cover && cover->isModel()) {
      p->save();
      p->setFont(z.small);
      const auto text = Catalog::tr("3D");
      const QFontMetrics metrics(z.small);
      QRect box(0, 0, metrics.horizontalAdvance(text) + 12, metrics.height() + 2);
      box.moveBottomRight(z.preview.bottomRight() - QPoint(4, 4));
      p->setPen(Qt::NoPen);
      p->setBrush(modelBadge);
      p->drawRoundedRect(box, 3, 3);
      p->setPen(modelBadgeInk);
      p->drawText(box, Qt::AlignCenter, text);
      p->restore();
    }
    const auto previewEnd = trace ? watch.nsecsElapsed() : 0;
    p->setFont(z.small);
    for (const auto& badge : z.badges) {
      const bool format = badge.part == CardLayout::Format;
      auto box = badge.box;
      p->setPen(Qt::NoPen);
      p->setBrush(format ? pal.alternateBase().color() : warningBadge);
      p->drawRoundedRect(box, 4, 4);
      p->setPen(format ? pal.text().color() : badgeInk);
      if (badge.part == CardLayout::Attention) {
        drawFlag(p, box, badgeInk);
      } else if (badge.part != CardLayout::Trash) {
        p->drawText(box, Qt::AlignCenter, p->fontMetrics().elidedText(badge.text, Qt::ElideRight, box.width() - 6));
      } else {
        const int cx = box.center().x();
        const int unit = std::max(2, box.height() / 6);
        const int top = box.center().y() - unit;
        p->setPen(QPen(badgeInk, 1.5));
        p->setBrush(Qt::NoBrush);
        p->drawRect(cx-unit, top, 2*unit, 3*unit);
        p->drawLine(cx-unit-2, top-2, cx+unit+2, top-2);
        p->drawLine(cx-1, top-4, cx+1, top-4);
      }
    }
    if (selected || option.state.testFlag(QStyle::State_MouseOver)) {
      // Opaque backing and a white outline keep the symbol independent of the image and theme.
      p->setBrush(infoBadge);
      p->setPen(QPen(badgeInk, 1.5));
      p->drawEllipse(z.info.adjusted(1, 1, -1, -1));
      p->drawText(z.info, Qt::AlignCenter, QStringLiteral("i"));
    }
    if (!a.libraryName.isEmpty()) {
      p->setFont(z.small);
      auto box = z.preview;
      box.moveTop(z.preview.bottom() + 3);
      box.setHeight(p->fontMetrics().height() + 2);
      p->fillRect(box, pal.base());
      p->setPen(pal.text().color());
      p->drawText(box, Qt::AlignCenter, p->fontMetrics().elidedText(a.libraryName, Qt::ElideRight, box.width()));
    }
    p->setPen(ink);
    if (fields.file_count) p->drawText(z.count, Qt::AlignVCenter | Qt::AlignRight, z.countText);
    p->setFont(z.bold);
    const auto titleStart = trace ? watch.nsecsElapsed() : 0;
    const auto title = fields.title ? z.titleText(a) : QString();
    const auto titleDraw = trace ? watch.nsecsElapsed() : 0;
    if (fields.title) p->drawText(z.title, Qt::AlignVCenter, title);
    const auto titleEnd = trace ? watch.nsecsElapsed() : 0;
    p->setFont(z.caption);
    if (fields.size) {
      // z.size fits the text for tooltips; with display scaling the painter's font can be wider.
      auto line = z.size;
      line.setRight(z.preview.right());
      p->drawText(line, Qt::AlignVCenter, p->fontMetrics().elidedText(a.sizeText(), Qt::ElideRight, line.width()));
    }
    if (details)
      p->drawText(z.tags, Qt::AlignVCenter, p->fontMetrics().elidedText(details->tags, Qt::ElideRight, z.tags.width()));
    p->restore();
    if (trace) catalog->observePaint({row, previewStart - lookup, previewEnd - previewStart,
                                      titleStart, titleDraw - titleStart, titleEnd - titleDraw,
                                      watch.nsecsElapsed(), cover && !cover->image.isNull()});
  }
};
}  // namespace

CardLayout::CardLayout(const QRect& cell, const QFont& font, const AssetRow& row,
                       const app::CardFields& fields, int edge, bool showTags)
    : card(cell.adjusted(5, 5, -5, -5)), caption(font) {
  const int line = QFontMetrics(font).height() + 3;
  const auto inner = card.adjusted(8, 8, -8, -8);
  preview = QRect(inner.topLeft(), QSize(inner.width(), inner.height() - captionLines(fields, showTags) * line - 6));
  if (!row.libraryName.isEmpty()) preview.setBottom(preview.bottom() - line);
  Q_UNUSED(edge);
  bold = caption;
  bold.setWeight(QFont::DemiBold);
  small = caption;
  small.setPointSizeF(std::max(7., small.pointSizeF() * .88));
  small.setBold(true);
  const QFontMetrics metrics(small);
  // Reserve the corner even when hidden, so hovering never moves a badge.
  info = QRect(preview.right() - line - 2, preview.top() + 3, line, line);
  int x = preview.left() + 3;
  int y = preview.top() + 3;
  const auto status = [&](Part part, const QString& text) {
    const int width = std::max(line, metrics.horizontalAdvance(text) + 8);
    const int limit = y <= info.bottom() ? info.left() - 3 : preview.right() - 2;
    if (x + width > limit) {
      x = preview.left() + 3;
      y += line + 2;
    }
    badges.append({part, QRect(x, y, width, line), text});
    x += width + 3;
  };
  if (row.health != "ok") status(Health, "!");
  if (row.incomplete) status(Incomplete, "½");
  if (row.edit != AssetRow::Clean)
    status(Changes, row.edit == AssetRow::Dirty ? "*" : (row.edit == AssetRow::Writing || row.edit == AssetRow::Waiting) ? "…" : "×");
  if (row.marked) status(Attention, {});
  if (row.suggestions) status(Suggestions, "?");
  if (row.trashed) status(Trash, {});
  QRect text(inner.x(), preview.bottom() + 6 + (row.libraryName.isEmpty() ? 0 : line), inner.width(), line);
  if (fields.title) {
    title = text;
    text.translate(0, line);
  }
  if (fields.file_count) {
    countText = (row.files == 1 ? Catalog::tr("%1 file") : Catalog::tr("%1 files")).arg(QLocale().toString(row.files));
    count = text;
    count.setLeft(std::max(text.x(), text.right() + 1 - metrics.horizontalAdvance(countText)));
  }
  if (fields.formats) {
    x = text.left();
    const int end = count.isEmpty() ? text.right() + 1 : count.left() - 4;
    for (const auto& format : row.formats.split(", ", Qt::SkipEmptyParts)) {
      const int width = metrics.horizontalAdvance(format) + 10;
      if (end - x < 12 || (x != text.x() && width > end - x)) break;
      badges.append({Format, QRect(x, text.y(), std::min(width, end - x), line), format});
      x += width + 3;
    }
  }
  if (fields.formats || fields.file_count) text.translate(0, line);
  if (fields.size) {
    size = text;
    size.setWidth(std::min(text.width(), QFontMetrics(caption).horizontalAdvance(row.sizeText())));
    text.translate(0, line);
  }
  if (showTags) tags = text;
}

QString CardLayout::titleText(const AssetRow& row) const {
  return QFontMetrics(bold).elidedText(row.title, Qt::ElideRight, title.width());
}

CardLayout::Hit CardLayout::hit(QPoint point) const {
  if (info.contains(point)) return {Info, info};
  if (title.contains(point)) return {Title, title};
  if (count.contains(point)) return {Count, count};
  if (size.contains(point)) return {Size, size};
  for (const auto& badge : badges)
    if (badge.box.contains(point)) return {badge.part, badge.box};
  return {};
}

QString CardLayout::tooltip(Part part, const AssetRow& row, const AssetDetails* details) const {
  switch (part) {
    case Changes: return row.editText();
    case Health: return Catalog::tr("Asset health: %1").arg(row.statuses().value(0));
    case Incomplete: return Catalog::tr("This asset is incomplete.");
    case Attention: return row.note.isEmpty() ? Catalog::tr("Marked for attention")
                                              : Catalog::tr("Marked for attention\n%1").arg(row.note);
    case Suggestions: return Catalog::tr("This asset has suggested metadata to review.");
    case Trash: return Catalog::tr("This asset is in the trash.");
    case Format: return Catalog::tr("Formats: %1").arg(row.formats);
    case Count: return Catalog::tr("Files in this asset: %1").arg(QLocale().toString(row.files));
    case Size: return Catalog::tr("Total file size: %1").arg(row.sizeText());
    case Title: return titleText(row) == row.title ? QString() : row.title;
    case Info: {
      const auto state = row.statuses();
      const QStringList lines{
          row.title, Catalog::tr("Size: %1").arg(row.sizeText()), Catalog::tr("Formats: %1").arg(row.formats),
          Catalog::tr("Files: %1").arg(QLocale().toString(row.files)),
          Catalog::tr("Status: %1").arg(state.isEmpty() ? Catalog::tr("OK") : state.join(", ")),
          Catalog::tr("Tags: %1").arg(!details ? QStringLiteral("…") :
                                     details->tags.isEmpty() ? QStringLiteral("—") : details->tags)};
      // One line per field. Width hypothesis: 48 average characters.
      const QFontMetrics metrics(QToolTip::font());
      QStringList brief;
      for (const auto& line : lines)
        brief << metrics.elidedText(line.simplified(), Qt::ElideRight, 48 * metrics.averageCharWidth());
      return brief.join('\n');
    }
    case None: return {};
  }
  return {};
}

QPixmap Catalog::sampleCard(const QWidget& widget, int edge, app::CardFields fields, bool tags) {
  AssetRow row;
  row.title = tr("Studio chair");
  row.formats = QStringLiteral("OBJ, PNG");
  row.files = 4;
  row.bytes = "6291456";
  row.health = "ok";
  row.suggestions = true;
  AssetDetails details;
  details.tags = tr("Furniture, Wood");
  QStyleOptionViewItem option;
  option.initFrom(&widget);
  option.state = QStyle::State_Enabled;
  option.rect = QRect(0, 0, std::max(edge, app::default_thumbnail_sizes[0]) + 26,
                      edge + 32 + captionLines(fields, tags) * (widget.fontMetrics().height() + 3));
  QPixmap image(option.rect.size() * widget.devicePixelRatioF());
  image.setDevicePixelRatio(widget.devicePixelRatioF());
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setFont(widget.font());
  CardDelegate::draw(&painter, option, row, fields, edge, tags, tags ? &details : nullptr);
  return image;
}

QColor Catalog::frameColor(const QPalette& palette) {
  const auto base = palette.base().color();
  const auto text = palette.text().color();
  const std::array backgrounds{relativeLuminance(base), relativeLuminance(palette.window().color()),
                               relativeLuminance(palette.alternateBase().color())};
  const auto visible = [&](QColor color) {
    const double ink = relativeLuminance(color);
    return std::all_of(backgrounds.begin(), backgrounds.end(), [ink](double bg) {
      return std::max(ink, bg) + .05 >= 1.5 * (std::min(ink, bg) + .05);
    });
  };
  const auto mid = palette.mid().color();
  if (visible(mid)) return mid;
  for (int percent = 25; percent <= 100; percent += 5) {
    const auto mix = [percent](int a, int b) { return a + (b - a) * percent / 100; };
    const QColor color(mix(base.red(), text.red()), mix(base.green(), text.green()), mix(base.blue(), text.blue()));
    if (visible(color)) return color;
  }
  return text;
}

Catalog::Catalog(MainWindow* owner, AssetListModel* initialModel) : QWidget(owner), model(initialModel), window(owner) {
  model->setParent(this);
  selection = new SharedSelection(model, this);
  stack = new QStackedWidget(this);
  cards = new CardList(stack);
  setObjectName("catalogView");
  cards->setObjectName("cards");
  cards->setAccessibleName(tr("Asset cards"));
  cards->setViewMode(QListView::IconMode);
  cards->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  cards->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  cards->setMovement(QListView::Static);
  cards->setMouseTracking(true);
  cards->setResizeMode(QListView::Adjust);
  cards->setUniformItemSizes(true);
  cards->setItemDelegate(new CardDelegate(cards, this));
  table = new AssetTable(stack);
  table->setObjectName("table");
  table->setAccessibleName(tr("Asset table"));
  table->verticalHeader()->hide();
  table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  table->setItemDelegateForColumn(Model::Title, new TitleDelegate(table));
  table->setItemDelegateForColumn(Model::Thumbnail, new ThumbnailDelegate(table));
  table->setShowGrid(false);
  table->setAlternatingRowColors(true);
  table->setWordWrap(false);
  table->setTabKeyNavigation(false);
  for (auto* v : {static_cast<QAbstractItemView*>(cards), static_cast<QAbstractItemView*>(table)}) {
    stack->addWidget(v);
    v->setModel(model);
    v->setSelectionModel(selection);
    v->setSelectionMode(QAbstractItemView::ExtendedSelection);
    v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    v->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(v, &QWidget::customContextMenuRequested, this, [this, v](QPoint point) { menu(v, point); });
    auto* bar = v->verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this] { viewportTimer.start(); });
    connect(bar, &QScrollBar::sliderReleased, this, [this, bar] {
      if (bar->value() == bar->maximum()) goToEnd();
      else viewportTimer.start();
    });
  }
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  auto* h = table->horizontalHeader();
  h->setSectionsMovable(true);
  h->setSectionsClickable(true);
  h->setSortIndicatorShown(true);
  h->setSortIndicator(Model::Added, Qt::DescendingOrder);
  const int widths[] = {220, 110, 65, 100, 185, 154, 180, 165, 240, 280, 154, 100, 170, 145};
  for (int i = 0; i < Model::Columns; ++i) {
    h->resizeSection(i, widths[i]);
    h->setSectionHidden(i, i >= Model::Description);
  }
  h->moveSection(h->visualIndex(Model::Thumbnail), 0);
  h->moveSection(h->visualIndex(Model::Library), 2);
  defaultHeader = h->saveState();
  auto* adaptive = static_cast<AssetTable*>(table);
  connect(model, &QAbstractItemModel::modelReset, this, [adaptive] { adaptive->widest = {}; });
  connect(h, &QHeaderView::sectionResized, this, [adaptive, h](int col, int, int size) {
    if (adaptive->adjusting || col == Model::Library) return;
    adaptive->automatic = false;
    if (col == Model::Title && size > 0 && size < h->minimumSectionSize()) h->resizeSection(col, h->minimumSectionSize());
  });
  connect(h, &QHeaderView::sectionMoved, this, [adaptive] {
    if (!adaptive->adjusting) adaptive->automatic = false;
  });
  h->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(h, &QWidget::customContextMenuRequested, this, [=, this](QPoint p) { columns(h->mapToGlobal(p)); });
  connect(h, &QHeaderView::sectionClicked, this, &Catalog::sortBy);
  emptyPage = new QWidget(stack);
  auto* emptyLayout = new QVBoxLayout(emptyPage);
  emptyLayout->addStretch();
  empty = new QLabel(emptyPage);
  empty->setWordWrap(true);
  empty->setAlignment(Qt::AlignCenter);
  empty->setObjectName("emptyCatalog");
  empty->setTextFormat(Qt::PlainText);
  empty->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(empty, &QWidget::customContextMenuRequested, this, [this](QPoint point) {
    menu(nullptr, point);
  });
  emptyPage->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(emptyPage, &QWidget::customContextMenuRequested, this, [this](QPoint point) {
    menu(nullptr, empty->mapFrom(emptyPage, point));
  });
  emptyLayout->addWidget(empty);
  importButton = new QPushButton(tr("Import…"), emptyPage);
  importButton->setObjectName("emptyImport");
  emptyLayout->addWidget(importButton, 0, Qt::AlignHCenter);
  connect(importButton, &QPushButton::clicked, this, [this] { window->invoke("file.import"); });
  clearFilters = new QPushButton(tr("Clear Filters"), emptyPage);
  clearFilters->setObjectName("clearFilters");
  emptyLayout->addWidget(clearFilters, 0, Qt::AlignHCenter);
  emptyLayout->addStretch();
  stack->addWidget(emptyPage);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSizeConstraint(QLayout::SetNoConstraint);
  searchBar = new Search(this, owner, owner->options.safe);
  connect(clearFilters, &QPushButton::clicked, this, [this] {
    searchBar->showScope(searchBar->query.value("trash", "exclude") == "only");
    view()->setFocus();
  });
  layout->addWidget(searchBar);
  layout->addWidget(stack, 1);
  resizeCards();
  status = new QLabel(owner);
  status->setObjectName("assetCount");
  viewportTimer.setSingleShot(true);
  connect(&viewportTimer, &QTimer::timeout, this, [this] {
    if (!isTable()) resizeCards();
    // QListView can lay out inserted rows after the first scroll request.
    if (pendingScroll.isValid()) {
      const auto target = std::exchange(pendingScroll, QPersistentModelIndex{});
      if (selection->isRowSelected(target.row()) && selection->currentIndex().row() == target.row()) {
        view()->doItemsLayout();
        showCurrent();
      }
    }
    updateVisible();
  });
  connect(model, &Model::inserted, this, &Catalog::page);
  const auto refreshTip = [this] {
    if (!tipIndex.isValid() || pendingTip.isEmpty()) return;
    const auto global = QCursor::pos();
    const auto point = cards->viewport()->mapFromGlobal(global);
    if (QToolTip::isVisible() && QToolTip::text() == pendingTip && !isTable() &&
        fields.tooltips && window->settings().data.show_tooltips && cards->indexAt(point) == tipIndex &&
        cardLayout(tipIndex).info.contains(point))
      showCardTip(point, global);
  };
  connect(model, &Model::detailsReady, this, [this, refreshTip] {
    if (isTable()) viewportTimer.start();
    if (tipIndex.isValid() && model->details(tipIndex.row())) refreshTip();
  });
  connect(model, &Model::coverReady, this, [this, refreshTip](int row) {
    if (tipIndex.row() == row) refreshTip();
  });
  connect(model, &Model::stale, this, [this] {
    model->refreshPictures();
    window->drafts->reloadValues();
    // Resetting the model closes full view. Keep browsing until it closes.
    if (inspector && ((inspector->viewer && inspector->viewer->isVisible()) ||
                      (inspector->separate && inspector->separate->isVisible()))) return;
    reload();
    searchBar->refreshIndex();
  });
  connect(model, &Model::countChanged, this, &Catalog::updateStatus);
  for (auto* v : {static_cast<QAbstractItemView*>(cards), static_cast<QAbstractItemView*>(table)})
    connect(v, &QAbstractItemView::doubleClicked, this, [this] { inspector->open(false); });
  connect(model, &Model::failed, this, [this](const QString& msg) {
    window->warn(msg);
    if (!model->busy() && !model->rowCount()) {
      showEmpty(msg, false);
    }
    if (!model->more() && !model->busy()) cancel();
  });
  const auto changedSelection = [this] {
    updateDetails();
    viewportTimer.start();
    emit changed();
  };
  connect(selection, &QItemSelectionModel::currentChanged, this, changedSelection);
  connect(selection, &QItemSelectionModel::selectionChanged, this, [this, changedSelection] {
    // A new selection supersedes any IDs still being sought on later pages.
    if (!applyingRestore) {
      ++selectionVersion;
      seeking.clear();
      if (job == Restore) cancel();
    }
    firstPageSelection.clear();
    changedSelection();
  });
  qApp->installEventFilter(this);
}
void Catalog::applySensitive() {
  const auto& config = window->settings().data;
  model->configurePictures(config.blur_sensitive ? config.sensitive_tags : std::vector<std::string>{});
}
void Catalog::bind() {
  model->draftTags = [this](const QString& id) -> const TagKeys& { return window->drafts->projectedTags(id); };
  connect(window->drafts, &DraftQueue::committed, model, &Model::refreshPictures);
  connect(window->drafts, &DraftQueue::changed, this, [this](const QString& id) {
    if (model->filteringPictures() && !id.isEmpty()) emit model->picturesChanged();
  });
  connect(model, &Model::picturesReset, this, [this] { viewportTimer.start(); });
  connect(model, &Model::picturesChanged, this, [this] { view()->viewport()->update(); });
  searchBar->bind();
  updatePresets();
}
bool Catalog::isTable() const { return view() == table; }
QAbstractItemView* Catalog::view() const { return property("tableView").toBool() ? static_cast<QAbstractItemView*>(table) : cards; }
void Catalog::setTable(bool show) {
  setProperty("tableView", show);
  if (stack->currentWidget() != emptyPage) stack->setCurrentWidget(view());
  updatePresets();
  if (isVisible()) view()->setFocus();
  showCurrent();
  viewportTimer.start();
  emit changed();
}
void Catalog::showCurrent() {
  auto idx = selection->currentIndex();
  if (!idx.isValid()) return;
  int column = 0;
  if (isTable()) {
    auto* header = table->horizontalHeader();
    column = idx.column();
    if (header->isSectionHidden(column)) {
      for (int i = 0; i < header->count(); ++i) {
        column = header->logicalIndex(i);
        if (!header->isSectionHidden(column)) break;
      }
    }
  }
  const auto target = idx.siblingAtColumn(column);
  if (target != idx) selection->setCurrentIndex(target, QItemSelectionModel::NoUpdate);
  view()->scrollTo(target);
}
void Catalog::resizeCards() {
  auto* delegate = static_cast<CardDelegate*>(cards->itemDelegate());
  delegate->tags = tags;
  auto* list = static_cast<CardList*>(cards);
  const int lines = captionLines(fields, tags) + (searchBar->query.value("scope", "library") == "all" ? 1 : 0);
  list->distribute(edge, 32 + lines * (cards->fontMetrics().height() + 3), delegate->cell);
}
void Catalog::updatePresets() {
  const bool rows = isTable();
  const auto& presets = window->settings().data;
  const auto labels = heightLabels();
  const int current = rows ? heightChoice : edge;
  QString label = tr("%1 px").arg(current);
  for (int i = 0; i < 3; ++i)
    if (current == (rows ? presets.table_row_heights[i] : presets.thumbnail_sizes[i])) label = labels[i];
  searchBar->showSize(rows, label, rows && table->isColumnHidden(Model::Thumbnail));
}
void Catalog::chooseSize(int i) {
  if (isTable()) {
    showThumbnails(true);
    setRowHeight(window->settings().data.table_row_heights[i]);
    emit changed();
  } else setSize(window->settings().data.thumbnail_sizes[i]);
}
void Catalog::setCardFields(app::CardFields value) {
  fields = value;
  resizeCards();
  cards->viewport()->update();
  viewportTimer.start();
  emit changed();
}
QStringList Catalog::heightLabels() {
  return {tr("Small"), tr("Medium"), tr("Large")};
}
void Catalog::setRowHeight(int height) {
  heightChoice = height;
  if (isTable()) updatePresets();
  auto* header = table->verticalHeader();
  if (table->isColumnHidden(Model::Thumbnail)) header->resetDefaultSectionSize();
  else header->setDefaultSectionSize(height);
  viewportTimer.start();
}
void Catalog::showThumbnails(bool show) {
  table->setColumnHidden(Model::Thumbnail, !show);
  setRowHeight(heightChoice);
  if (isTable()) updateVisible();
}
void Catalog::setSize(int size) {
  edge = size;
  updatePresets();
  resizeCards();
  showCurrent();
  updateVisible();
  emit changed();
}
void Catalog::showTags(bool show) {
  tags = show;
  resizeCards();
  emit changed();
}
void Catalog::sortBy(int col) {
  const auto i = sortIndex(col);
  if (i == 5) {
    for (int j = 0; j < 5; ++j)
      if (key == names[j]) table->horizontalHeader()->setSortIndicator(sortable[j],
          dir == "asc" ? Qt::AscendingOrder : Qt::DescendingOrder);
    return;
  }
  const bool asc = key == names[i] ? dir == "desc" : col == Model::Title;
  setSort(col, asc ? Qt::AscendingOrder : Qt::DescendingOrder);
}
void Catalog::setSort(int column, Qt::SortOrder order) {
  const auto i = sortIndex(column);
  if (i == 5) return;
  table->horizontalHeader()->setSortIndicator(column, order);
  const QString next = order == Qt::AscendingOrder ? "asc" : "desc";
  const auto sort = searchBar->query.value("sort", search::Json::object());
  if (key == names[i] && dir == next && sort.value("key", "") == names[i] &&
      sort.value("dir", "") == next.toStdString())
    return;
  key = names[i];
  dir = next;
  searchBar->sort(key, dir);
  emit changed();
  if (!root.isEmpty()) reload();
}
void Catalog::capture(app::Workspace& space) const {
  inspector->capture(space);
  searchBar->capture(space);
  space.catalog_view = isTable() ? "table" : "cards";
  space.cards = fields;
  space.table_row_height = heightChoice;
  space.table_thumbnail = !table->isColumnHidden(Model::Thumbnail);
  space.thumbnail_size = edge;
  space.show_tags_on_cards = tags;
  space.table_header = static_cast<AssetTable*>(table)->automatic ? std::string{} :
      table->horizontalHeader()->saveState().toBase64().toStdString();
  space.sort_key = key.toStdString();
  space.sort_dir = dir.toStdString();
}
bool Catalog::restore(const app::Workspace& space, bool strict) {
  auto* h = table->horizontalHeader();
  auto* adaptive = static_cast<AssetTable*>(table);
  QScopedValueRollback guard(adaptive->adjusting, true);
  inspector->restore(space);
  searchBar->restore(space);
  const int height = app::workspace_height(space.table_row_height, window->settings().data.table_row_heights);
  if (space.adjusted || height != space.table_row_height) window->warn(tr("Invalid catalog settings were adjusted."));
  const auto bytes = QByteArray::fromBase64(QByteArray::fromStdString(space.table_header), QByteArray::AbortOnBase64DecodingErrors);
  // Import older headers section by section. Qt can accept a smaller
  // header but produce an inconsistent state on the next save.
  bool restored = false;
  if (!bytes.isEmpty() && !space.table_thumbnail.has_value()) {
    QStandardItemModel oldModel(0, Model::Thumbnail);
    QHeaderView old(Qt::Horizontal);
    old.setModel(&oldModel);
    if (old.restoreState(bytes) && h->restoreState(defaultHeader)) {
      for (int pos = 0; pos < old.count(); ++pos) {
        const int col = old.logicalIndex(pos);
        h->moveSection(h->visualIndex(col), pos + 1);
        const bool hidden = old.isSectionHidden(col);
        old.showSection(col);
        h->showSection(col);
        h->resizeSection(col, old.sectionSize(col));
        h->setSectionHidden(col, hidden);
      }
      restored = true;
    }
  } else if (!bytes.isEmpty()) {
    restored = h->restoreState(bytes) && h->count() == Model::Columns;
    if (!restored) {
      for (const int count : {Model::Library, Model::Changes}) {
        QStandardItemModel previous(0, count);
        QHeaderView old(Qt::Horizontal);
        old.setModel(&previous);
        if (!old.restoreState(bytes) || old.count() != count || !h->restoreState(defaultHeader)) continue;
        for (int pos = 0; pos < old.count(); ++pos) {
          const int col = old.logicalIndex(pos);
          h->moveSection(h->visualIndex(col), pos);
          const bool hidden = old.isSectionHidden(col);
          old.showSection(col);
          h->showSection(col);
          h->resizeSection(col, old.sectionSize(col));
          h->setSectionHidden(col, hidden);
        }
        restored = true;
        break;
      }
    }
  }
  if (!restored) {
    if (strict && !space.table_header.empty()) return false;
    h->restoreState(defaultHeader);
    if (!space.table_header.empty()) window->warn(tr("Cannot restore table columns. Using defaults."));
  }
  table->setColumnHidden(Model::Library, searchBar->query.value("scope", "library") != "all");
  // Qt restores alignment and selection highlighting together with widths.
  rules::styleView(table);
  adaptive->automatic = !restored;
  fields = space.cards;
  heightChoice = height;
  setTable(space.catalog_view == "table");
  showThumbnails(space.table_thumbnail.value_or(false));
  showTags(space.show_tags_on_cards);
  setSize(space.thumbnail_size);
  for (int i = 0; i < 5; ++i)
    if (space.sort_key == names[i]) setSort(sortable[i], space.sort_dir == "asc" ? Qt::AscendingOrder : Qt::DescendingOrder);
  return true;
}
void Catalog::open(const QString& path, const QString& id) {
  cancel();
  root = path;
  library = id;
  const auto& saved = window->settings().data.selected_assets;
  if (auto it = saved.find(id.toStdString()); !window->options.safe && it != saved.end())
    firstPageSelection = QString::fromStdString(it->second);
  removed = 0;
  searchBar->open(path, id);
  model->sources = {};
  table->hideColumn(Model::Library);
  resizeCards();
  model->start(root, library, key, dir);
  inspector->reset();
  stack->setCurrentWidget(view());
}
void Catalog::revealCreated(QString id) {
  if ((inspector->viewer && inspector->viewer->isVisible()) ||
      (inspector->separate && inspector->separate->isVisible())) {
    postponed = {id, QString::number(selectionVersion)};
    return;
  }
  cancel();
  seeking = id;
  reload();
}

void Catalog::refreshFiles(const QString& asset, const QString& changed) {
  model->invalidateFiles(library, asset);
  inspector->filesChanged(library, asset, changed);
  for (auto* host : {inspector->viewer.data(), inspector->separate.data()})
    if (host && host->isVisible())
      if (auto* pane = host->findChild<Inspector*>()) pane->filesChanged(library, asset, changed);
  updateVisible();
  model->checkIndex();
  searchBar->refreshIndex();
}

void Catalog::reload() {
  if (root.isEmpty()) return;
  // A copied asset can retain its ID in another library.
  for (const auto& idx : selection->selectedRows()) remaining.insert(model->row(idx.row()).identity());
  if (selection->currentIndex().isValid()) currentId = model->row(selection->currentIndex().row()).identity();
  if (selectionCount() == 1 && searchBar->needsReview()) {
    reviewRow = selection->selection().first().top();
    reviewTotal = model->total();
    nextReviewId = reviewRow + 1 < model->rowCount() ? model->row(reviewRow + 1).identity() : QString();
  }
  job = remaining.empty() && currentId.isEmpty() ? Idle : Restore;
  removed = 0;
  const auto& q = searchBar->query;
  auto sort = q.value("sort", search::Json::object());
  bool ranked = sort.value("key", "") == "relevance";
  auto* h = table->horizontalHeader();
  h->setSortIndicatorShown(!ranked);
  for (int i = 0; i < 5; ++i)
    if (sort.value("key", key.toStdString()) == names[i])
      h->setSortIndicator(
          sortable[i], sort.value("dir", dir.toStdString()) == "asc" ? Qt::AscendingOrder : Qt::DescendingOrder);
  const bool all = q.value("scope", "library") == "all";
  model->sources = all ? window->connections->available() : LibrarySet{};
  table->setColumnHidden(Model::Library, !all);
  resizeCards();
  model->start(root, library, key, dir, q.contains("sort") ? q : nullptr);
  stack->setCurrentWidget(view());
  updateDetails();
}
int Catalog::selectionCount() const {
  qsizetype n = 0;
  for (const auto& range : selection->selection()) n += range.height();
  return static_cast<int>(n);
}
QString Catalog::selectedAsset() const {
  const auto current = selection->currentIndex();
  if (current.isValid() && selection->isRowSelected(current.row())) return model->row(current.row()).id;
  if (selectionCount() == 1) return model->row(selection->selection().first().top()).id;
  // Closing during a reset must not turn a pending selection into a deselection.
  if (remaining.contains(currentId)) return currentId.section('/', -1);
  if (remaining.size() == 1) return remaining.begin()->section('/', -1);
  return firstPageSelection;
}
void Catalog::selectIds(const QSet<QString>& ids, bool trash, bool preserveQuery) {
  if (ids.empty()) return;
  const auto& q = searchBar->query;
  if (!preserveQuery && (!q.at("where").is_null() || q.value("trash", "exclude") != (trash ? "only" : "exclude") ||
      q.value("scope", "library") != "library")) searchBar->showScope(trash);
  cancel();
  selection->clear();
  for (const auto& id : ids) remaining.insert(library + "/" + id);
  currentId = library + "/" + *ids.begin();
  job = Restore;
  page(0);
}
bool Catalog::foreignSelection() const {
  if (model->sources.refs.empty()) return false;
  for (const auto& range : selection->selection())
    for (int i = range.top(); i <= range.bottom(); ++i)
      if (model->row(i).library != library) return true;
  return false;
}
void Catalog::copyIds() {
  QStringList ids;
  for (const auto& idx : selection->selectedRows()) ids << model->row(idx.row()).id;
  if (!ids.empty()) QApplication::clipboard()->setText(ids.join('\n'));
}
bool Catalog::traversing() const { return job != Idle; }
void Catalog::cancel() {
  model->cancelBatch();
  job = Idle;
  firstPageSelection.clear();
  reviewRow = -1;
  nextReviewId.clear();
  remaining.clear();
  currentId.clear();
  updateStatus();
}
void Catalog::selectEverything() { cancel(); job = SelectAll; page(model->rowCount()); }
void Catalog::goToEnd() { cancel(); job = End; page(model->rowCount()); }
void Catalog::showEmpty(const QString& text, bool filtered) {
  empty->setText(text);
  emptyPage->setAccessibleDescription(text);
  importButton->hide();
  clearFilters->setVisible(filtered);
  stack->setCurrentWidget(emptyPage);
}
void Catalog::page(int first) {
  const int n = model->rowCount();
  // Startup never uses the multi-page Restore traversal or reports a missing ID.
  if (first == 0 && !model->busy() && !firstPageSelection.isEmpty()) {
    const auto saved = std::exchange(firstPageSelection, QString{});
    for (int i = 0; i < n; ++i) {
      const auto& asset = model->row(i);
      if (asset.library != library || asset.id != saved || asset.trashed) continue;
      pendingScroll = model->index(i, 0);
      selection->setCurrentIndex(pendingScroll, QItemSelectionModel::ClearAndSelect);
      break;
    }
  }
  if (!n && !model->busy()) {
    const auto& q = searchBar->query;
    if (searchBar->invalidQuery()) showEmpty({}, false);
    else if (searchBar->needsReview() && q.at("where").contains("field") && q.value("trash", "exclude") == "exclude")
      showEmpty(tr("Nothing needs review."), true);
    else if (!q.at("where").is_null()) showEmpty(tr("No assets match the current filters."), true);
    else if (q.value("trash", "exclude") == "only") showEmpty(tr("Trash is empty."), false);
    else {
      showEmpty(tr("This library is empty"), false);
      importButton->show();
    }
  }
  if (!seeking.isEmpty()) {
    for (int i = first; i < n; ++i) {
      if (model->row(i).library != library || model->row(i).id != seeking) continue;
      seeking.clear();
      cancel();
      selection->setCurrentIndex(model->index(i, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      showCurrent();
      break;
    }
    if (!seeking.isEmpty() && !model->more() && !model->busy())
      emit hiddenAsset(std::exchange(seeking, {}));
    if (!seeking.isEmpty() && model->more() && !model->busy()) model->fetch(true);
  }
  if (job == Restore) {
    QScopedValueRollback guard(applyingRestore, true);
    QItemSelection found;
    int run = -1;
    for (int i = first; i < n; ++i) {
      const auto id = model->row(i).identity();
      if (remaining.remove(id)) {
        if (run < 0) run = i;
      } else if (run >= 0) {
        found.select(model->index(run, 0), model->index(i-1, Model::Columns-1));
        run = -1;
      }
      if (id == currentId) {
        currentId.clear();
        selection->setCurrentIndex(model->index(i, 0), QItemSelectionModel::NoUpdate);
        showCurrent();
      }
    }
    if (run >= 0) found.select(model->index(run, 0), model->index(n-1, Model::Columns-1));
    if (!found.empty()) selection->select(found, QItemSelectionModel::Select);
    // After a decision the next asset moves into the old slot. Stop as soon as
    // that neighbor is found, even when the result spans many more pages.
    if (reviewRow >= 0 && !remaining.empty() && n &&
        ((!model->more() && !model->busy()) ||
         (model->total() >= 0 && model->total() < reviewTotal && reviewRow < n &&
          model->row(reviewRow).identity() == nextReviewId))) {
      const auto next = model->index(std::min(reviewRow, n - 1), 0);
      selection->setCurrentIndex(next, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      showCurrent();
      remaining.clear();
      currentId.clear();
    }
    if (remaining.empty() && currentId.isEmpty()) {
      reviewRow = -1;
      nextReviewId.clear();
      job = Idle;
      updateDetails();
    }
  }
  if (job != Idle && (model->more() || model->busy())) {
    updateStatus();
    if (!model->busy()) {
      if (job == End || job == SelectAll) model->fetchBatch();
      else model->fetch(true);
    }
    return;
  }
  const auto operation = job;
  job = Idle;
  if (operation == Restore) {
    reviewRow = -1;
    nextReviewId.clear();
    removed = static_cast<int>(remaining.size());
    remaining.clear();
    currentId.clear();
  }
  if (n && operation == SelectAll) {
    QItemSelection all(model->index(0, 0), model->index(n-1, Model::Columns-1));
    selection->select(all, QItemSelectionModel::ClearAndSelect);
  }
  if (n && operation == End) {
    view()->setCurrentIndex(model->index(n-1, 0));
    view()->scrollToBottom();
  }
  updateStatus();
  viewportTimer.start();
  if (operation == Restore) updateDetails();
  if (operation != Idle) emit traversalDone();
  emit changed();
}
void Catalog::updateStatus() {
  if (root.isEmpty()) { status->clear(); return; }
  const bool trash = searchBar->query.value("trash", "exclude") == "only";
  window->updateLibraryLabel();
  auto total = model->total() < 0 ? model->total() == -1 ? tr("counting…") : tr("Count unavailable")
                                  : QLocale().toString(model->total());
  if (job != Idle) {
    auto message = job == SelectAll ? tr("Selecting… %1 of %2") : tr("Loading… %1 of %2");
    // One update per page: recording them would evict useful messages from the history.
    status->setText(message.arg(QLocale().toString(model->loaded()), total));
    return;
  }
  if (model->total() >= 0) total = tr("%1 assets").arg(total);
  if (trash) total = tr("Trash · %1").arg(total);
  else if (removed) total += tr(" · %1 deselected").arg(removed);
  window->setStatus(status, total);
}
void Catalog::updateDetails() {
  if (!inspector || job == Restore) return;
  QString id;
  if (selectionCount() == 1) {
    const auto current = selection->selection().first().top();
    if (current >= 0 && current < model->rowCount() && model->row(current).library == library) id = model->row(current).id;
  }
  const auto previous = inspector->editedAsset();
  if (!previous.isEmpty() && previous != id && !inspector->flushInputs()) {
    // Invalid input cannot be projected. Keep its editor available for repair.
    for (int i = 0; i < model->rowCount(); ++i)
      if (model->row(i).library == library && model->row(i).id == previous) {
        selection->setCurrentIndex(model->index(i, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        return;
      }
  }
  window->drafts->select(id);
  inspector->select();
}
QPair<int,int> Catalog::visibleRange() const {
  int first = 0, last = -1;
  if (!model->rowCount() || stack->currentWidget() == emptyPage) return {first, last};
  if (isTable()) {
    first = std::max(0, table->rowAt(0));
    last = table->rowAt(table->viewport()->height() - 1);
    if (last < 0) last = model->rowCount() - 1;
  } else {
    const auto grid = cards->gridSize();
    const int across = static_cast<CardList*>(cards)->columns;
    const int top = cards->verticalScrollBar()->value();
    first = top / grid.height() * across;
    last = ((top + cards->viewport()->height() - 1) / grid.height() + 1) * across - 1;
  }
  return {first, std::min(last, model->rowCount() - 1)};
}
void Catalog::updateVisible() {
  if (root.isEmpty() || !isVisible()) return;
  const auto [first, last] = visibleRange();
  if (isTable()) static_cast<AssetTable*>(table)->fitColumns(first, last);
  if (!model->rowCount()) return;
  const bool enabled = !isTable() || !table->isColumnHidden(Model::Thumbnail);
  const int pixels = (isTable() ? heightChoice : cards->gridSize().width() - 26) * view()->devicePixelRatioF() > 256 ? 512 : 256;
  if (model->filteringPictures()) {
    model->inspected.clear();
    auto include = [this](Inspector* pane) {
      if (pane && pane->row >= 0 && pane->row < model->rowCount()) model->inspected.insert(pane->row);
    };
    include(inspector);
    for (auto* host : {inspector->viewer.data(), inspector->separate.data()})
      if (host && host->isVisible()) include(host->findChild<Inspector*>());
  }
  model->visible(first, last, enabled ? pixels : 0, isTable() || tags, selection->currentIndex().row(),
                 !isTable() && fields.tooltips && window->settings().data.show_tooltips ? tipIndex.row() : -1);
  if (job == Idle && model->more() && !view()->verticalScrollBar()->isSliderDown() &&
      last + std::min(model->pageSize, last-first+1) >= model->rowCount())
    model->fetch();
}
CardLayout Catalog::cardLayout(const QModelIndex& index) const {
  return CardLayout(cards->visualRect(index), cards->font(), model->row(index.row()), fields, edge, tags);
}

void Catalog::showCardTip(QPoint point, QPoint global) {
  const auto index = cards->indexAt(point);
  tipIndex = QModelIndex();
  if (index.isValid()) {
    const auto z = cardLayout(index);
    const auto hit = z.hit(point);
    const auto* metadata = model->details(index.row());
    auto text = z.tooltip(hit.part, model->row(index.row()), metadata);
    if (!text.isEmpty()) {
      if (hit.part == CardLayout::Info) {
        if (const auto* cover = model->cover(index.row())) {
          if (cover->isModel()) text += "\n" + tr("3D model thumbnail");
          else if (cover->kind == Cover::ModelIssue || cover->kind == Cover::Retry) text += "\n" + cover->reason;
        }
        text = "<nobr>" + text.toHtmlEscaped().replace('\n', "<br>") + "</nobr>";
        tipIndex = index;
        pendingTip = text;
        if (!metadata) viewportTimer.start();
      } else if (Qt::mightBeRichText(text)) {
        text = Qt::convertFromPlainText(text);
      }
      QToolTip::showText(global, text, cards->viewport(), hit.box);
      return;
    }
  }
  QToolTip::hideText();
}

bool Catalog::eventFilter(QObject* source, QEvent* event) {
  const auto type = event->type();
  if (type == QEvent::Polish) rules::styleView(qobject_cast<QWidget*>(source));
  // This filter is installed on qApp. Keep tooltips and accessibility data intact.
  if (type == QEvent::ToolTip && (!window->settings().data.show_tooltips ||
                                  (source == cards->viewport() && !fields.tooltips))) {
    event->ignore();
    return true;
  }
  if (source == cards->viewport()) {
    if (type == QEvent::Leave) tipIndex = QModelIndex();
    if (type == QEvent::ToolTip) {
      auto* help = static_cast<QHelpEvent*>(event);
      showCardTip(help->pos(), help->globalPos());
      return true;  // Never fall through to the table's Title tooltip.
    }
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      const QPoint point = mouse->position().toPoint();
      const auto index = cards->indexAt(point);
      if (mouse->button() == Qt::LeftButton && index.isValid() &&
          cardLayout(index).hit(point).part == CardLayout::Info) {
        cancel();
        selection->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
        auto* dock = window->findChild<QDockWidget*>("details");
        dock->show();
        dock->raise();
        return true;
      }
    }
  }
#ifdef AM_WITH_RENDER3D
  if (source == this && (type == QEvent::Hide || type == QEvent::Show))
    model->prioritizeView(this, type == QEvent::Hide);
#endif
  if (type == QEvent::MouseButtonPress || type == QEvent::Wheel || type == QEvent::KeyPress) {
    auto* w = qobject_cast<QWidget*>(source);
    if (w && w->window() == window && job != Idle) {
      const bool escape = type == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape;
      // A Return propagated from the search field can follow its own reload.
      // Only a replacement selection or explicit cancellation supersedes Restore.
      if (job != Restore || escape) cancel();
      if (escape) return true;
    }
  }
  if (source == cards || source == table || source == cards->viewport() || source == table->viewport()) {
    if (type == QEvent::Resize || type == QEvent::Show || type == QEvent::DevicePixelRatioChange) viewportTimer.start();
    if (type == QEvent::KeyPress) {
      auto* e = static_cast<QKeyEvent*>(event);
      if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !e->modifiers() && selectionCount()) {
        window->invoke("asset.open");
        return true;
      }
      if (e->matches(QKeySequence::SelectAll)) { selectEverything(); return true; }
      if (e->key() == Qt::Key_End && !(e->modifiers() & Qt::ShiftModifier)) { goToEnd(); return true; }
      if (e->key() == Qt::Key_Home && model->rowCount() && !e->modifiers()) {
        view()->setCurrentIndex(model->index(0, 0));
        view()->scrollToTop();
        return true;
      }
    }
  }
  return QWidget::eventFilter(source, event);
}
void Catalog::columns(QPoint at) {
  auto* menu = new QMenu(this);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  auto* h = table->horizontalHeader();
  for (int i = 0; i < Model::Columns; ++i) {
    auto* action = menu->addAction(model->headerData(i, Qt::Horizontal, Qt::DisplayRole).toString());
    action->setCheckable(true);
    action->setChecked(!h->isSectionHidden(i));
    action->setEnabled(i != Model::Library && (h->isSectionHidden(i) || h->hiddenSectionCount() + 1 < h->count()));
    connect(action, &QAction::toggled, this, [this,h,i](bool enabled) {
      if (i == Model::Thumbnail) showThumbnails(enabled);
      else h->setSectionHidden(i, !enabled);
    });
  }
  auto* heights = menu->addMenu(tr("Row Height"));
  auto* group = new QActionGroup(heights);
  const auto labels = heightLabels();
  for (int i = 0; i < labels.size(); ++i) {
    const int height = window->settings().data.table_row_heights[i];
    auto* choice = heights->addAction(labels[i]);
    group->addAction(choice);
    choice->setCheckable(true);
    choice->setChecked(heightChoice == height);
    connect(choice, &QAction::triggered, this, [this, height] { showThumbnails(true); setRowHeight(height); emit changed(); });
  }
  menu->popup(at);
}
void Catalog::menu(QAbstractItemView* v, QPoint point) {
  auto idx = v ? v->indexAt(point) : QModelIndex{};
  if (v == cards && idx.isValid() && !cards->visualRect(idx).adjusted(5, 5, -5, -5).contains(point))
    idx = {};
  if (idx.isValid() && !selection->isSelected(idx)) v->setCurrentIndex(idx);
  QWidget* surface = v ? v->viewport() : empty;
  auto* menu = new QMenu(surface);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->setToolTipsVisible(true);
  menu->setObjectName("assetMenu");
  if (idx.isValid()) {
    QAction* separator = nullptr;
    for (auto* item : window->catalogActions) {
      if (item->isSeparator()) { separator = item; continue; }
      if (!item->isVisible()) continue;
      if (separator && !menu->isEmpty()) menu->addAction(separator);
      separator = nullptr;
      menu->addAction(item);
    }
  }
  else menu->addAction(window->actions.at("asset.new"));
  menu->popup(surface->mapToGlobal(point));
}
