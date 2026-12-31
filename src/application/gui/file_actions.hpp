#pragma once
#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QDialog>
#include <QSet>
#include <QMap>
#include <nlohmann/json.hpp>
#include <stop_token>
#include <optional>
#include <functional>
#include <memory>

class Inspector;
struct JobRow;
class MainWindow;
class QLineEdit;
class QTreeWidget;
class QLabel;
class QPushButton;
class QVBoxLayout;
class FileActions;

class NewAsset final : public QDialog {
  Q_OBJECT
 public:
  explicit NewAsset(FileActions*);
  void reject() override;
  void checking(bool active, const QString& error = {});
  QLineEdit* title;
  QStringList paths;
  nlohmann::json tags = nlohmann::json::array(), categories = nlohmann::json::array();
 private:
  void classification(QVBoxLayout*, bool category);
  void append(QStringList);
  FileActions* actions;
  QTreeWidget* list;
  QWidget* form;
  QLabel* problem;
  QPushButton *create, *cancel, *stop;
  std::function<void()> finishTags;
};

class FileActions final : public QObject {
  Q_OBJECT
 public:
  explicit FileActions(MainWindow*);
  void reset();
  Inspector* activePane() const;
  QStringList warnings(const JobRow&) const;
  QString reason(const Inspector* pane = nullptr) const;
  bool busy(QString asset, QString except = {}) const;
#ifdef AM_WITH_RENDER3D
  void turn(QString key, QString code);
  QString orientation(const QString& key, const QString& fallback) const;
  void saveAxis(Inspector*, bool all);
 signals:
  void orientationChanged(QString key);
 public:
#endif
  void start(QString action, Inspector* pane = nullptr, QString file = {}, QStringList paths = {});
  void watch(QWidget* area, Inspector*, std::function<void(QStringList)> accept);
  static QDialog* confirmation(QWidget*, QString caption, QString question, const QStringList& notes,
                               QString acceptText, bool duplicates = false, bool safe = false);
  void cancel(bool creationOnly = false);
  bool preparing() const { return !checking.isEmpty(); }
  void refresh();
  void stop();
  void warn(const QString& message);
  static std::optional<QStringList> groupNames(const nlohmann::json&, const std::string& file,
                                                const nlohmann::json& expected);
  static QString failure(const std::string& message, const std::string& detail, const nlohmann::json&);
 private:
  friend class NewAsset;
  friend class WorkingCopies;
  QStringList pick(bool replace);
  void create(NewAsset*);
  struct Operation;
  using Work = std::shared_ptr<Operation>;
  void check(Work, bool confirmed);
  void complete(Work, bool confirmed, QString error);
  void finish(Work, QString error = {});
  void records();
  MainWindow* window;
  QThreadPool workers;
  QMap<QString, Work> checking;
#ifdef AM_WITH_RENDER3D
  struct Choice { QString code; quint64 sequence; };
  QMap<QString, Choice> choices;
  QMap<QString, quint64> saving;
  quint64 sequence = 0;
#endif
  QMap<QString, quint64> creations;
  QSet<QString> observed;
  QMap<QString, QString> submitted, originalNames;
  QPushButton* show;
  QLabel* hidden;
  QString hiddenId, lastProblem;
};
