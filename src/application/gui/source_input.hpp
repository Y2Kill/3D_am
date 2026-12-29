#pragma once
#include <QWidget>
#include <nlohmann/json.hpp>

class DraftQueue;
class QComboBox;
class QLineEdit;
class QVBoxLayout;

struct TelegramAddress {
  QString name, url;
  bool message = false;
};
TelegramAddress parseTelegram(QString text);
QString sourceKind(const QString& kind);
QString sourceText(const nlohmann::json& row);
// The host names a web address. Other addresses are shown whole.
QString addressText(const QString& url);
// The wheel scrolls the form past a field unless the user is editing it.
void ignoreIdleWheel(QWidget* field);
void showAddress(QVBoxLayout*, QString label, QString url);

class SourceInput final : public QWidget {
  Q_OBJECT
 public:
  SourceInput(DraftQueue*, const std::string& preferred, const nlohmann::json& initial = {});
  nlohmann::json value() const;
  QString validate();
  QComboBox* kind;
  QLineEdit *name, *url;
 signals:
  void changed();
 private:
  void resizeEvent(QResizeEvent*) override;
  void fill(QString type, QString title, QString address);
  void normalize();
  bool parseName = false, parseUrl = false;
  bool blocked = false;
};
