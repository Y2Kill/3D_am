#pragma once
#include <QAbstractListModel>

// Lazy list model: reports rows in pages so the view pulls data on demand.
class ProbeModel final : public QAbstractListModel {
  Q_OBJECT
 public:
  ProbeModel(int total, int page, QObject* parent = nullptr);
  int rowCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  bool canFetchMore(const QModelIndex& parent) const override;
  void fetchMore(const QModelIndex& parent) override;
  int fetches() const { return fetches_; }

 private:
  int total_;
  int page_;
  int loaded_ = 0;
  int fetches_ = 0;
};
