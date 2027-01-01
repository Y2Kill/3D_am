#include "icons.hpp"
#include "window_rules.hpp"

#include <QApplication>
#include <QIconEngine>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>

namespace icons {
namespace {
enum class Op { Move, Line, Arc, Quad, Cubic, Close, Rect, Circle, Dot, End };
struct Step {
  Op op;
  qreal a = 0, b = 0, c = 0, d = 0, e = 0, f = 0;
};
constexpr Step steps[] = {
#include "lucide_tables.inc"
};

QColor stateColor(Name name, const QPalette& p) {
  switch (name) {
    case Name::TriangleAlert: return rules::warningColor(p);
    case Name::CircleX: return rules::errorColor(p);
    case Name::CircleCheck: return rules::successColor(p);
    case Name::CircleHelp: return rules::questionColor(p);
    default: return p.text().color();
  }
}

class Engine final : public QIconEngine {
 public:
  Engine(Name name, bool plain) : shape(name), plain(plain) {
    for (auto* step = steps + static_cast<int>(name); step->op != Op::End; ++step) {
      const auto [op, a, b, c, d, e, f] = *step;
      switch (op) {
        case Op::Move: path.moveTo(a, b); break;
        case Op::Line: path.lineTo(a, b); break;
        case Op::Arc: path.arcTo(a, b, c, d, e, f); break;
        case Op::Quad: path.quadTo(a, b, c, d); break;
        case Op::Cubic: path.cubicTo(a, b, c, d, e, f); break;
        case Op::Close: path.closeSubpath(); break;
        case Op::Rect: path.addRoundedRect(QRectF(a, b, c, d), e, e); break;
        case Op::Circle: path.addEllipse(QPointF(a, b), c, c); break;
        case Op::Dot: dots.addEllipse(QPointF(a, b), c, c); break;
        case Op::End: break;
      }
    }
  }
  Engine* clone() const override { return new Engine(*this); }

  void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
    const auto group = mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active;
    const auto role = mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text;
    const auto colors = QApplication::palette();
    const auto color = mode == QIcon::Normal && !plain ? stateColor(shape, colors) : colors.color(group, role);
    const auto scale = qMin(rect.width(), rect.height()) / 24.0;
    p->save();
    p->translate(QRectF(rect).center());
    p->scale(scale, scale);
    p->translate(-12, -12);
    p->setRenderHint(QPainter::Antialiasing);
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->drawPath(path);
    if (!dots.isEmpty()) {
      p->setBrush(color);
      p->drawPath(dots);
    }
    p->restore();
  }
  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
    return scaledPixmap(size, mode, state, 1);
  }
  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
    QPixmap result(size * scale);
    result.fill(Qt::transparent);
    result.setDevicePixelRatio(scale);
    QPainter painter(&result);
    paint(&painter, QRect(QPoint(), size), mode, state);
    painter.end();
    return result;
  }

 private:
  Name shape;
  bool plain;
  QPainterPath path, dots;
};

class IconLabel final : public QLabel {
 public:
  IconLabel(const QIcon& icon, int size) : symbol(icon) { setFixedSize(size, size); }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    symbol.paint(&p, rect(), Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
  }

 private:
  const QIcon symbol;
};
}  // namespace

QLabel* label(const QIcon& symbol, int size) { return new IconLabel(symbol, size); }
QIcon get(Name name, bool plain) { return QIcon(new Engine(name, plain)); }
QIcon aligned(const QIcon& icon) {
  if (!icon.isNull()) return icon;
  QPixmap blank(side, side);
  blank.fill(Qt::transparent);
  return QIcon(blank);
}

QIcon command(std::string_view id) {
  static constexpr struct { std::string_view id; Name name; } bindings[] = {
      {"file.import", Name::Import}, {"asset.new", Name::SquarePlus},
      {"workspace.switch", Name::PanelsTopLeft}, {"tools.palette", Name::Command},
      {"file.settings", Name::Settings}, {"asset.open", Name::Eye},
      {"asset.new_window", Name::AppWindow}, {"asset.open_copy", Name::ExternalLink},
      {"asset.edit_details", Name::Pencil}, {"asset.bulk", Name::Pencil},
      {"asset.add_files", Name::FilePlus}, {"asset.mark", Name::Flag},
      {"asset.clear_mark", Name::FlagOff}, {"asset.copy_id", Name::Copy},
      {"search.copy", Name::Copy}, {"help.copyReport", Name::Copy},
      {"asset.export", Name::FolderOutput}, {"asset.trash", Name::Trash2},
      {"library.empty_trash", Name::Trash2}, {"asset.restore", Name::Undo2},
      {"library.backup", Name::Archive}, {"library.restore", Name::ArchiveRestore},
      {"library.jobs", Name::ListChecks}, {"view.pending", Name::TriangleAlert},
      {"search.focus", Name::Search}, {"search.build", Name::ListFilter},
      {"help.guide", Name::CircleHelp}, {"help.bug", Name::Bug}};
  for (const auto& binding : bindings)
    if (binding.id == id) return get(binding.name, binding.name == Name::CircleHelp);
  return {};
}

QIcon application() {
  QIcon icon;
  for (int size : {16, 20, 24, 32, 40, 48, 64, 256})
    icon.addFile(QStringLiteral(":/icons/am-%1.png").arg(size), QSize(size, size));
  return icon;
}
}  // namespace icons
