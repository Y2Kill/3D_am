#pragma once

#include <QIcon>
#include <string_view>

class QLabel;

namespace icons {
// Hypothesis: logical size in widgets and pen width in Lucide's 24-unit viewport.
inline constexpr int side = 16;
inline constexpr qreal stroke = 2;

enum class Name {
#include "icon_names.inc"
};
// States keep their color and add it to the shape and text. Plain drawings use the text color.
QIcon get(Name name, bool plain = false);
QIcon command(std::string_view id);
// Keeps captions aligned in lists where only some rows have a drawing.
QIcon aligned(const QIcon& icon);
QLabel* label(const QIcon& symbol, int size = side);
QIcon application();
}  // namespace icons
