#pragma once

#include <QHash>
#include <QImage>
#include <QThreadPool>
#include <QWidget>

class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;

struct HelpTopic {
  const char* place;
  const char* target;
};

inline constexpr HelpTopic helpTopics[] = {
    {"closeJobs", "gui/jobs.md#close-and-continue"},
    {"clearHistory", "gui/jobs.md#history-and-removal"},
    {"jobCancel", "gui/jobs.md#control-work-and-see-results"},
    {"folderMissing", "gui/jobs.md#control-work-and-see-results"},
    {"noMatches", "gui/jobs.md#control-work-and-see-results"},
    {"jobWarning", "gui/jobs.md#control-work-and-see-results"},
    {"discardAsset", "gui/files.md#new-asset"},
    {"stopRestore", "gui/backup.md#restore"},
    {"switchWorkspace", "gui/appearance.md#workspaces"},
    {"deleteWorkspace", "gui/appearance.md#workspaces"},
    {"saveWorkspace", "gui/appearance.md#workspaces"},
    {"renameWorkspace", "gui/appearance.md#workspaces"},
    {"deleteSearch", "gui/search.md#change-a-saved-search"},
    {"renameSearch", "gui/search.md#change-a-saved-search"},
    {"saveSearch", "gui/search.md#search"},
    {"renameLibrary", "gui/libraries.md#library-menu"},
    {"disconnect", "gui/libraries.md#library-menu"},
    {"replaceTag", "gui/manage-tags.md#tags"},
    {"unifySpelling", "gui/manage-tags.md#tags"},
    {"unlink", "gui/manage-tags.md#tags"},
    {"category", "gui/manage-tags.md#categories"},
    {"editCategory", "gui/manage-tags.md#categories"},
    {"chooseInside", "gui/manage-tags.md#categories"},
    {"move", "gui/manage-tags.md#categories"},
    {"addField", "gui/manage-tags.md#fields"},
    {"addOption", "gui/manage-tags.md#fields"},
    {"deprecate", "gui/manage-tags.md#fields"},
    {"spelling", "gui/manage-tags.md#tags"},
    {"removeTag", "gui/manage-tags.md#tags"},
    {"merge", "gui/manage-tags.md#categories"},
    {"renameField", "gui/manage-tags.md#fields"},
    {"removeField", "gui/manage-tags.md#fields"},
    {"jobsMenu", "gui/jobs.md#jobs"},
    {"openErrorDetails", "gui/quick-start.md#opening-errors-and-closing-the-catalog"},
    {"moveToTrash", "gui/trash.md#move-to-trash"},
    {"helpMenu", "gui/diagnostics.md#feedback"},
    {"aboutDialog", "gui/quick-start.md#about-am"},
    {"newLibrary", "gui/import.md#create-a-library"},
    {"newLibraryDialog", "gui/import.md#create-a-library"},
    {"emptyImport", "gui/import.md#choose-sources"},
    {"importDialog", "gui/import.md#choose-sources"},
    {"importReview", "gui/import.md#review-the-plan"},
    {"scanDetails", "gui/import.md#resolve-decisions"},
    {"importDecision", "gui/import.md#resolve-decisions"},
    {"discardImport", "gui/import.md#start-and-return"},
    {"backupAutomatic", "gui/backup.md#schedule"},
    {"backupDialog", "gui/backup.md#back-up-library"},
    {"showDamaged", "gui/backup.md#recover-from-a-damaged-backup"},
    {"restoreIssues", "gui/backup.md#recover-from-a-damaged-backup"},
    {"restoreFolderNotice", "gui/backup.md#restore-to-a-new-library"},
    {"restoreDialog", "gui/backup.md#restore"},
    {"restoreLibrary", "gui/backup.md#restore"},
    {"libraryErrorDetails", "gui/quick-start.md#opening-errors-and-closing-the-catalog"},
    {"openLibraryError", "gui/quick-start.md#opening-errors-and-closing-the-catalog"},
    {"startOpen", "gui/quick-start.md#open-a-library"},
    {"startLibraries", "gui/quick-start.md#open-a-library"},
    {"openLibrary", "gui/quick-start.md#open-a-library"},
    {"indexUpdate", "gui/quick-start.md#checking-and-updating-the-library-index"},
    {"clearFilters", "gui/catalog.md#empty-results"},
    {"catalogCards", "gui/catalog.md#catalog"},
    {"catalogTable", "gui/catalog.md#catalog"},
    {"thumbnailSize", "gui/catalog.md#thumbnails"},
    {"catalogView", "gui/catalog.md#catalog"},
    {"assetMenu", "gui/catalog.md#asset-menu"},
    {"tagManager", "gui/manage-tags.md#manage-tags-and-categories"},
    {"libraryMenu", "gui/libraries.md#libraries"},
    {"libraryNodeMenu", "gui/libraries.md#library-menu"},
    {"libraryScope", "gui/libraries.md#search-across-libraries"},
    {"libraryProperties", "gui/libraries.md#library-properties"},
    {"settingsLibraries", "gui/libraries.md#startup-and-order"},
    {"settingsApplications", "gui/applications.md#applications"},
    {"applicationPicker", "gui/applications.md#find-installed-applications"},
    {"replaceFirst", "gui/applications.md#file-types"},
    {"applicationTypes", "gui/applications.md#file-types"},
    {"navigation", "gui/navigation.md#navigation"},
    {"searchBar", "gui/search.md#search"},
    {"facets", "gui/filters.md#filters"},
    {"facet_tag", "gui/filters.md#tag-spellings"},
    {"facet_state", "gui/filters.md#state"},
    {"sortButton", "gui/filters.md#filters"},
    {"facetMore", "gui/filters.md#filters"},
    {"queryBuilder", "gui/builder.md#build-query"},
    {"details", "gui/details.md#details"},
    {"attentionNote", "gui/details.md#attention-note"},
    {"row-title", "gui/details.md#edit-in-place"},
    {"editorSection-authors", "gui/details.md#license"},
    {"classificationEditor", "gui/details.md#tags-and-categories"},
    {"editorSection-sources", "gui/details.md#sources"},
    {"sourceDetails", "gui/details.md#sources"},
    {"section-sources", "gui/details.md#sources"},
    {"editorSection-fields", "gui/details.md#custom-fields"},
    {"bulkSource", "gui/bulk-edit.md#sources"},
    {"mixedEditor", "gui/bulk-edit.md#mixed-values"},
    {"bulkPlan", "gui/bulk-edit.md#review-changes"},
    {"suggestions", "gui/details.md#suggestions"},
    {"bulkEdit", "gui/bulk-edit.md#bulk-edit"},
    {"bulkProgress", "gui/bulk-edit.md#progress-and-results"},
    {"bulkRetryQuestion", "gui/jobs.md#retry-a-bulk-edit"},
    {"trashConfirm", "gui/trash.md#delete-permanently"},
    {"section-missing", "gui/details.md#not-filled-in"},
    {"editorDiscardQuestion", "gui/details.md#write-or-discard"},
    {"suggestionMenu", "gui/details.md#suggestions"},
    {"bulkCategoryPicker", "gui/bulk-edit.md#bulk-edit"},
    {"detailsWindow", "gui/details.md#edit-details"},
    {"draftDecision", "gui/details.md#write-or-discard"},
    {"language", "gui/appearance.md#language"},
    {"writeTiming", "gui/diagnostics.md#write-changes"},
#ifdef AM_WITH_RENDER3D
    {"modelPanel", "gui/preview.md#view-a-model"},
    {"modelUp", "gui/preview.md#choose-the-up-axis"},
#endif
    {"projectCaption", "gui/preview.md#project-pictures"},
    {"textReader", "gui/preview.md#read-text"},
    {"textControls", "gui/preview.md#read-text"},
    {"modeText", "gui/preview.md#read-text"},
    {"previewOpen", "gui/files.md#file-menu"},
    {"previewImages", "gui/preview.md#browse-images"},
    {"viewerImages", "gui/viewer.md#browse-images"},
    {"dockLayout", "gui/appearance.md#layout"},
    {"rowHeights", "gui/catalog-settings.md#table-row-heights"},
    {"preview", "gui/preview.md#preview"},
    {"newAsset", "gui/files.md#new-asset"},
    {"fileConfirmation", "gui/files.md#file-menu"},
    {"files", "gui/files.md#files"},
    {"fileList", "gui/files.md#select-and-drag-files"},
    {"fileMenu", "gui/files.md#file-menu"},
    {"copyMenu", "gui/files.md#working-copies"},
    {"setCover", "gui/preview.md#set-as-cover"},
    {"backToCatalog", "gui/viewer.md#asset-viewer"},
    {"previousAsset", "gui/viewer.md#asset-viewer"},
    {"nextAsset", "gui/viewer.md#asset-viewer"},
    {"addFiles", "gui/files.md#add-files"},
    {"fitModel", "gui/preview.md#view-a-model"},
    {"viewer", "gui/viewer.md#asset-viewer"},
    {"separateViewer", "gui/viewer.md#asset-viewer"},
    {"jobs", "gui/jobs.md#jobs"},
    {"importScanRow", "gui/jobs.md#preparing-an-import"},
    {"jobCenter", "gui/jobs.md#job-center"},
    {"jobMore", "gui/jobs.md#control-work-and-see-results"},
    {"jobFilters", "gui/jobs.md#filter-jobs-and-review-history"},
    {"jobTable", "gui/jobs.md#select-several-jobs"},
    {"waitJobs", "gui/jobs.md#close-and-continue"},
    {"settingsGeneral", "gui/diagnostics.md#general"},
    {"messageHistory", "gui/diagnostics.md#message-history"},
    {"exportDiagnostics", "gui/diagnostics.md#export-diagnostics"},
    {"settingsAppearance", "gui/appearance.md#appearance"},
    {"settingsCatalog", "gui/catalog-settings.md#catalog-settings"},
    // The Preview group has its own F1 target inside Catalog.
    {"sensitiveAssets", "gui/catalog-settings.md#sensitive-assets"},
    {"showSensitive", "gui/preview.md#sensitive-pictures"},
    {"settingsPreview", "gui/preview-settings.md#preview-settings"},
    {"settingsKeyboard", "gui/keyboard.md#keyboard"},
    {"commandPalette", "gui/palette.md#command-palette"},
};

QString helpTopic(QWidget* focus);

class HelpWindow final : public QWidget {
  Q_OBJECT
public:
  explicit HelpWindow(QWidget* parent, const QString& language = "en");
  void visit(const QString& target);
  QString location() const { return history.value(position).target; }
signals:
  void closing();
private:
  void closeEvent(QCloseEvent*) override;
  void changeEvent(QEvent*) override;
  void display(int index);
  void filter();
  struct Entry {
    QString target;
    int scroll = -1;
  };
  struct Page {
    QString path, title, markdown, text, section;
  };
  struct Guide {
    QList<Page> pages;
    QHash<QString, QImage> images;
  };
  static Guide readGuide(const QString& root, const QString& language);
  Guide guide;
  QList<Entry> history;
  int position = -1;
  QString pending;
  QTextBrowser* browser;
  QLineEdit* search;
  QListWidget* contents;
  QPushButton *back, *forward;
  QThreadPool worker;
};
