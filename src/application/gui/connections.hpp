#pragma once
#include "session.hpp"
#include <QThreadPool>
#include <QTimer>

namespace query = am::catalog::query;

// Immutable membership for one search (including all subsequent cursor pages).
struct LibrarySet {
  std::vector<query::LibraryRef> refs;
  std::map<std::string, query::OpenPolicy::Reader> handles;
  am::Result<query::Json> run(const query::MultiQuery&, const query::Json&, std::stop_token) const;
};

// Windows paths differ only by case or a trailing slash. Defined in libraries.cpp.
bool sameFolder(const std::filesystem::path&, const std::filesystem::path&);

class Connections final : public QObject {
  Q_OBJECT
 public:
  explicit Connections(QObject* parent = nullptr);
  ~Connections() override;
  query::OpenPolicy policy;
  void sync(const app::LibraryList&, bool retry = false);
  void adopt(const query::LibraryRef&, query::OpenPolicy::Reader);
  void retry(const std::string&);
  bool opening(const std::string&) const;
  LibrarySet available() const;
  QString reason(const std::string&) const;
  void poll();
 signals:
  void changed();
  void lost(QString id);
 private:
  struct Entry {
    query::LibraryRef ref;
    query::OpenPolicy::Reader reader;
    QString error;
    std::stop_source stop;
    bool checking = false;
  };
  void start(Entry&);
  std::map<std::string, Entry> entries;
  QThreadPool workers;
  QTimer timer;
};
