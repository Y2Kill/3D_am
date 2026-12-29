#pragma once

#include <QColor>
#include <algorithm>
#include <cmath>

inline const QColor warningBadge(112, 54, 12);
inline const QColor badgeInk(Qt::white);
inline const QColor modelBadge(34, 34, 34, 221);
inline const QColor modelBadgeInk(Qt::white);
inline const QColor infoBadge(Qt::black);

inline double relativeLuminance(QColor color) {
  const auto linear = [](double c) {
    return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
  };
  return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
}

inline double contrastRatio(QColor first, QColor second) {
  const auto a = relativeLuminance(first), b = relativeLuminance(second);
  return (std::max(a, b) + .05) / (std::min(a, b) + .05);
}
