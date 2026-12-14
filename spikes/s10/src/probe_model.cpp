#include "probe_model.hpp"

#include <algorithm>

ProbeModel::ProbeModel(int total, int page, QObject* parent)
    : QAbstractListModel(parent), total_(total), page_(page) {}

int ProbeModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : loaded_;
}

QVariant ProbeModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() >= loaded_) return {};
  if (role == Qt::DisplayRole) return QStringLiteral("asset-%1").arg(index.row());
  return {};
}

bool ProbeModel::canFetchMore(const QModelIndex& parent) const {
  return !parent.isValid() && loaded_ < total_;
}

void ProbeModel::fetchMore(const QModelIndex& parent) {
  if (parent.isValid()) return;
  const int add = std::min(page_, total_ - loaded_);
  if (add <= 0) return;
  beginInsertRows({}, loaded_, loaded_ + add - 1);
  loaded_ += add;
  endInsertRows();
  ++fetches_;
}
