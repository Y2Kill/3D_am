#pragma once
#include <QPointer>
#include <QThreadPool>
#include <QTreeWidget>
#include <stop_token>

#include "asset_model.hpp"

namespace am::application { struct WindowBulk; }
class Catalog;
class MainWindow;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QToolButton;
class QPushButton;
class QLabel;
class QDockWidget;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class Canvas;
class ModelPanel;
QComboBox* previewSelector(QWidget* parent, QToolButton* previous, QToolButton* next);
// A control belongs to one asset and one field. An unconfirmed row lives
// only in these widgets. The queue remains the sole source of draft values.
class EditorInputs final : public QWidget {
 public:
  QString asset, field;
  QWidget* primary = nullptr;
  QWidget* invalid = nullptr;
  // Adopts a new projection (value, written value, dirty) without rebuilding
  // the control. False means that the control shows something else.
  std::function<bool(const nlohmann::json&, const nlohmann::json&, bool)> sync;
  QLabel* error = nullptr;
  std::function<bool()> pending;
  std::function<bool(bool)> commit;
  std::function<void()> cancel, redraw, accept;
  bool submitting = false;
  void focus();
};
struct MixedEdits;
struct ScalarInput {
  QWidget* control;
  QLineEdit* unit;
  std::function<nlohmann::json()> read;
};

bool validRelation(const QString&);
ScalarInput bulkScalar(QVBoxLayout*, QString title, const nlohmann::json& definition);
QString validateInput(const nlohmann::json&, const std::string&, const nlohmann::json&, QLineEdit*);


QString suggestionBasis(const QString& raw);

class Inspector final : public QObject {
  Q_OBJECT
 public:
  Inspector(Catalog*, MainWindow*, QDockWidget*, QDockWidget*, QDockWidget*);
  ~Inspector() override;
  void select();
  bool canEdit() const;
  bool hasInput() const;
  bool flushInputs();
  QString editedAsset() const;
  QString editHint() const;
  void openEditor();
  QString singleFileHint() const;
  QStringList selectedFiles() const;
  QString coverHint(const QString& id = {}) const;
  void refreshFiles();
  void filesChanged(const QString& library, const QString& asset, const QString& changed);
  bool canSetCover() const { return canCover(file); }
  void setCurrentCover() { setCover(file); }
  std::function<bool(app::WindowBulk&)> bulkForm(size_t count);
  void reset();
  void open(bool separate);
  void capture(app::Workspace&) const;
  void restore(const app::Workspace&);
  void appearance(std::string background, bool fit);
  void saveGeometry();
  // Text that was typed but did not reach the library yet.
  void keepNote(const QString& identity, const QString& text);
  QThreadPool* pool;
  std::function<void()> beforeRead;
  std::optional<std::uint64_t> imageLimit;
  QLabel* heading;
  QWidget* preview;
  QTreeWidget* files;
  QPointer<QWidget> viewer, separate;
 signals:
  void filesReady();
  void detailsReady();
  void editActionsChanged();
  void imageReady(bool full);
  void frameReady();
  void viewerPainted();

 protected:
  bool eventFilter(QObject*, QEvent*) override;

 private:
  friend class Catalog;
  bool revealed = false;
  QPushButton *pictureShow = nullptr, *modelShow = nullptr;
  void syncSensitive();
  friend class FileActions;
  friend class FileDrag;
  friend class WorkingCopies;
  QWidget* copyBanner = nullptr;
  QToolButton* copyOptions = nullptr;
  enum class Mode { none, picture, model, text };
  struct Viewers {
    Mode primary;
    // One file may supply more than one kind of preview.
    QList<Mode> modes;
    bool project = false;
  };
  static Viewers viewersFor(const nlohmann::json&);
  QList<Viewers> viewers;
  Mode activeMode = Mode::none;
  void markViewer(int, QTreeWidgetItem*);
  void registerCover(const QString&);
  void initialPreview();
  void syncModes();
  void selectPreview(int);
  void resetPreview();
  void showText(int);
  void showProject(int);
  int projectIndex = -1;
  bool inheritPicture = false;
  QLabel* projectCaption = nullptr;
  QPointer<AssetListModel> foregroundPicture;
  void releasePicture();
  void stepText(int);
  void showReason(QString, bool offerOpen);
  QWidget *modes, *textControls, *reasonPanel;
  QPlainTextEdit* textView;
  QPushButton* openFile;
  QToolButton *two, *three, *textMode, *previousText, *nextText;
  QComboBox* texts;
  int lastImage = -1, lastText = -1;
  void checkMenu();
  QWidget *emptyPreview = nullptr, *emptyFiles = nullptr;
  QToolButton* plus = nullptr;
  int inheritedFilter = -1;
  QStringList restoreFiles;
  bool restoringFiles = false;
  void filterFiles();
  void selectionChanged();
  QString automaticCover, restoreFile, restoreAsset;
  int fileIndexById(const QString&) const;
  bool resolvingCover = false, coverPending = false;
  void resolveCover();
  void fileMenu(QPoint);
  using Json = nlohmann::json;
  Inspector(Catalog*, MainWindow*, QWidget*, Inspector*);
  void setup(QWidget*);
  void load(int, QString = {}, Inspector* source = nullptr);
  void populate(Json);
  QString originalName(const QString&) const;
  void render(const Json&);
  struct Detail {
    QString key, title, type, section;
    Json value, original, definition;
    bool changed() const { return value != original; }
    bool missing() const { return value.is_null() || (value.is_array() && value.empty()); }
    bool supported() const;
  };
  QList<Detail> details(const Json&) const;
  QString formatted(const Detail&) const;
  void readRow(QVBoxLayout*, const Detail&);
  void startRow(const Detail&);
  void finishRow(bool confirm, bool returnFocus);
  EditorInputs* fieldEditor(QVBoxLayout*, const Detail&, bool inlineEdit, QLabel* caption = nullptr);
  QString applyValue(const Detail&, Json);
  bool rowEvent(QObject*, QEvent*);
  QString editing;
  QString noteIdentity, noteText;
  int noteCursor = -1;
  EditorInputs* dockInput = nullptr;
  struct EditorWindow;
  EditorWindow* editor = nullptr;
  bool storageReadOnly = false;
  QMap<QString, EditorInputs*> windowInputs;
  void suggestions(QVBoxLayout*, const Json&, bool compact = false);
  void syncEditor(const Json&);
  bool focusEditor(const QString&);
  void editorStatus();
  void saveEditorGeometry();
  void refreshDraft();
  void inputChanged();
  std::function<void()> rememberInputs();
  bool canCover(const QString&) const;
  void setCover(const QString&);
  void syncCover();
  QString coverId() const;
  void arrangeProperties();
  void showImage(QString);
  void showFile(int, bool picture = false);
  int fileIndex(const QTreeWidgetItem* item) const;
  QTreeWidgetItem* fileItem(int index) const;
  int picturePosition(int fileIndex) const;
  void syncPictures();
  void stepPicture(int);
  void navigate(int);
  void updateNavigation();
  void setHeading(const QString&);
  QToolButton *previousAsset = nullptr, *nextAsset = nullptr;
  QLabel* assetPosition = nullptr;
  void showViewer(bool, int, const QString&, Inspector* source = nullptr);
  void menu(QWidget*, QPoint, bool);
  void prefetch();
  void cancel();
  void clearSelection();
  void showPanels(bool selected);
  void clearFields();
  void propertyRow(QVBoxLayout*, QString, QString, bool mono = false, bool filename = false, QString hint = {});
  void badges(QStringList, bool = false);
  void detailsError(QString);
  void summary(QList<int>);
  void selectionEditor(const Json&);
  QSet<QString> mixedIds;
  std::shared_ptr<MixedEdits> mixed;
  std::function<void()> restoreMixed;
  Catalog* catalog;
  void bindManager(QWidget*, bool, const nlohmann::json&);
  MainWindow* window;
  Inspector* owner = nullptr;
  QWidget* screen = nullptr;
  Canvas* canvas;
#ifdef AM_WITH_RENDER3D
  QPointer<ModelPanel> modelPanel;
  void showModel(int);
  void syncAxis(bool reset = false);
#endif
  QLabel* note;
  QComboBox* filter;
  QWidget *imageControls, *previewHeader;
  QToolButton *previousImage, *nextImage;
  QComboBox* pictures;
  QPushButton* coverButton;
  QPointer<QPushButton> detailsCover;
  QScrollArea* scroll = nullptr;
  QList<QStackedWidget*> panels;
  QVBoxLayout* fields = nullptr;
  QSet<QString> collapsed;
  Json data;
  int row = -1;
  QString file;
  QList<int> subset;
  bool waiting = false;
  std::stop_source reads, images, neighbors;
  QMap<int, Json> nearby;
  QMap<int, QImage> thumbs;
};
