#include "source_input.hpp"
#include "draft_queue.hpp"
#include "inspector.hpp"
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <limits>
#include <QLineEdit>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QStandardItemModel>
#include <QUrl>
#include <QVBoxLayout>

using J = nlohmann::json;
TelegramAddress parseTelegram(QString text) {
  text = text.trimmed();
  static const QRegularExpression handle(R"(^@([\p{L}\p{N}_]+)$)");
  static const QRegularExpression channel(R"(^(?:https://)?t\.me/(?:s/)?([\p{L}\p{N}_]+)(/[0-9]+)?$)");
  static const QRegularExpression invite(R"(^(?:https://)?t\.me/(?:c/|joinchat/|\+)\S+$)");
  const auto address = text.startsWith("https://") ? text : "https://" + text;
  if (invite.match(text).hasMatch()) return {{}, address};
  auto match = handle.match(text);
  if (!match.hasMatch()) match = channel.match(text);
  if (!match.hasMatch()) return {text, {}};
  const auto name = match.captured(1);
  if (match.lastCapturedIndex() > 1) return {name, address, true};
  return {name, "https://t.me/" + name};
}

QString sourceKind(const QString& kind) {
  if (kind == "telegram_channel") return Inspector::tr("Telegram channel");
  if (kind == "website") return Inspector::tr("Website");
  if (kind == "marketplace") return Inspector::tr("Marketplace");
  if (kind == "person") return Inspector::tr("Person");
  if (kind == "local_collection") return Inspector::tr("Local collection");
  if (kind == "unknown") return Inspector::tr("Unknown");
  return kind;
}

QString sourceText(const J& row) {
  QStringList parts{sourceKind(QString::fromStdString(row.value("kind", "")))};
  for (auto key : {"name", "url"})
    if (!row.value(key, "").empty()) parts << QString::fromStdString(row.at(key).get<std::string>());
  return parts.join(" · ");
}

QString addressText(const QString& url) {
  const auto host = QUrl(url, QUrl::StrictMode).host();
  return host.isEmpty() ? url : host;
}

void ignoreIdleWheel(QWidget* field) {
  class Guard final : public QObject {
   public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override {
      if (event->type() != QEvent::Wheel || static_cast<QWidget*>(watched)->hasFocus()) return false;
      event->ignore();
      return true;
    }
  };
  // The default policy would focus the field before the event arrives.
  field->setFocusPolicy(Qt::StrongFocus);
  field->installEventFilter(new Guard(field));
}

SourceInput::SourceInput(DraftQueue* queue, const std::string& preferred, const J& initial) {
  auto* row = new QHBoxLayout(this);
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
  row->setContentsMargins(0, 0, 0, 0);
  kind = new QComboBox;
  kind->setObjectName("sourceKind");
  kind->setAccessibleName(tr("Source type"));
  kind->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  for (auto type : app::source_kinds) {
    const auto code = QString::fromUtf8(type.data(), qsizetype(type.size()));
    kind->addItem(sourceKind(code), code);
  }
  ignoreIdleWheel(kind);
  row->addWidget(kind);
  auto make = [row](QString key, QString title) {
    auto* edit = new QLineEdit;
    edit->setObjectName(key);
    edit->setAccessibleName(title);
    edit->setPlaceholderText(title);
    edit->setMinimumWidth(0);
    edit->setMaxLength(std::numeric_limits<int>::max());
    row->addWidget(edit, 1);
    return edit;
  };
  name = make("sourceName", tr("Source name"));
  url = make("sourceUrl", tr("Source link"));
  url->setPlaceholderText(tr("https://example.com/page"));
  if (initial.contains("kind"))
    fill(QString::fromStdString(initial.at("kind").get<std::string>()),
         QString::fromStdString(initial.value("name", "")), QString::fromStdString(initial.value("url", "")));
  else fill(QString::fromStdString(preferred), {}, {});
  kind->setProperty("inputBase", kind->currentIndex());
  name->setProperty("inputBase", name->text());
  url->setProperty("inputBase", url->text());
  // QLineEdit may reconnect its completion handler on focus changes. Its
  // replacement text must always be the name, regardless of signal order.
  class Names final : public QCompleter {
   public:
    using QCompleter::QCompleter;
    QString pathFromIndex(const QModelIndex& index) const override {
      return index.data(Qt::UserRole).toStringList().value(1);
    }
  };
  auto* hints = new Names(this);
  hints->setCaseSensitivity(Qt::CaseInsensitive);
  hints->setFilterMode(Qt::MatchContains);
  name->setCompleter(hints);
  auto* model = queue->findChild<QStandardItemModel*>("sourceHints");
  if (!model) {
    model = new QStandardItemModel(queue);
    model->setObjectName("sourceHints");
    auto refresh = [queue, model] {
      model->clear();
      for (const auto& item : queue->sources) {
        const auto title = QString::fromStdString(item.name);
        const auto type = QString::fromStdString(item.kind);
        const auto address = QString::fromStdString(item.url);
        auto* entry = new QStandardItem((title.isEmpty() ? address : title) + " · " + sourceKind(type) +
                                        (title.isEmpty() || address.isEmpty() ? QString() : " · " + address));
        entry->setData(QStringList{type, title, address}, Qt::UserRole);
        model->appendRow(entry);
      }
    };
    connect(queue, &DraftQueue::sourcesReady, model, refresh);
    refresh();
  }
  hints->setModel(model);
  connect(hints, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& index) {
    const auto fields = index.data(Qt::UserRole).toStringList();
    if (fields.size() == 3) fill(fields[0], fields[1], fields[2]);
  });
  connect(name, &QLineEdit::textChanged, this, [this] { parseName = true; emit changed(); });
  connect(url, &QLineEdit::textChanged, this, [this] { parseUrl = true; emit changed(); });
  for (auto* edit : {name, url}) connect(edit, &QLineEdit::editingFinished, this, &SourceInput::normalize);
  connect(kind, &QComboBox::currentIndexChanged, this, [this] {
    parseName = parseUrl = true;
    normalize();
    emit changed();
  });
}
void SourceInput::resizeEvent(QResizeEvent* event) {
  auto* row = static_cast<QBoxLayout*>(layout());
  const int needed = kind->sizeHint().width() + name->sizeHint().width() + url->sizeHint().width() + 2 * row->spacing();
  row->setDirection(event->size().width() < needed ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  // The enclosing scroll area may still be measuring the previous orientation.
  row->activate();
  const int height = row->sizeHint().height();
  if (minimumHeight() != height) setMinimumHeight(height);
  QWidget::resizeEvent(event);
}

void SourceInput::fill(QString type, QString title, QString address) {
  QSignalBlocker block(kind);
  if (kind->findData(type) < 0) kind->addItem(type, type);
  kind->setCurrentIndex(kind->findData(type));
  name->setText(title);
  url->setText(address);
  parseName = parseUrl = blocked = false;
  emit changed();
}

void SourceInput::normalize() {
  // A pasted address often brings surrounding spaces.
  if (const auto address = url->text().trimmed(); address != url->text()) url->setText(address);
  if (kind->currentData() != "telegram_channel") { blocked = false; return; }
  if (parseUrl) {
    const auto parsed = parseTelegram(url->text());
    if (!parsed.url.isEmpty()) {
      url->setText(parsed.url);
      if (name->text().trimmed().isEmpty()) name->setText(parsed.name);
    }
  }
  if (parseName || blocked) {
    const auto parsed = parseTelegram(name->text());
    blocked = !parsed.url.isEmpty() && (parsed.message || parsed.name.isEmpty()) &&
              !url->text().isEmpty() && url->text() != parsed.url;
    if (!blocked && !parsed.url.isEmpty()) {
      if (url->text().isEmpty()) url->setText(parsed.url);
      name->setText(parsed.name);
    }
  }
  parseName = parseUrl = false;
}

J SourceInput::value() const {
  return {{"kind", kind->currentData().toString().toStdString()},
          {"name", name->text().trimmed().toStdString()}, {"url", url->text().toStdString()}};
}
QString SourceInput::validate() {
  normalize();
  if (blocked) return tr("Clear the existing link or edit the name.");
  if (name->text().trimmed().isEmpty() && url->text().isEmpty()) return tr("Enter a name or a link.");
  if (!url->text().isEmpty()) {
    const QUrl address(url->text(), QUrl::StrictMode);
    if (address.isRelative()) return tr("Start the address with https://");
    const bool web = address.scheme() == "http" || address.scheme() == "https";
    if (!address.isValid() || (web && address.host().isEmpty()) || url->text().endsWith(':'))
      return tr("Enter an absolute URL.");
  }
  return {};
}
