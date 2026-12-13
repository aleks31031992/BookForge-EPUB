#pragma once

#include <QHash>
#include <QMainWindow>
#include <QVariant>
#include <QColor>
#include <QPalette>
#include <QUrl>

#include <QList>
#include <functional>
#include <memory>

#include "../epub/epub_archive.h"
#include "../epub/book_tools.h"
#include "../epub/book_structure.h"

class QAction;
class QTimer;
class QDialog;
class QTabBar;
class QMenu;
class QLineEdit;
class QCheckBox;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class StylePanel;
class QCloseEvent;
class QComboBox;
class QLabel;
class QDockWidget;
class QPlainTextEdit;
class QPushButton;
class SourceHighlighter;
class QStackedWidget;
class QTemporaryDir;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;
class QWebEngineProfile;
class QWebEngineView;
class QVariant;
class BookPage;
class BookSchemeHandler;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void openEpub(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void buildActions();
    void rebuildBookTree(const QString &target={});
    void ensureTab(const QString &entry);
    void closeTab(int index);
    void updateResourceTabs();
    void splitChapter();
    void mergeChapter(bool previous);
    void insertPicture();
    void renameChapter(const QString &entry);
    QStringList selectedResources() const;
    void renameSelectedResources();
    void deleteSelectedResources();
    void editElementProperties(const QVariantMap &element);
    void selectElementProperties(const QString &tag);
    void spellCheck();
    void sendToKindle();
    void downloadUpdate(const QUrl &url,const QByteArray &digest,qint64 size);
    bool updateDownloading_=false;
    void globalStyleEditor();
    void editBorder();
    void editTableWidth();
    void buildImageBar();
    void showElementMenu(const QPoint &position);
    void updateImageBar(const QVariantMap &image);
    void performStructure(std::function<BookStructure::Edit(const QString &)> operation,
                          std::function<void(const BookStructure::Edit &)> after={}, bool applyingStyle=false);
    void applyPendingChapterActions();
    void setBusy(bool value);
    void refreshUi();
    void openBook(const QString &path);
    void chooseResource(QTreeWidgetItem *item);
    void loadResource(QTreeWidgetItem *item);
    void capture(std::function<void(bool)> done);
    void saveBook(bool saveAs, std::function<void(bool)> done = {});
    void confirmLeave(std::function<void()> done);
    void command(const QString &name, const QVariant &value = {});
    void chooseColor(const QString &commandName, const QString &title);
    void insertTable();
    void createLink();
    void refreshNavigationDrafts();
    void refreshNavigationLive();
    QAction *autoNavigation_=nullptr;
    QTimer *navigationTimer_=nullptr;
    QString navigationSignature_;
    void pollState();
    void showError(const QString &message);
    void buildSourceDock();
    void updateSourceFromDisk();
    void setSourceText(const QString &text);
    void syncSource(int revision, bool dirty);
    void highlightSourceTarget();
    void syncVisualFromSource();
    void formatSource();
    void rebuildSourceMap();
    QVariantMap sourceElementAtCursor();
    struct SourceLocation { QVariantList path; QString tag; int start=0,end=0; };
    QList<SourceLocation> sourceLocations_;
    QString sourceMapText_;
    QVariantMap visualSourceTarget_,lastSourceTarget_,pendingSourceElement_;
    QCheckBox *syncPositions_ = nullptr;
    QPushButton *formatSource_ = nullptr,*fullSource_=nullptr;
    void beginSourceEdit();
    void endSourceEdit(bool apply,bool automatic=false);
    void showSettings();
    void applyTheme();
    void updateDarkPreview();
    void followLink(const QString &href);
    void navigateTo(const QString &entry, const QString &fragment);
    void jumpToFragment();
    QTreeWidgetItem *itemForEntry(const QString &entry) const;
    void buildScriptsMenu();
    void refreshScriptLibrary();
    void runScriptFile(const QString &path);
    void reviewParagraphs();
    QMenu *scriptLibrary_=nullptr;
    void buildWorkspaceTools(QMenu *file, QMenu *edit, QMenu *view, QToolBar *top);
    void rememberRecent(const QString &path);
    void refreshRecent();
    void editMetadata();
    void validateBook();
    void refreshStyles();
    void editCurrentStyle(const QVariantMap &target={});
    void applyStyle(const QString &path,const QString &before,const QString &after);
    void updateTextStyles(const QVariantMap &info);
    QComboBox *blockStyleClass_=nullptr,*inlineStyleClass_=nullptr;
    QLabel *textStyleInfo_=nullptr;
    QToolBar *textStyleBar_=nullptr;
    QTimer *sourceTimer_=nullptr,*sourceSelectionTimer_=nullptr;
    int sourceRestorePos_=-1,sourceRestoreAnchor_=-1,sourceRestoreScroll_=0;
    bool sourceRestoreFocus_=false;
    QByteArray resourceBytes(const QString &entry) const;
    void showAbout();
    void checkUpdates(bool manual);
    void showSearch(bool replace);
    void runSearch(int operation);
    void scanSearch(int operation);
    void chooseSearchHit(int index);
    void applySearchSelection();
    void resetSearch();
    struct SearchHit {QString entry; BookTools::Match match; bool code=false;};

    void showOutline();
    void refreshOutline();
    void addIconAction(const QString &id, QAction *action);


    QMenu *recentMenu_ = nullptr;
    QAction *metadataAction_ = nullptr,*validatorAction_=nullptr;
    QAction *stylesAction_ = nullptr;
    QAction *searchAction_ = nullptr;
    QAction *replaceAction_ = nullptr;
    QDockWidget *stylesDock_ = nullptr;
    StylePanel *stylesPanel_ = nullptr;
    QDialog *searchDialog_ = nullptr;
    QTabBar *searchTabs_ = nullptr;
    QCheckBox *searchWrap_ = nullptr,*searchExtended_ = nullptr;
    QLineEdit *searchPattern_ = nullptr, *searchReplacement_ = nullptr;
    QComboBox *searchMode_ = nullptr, *searchScope_ = nullptr;
    QCheckBox *searchRegex_ = nullptr, *searchCase_ = nullptr, *searchWords_ = nullptr;
    QListWidget *searchResults_ = nullptr;
    QLabel *searchStatus_ = nullptr;
    QList<SearchHit> searchHits_;
    SearchHit pendingSearch_;
    bool hasPendingSearch_ = false;
    QString searchKey_;
    int searchIndex_ = -1;
    QNetworkAccessManager *updateNetwork_ = nullptr;
    QNetworkReply *updateReply_ = nullptr;
    bool updateManual_ = false;
    QTreeWidget *tree_ = nullptr;
    QTabBar *fileTabs_ = nullptr;
    QToolBar *imageBar_ = nullptr;
    QLabel *imageSource_ = nullptr;
    QLineEdit *imageAlt_ = nullptr,*imageTitle_ = nullptr,*imageWidth_ = nullptr,*imageHeight_ = nullptr,*imageCaption_ = nullptr;
    QVariantMap imageState_, pendingImage_;
    QVariant pendingBookmark_;
    QComboBox *outlineScope_ = nullptr,*family_ = nullptr,*fontSize_ = nullptr;
    int pendingHeading_ = -1;
    QHash<QString,QList<QPair<int,QString>>> outlineCache_;
    QHash<QString,QByteArray> outlineCacheDraft_;
    QAction *globalStylesAction_ = nullptr;
    QTreeWidgetItem *currentItem_ = nullptr;
    QLabel *placeholder_ = nullptr;
    QLabel *properties_ = nullptr;
    QLabel *status_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    QWebEngineView *view_ = nullptr;
    QWebEngineProfile *profile_ = nullptr;
    BookPage *page_ = nullptr;
    BookSchemeHandler *handler_ = nullptr;

    QDockWidget *sourceDock_ = nullptr;
    QPlainTextEdit *source_ = nullptr;
    QLabel *sourceStatus_ = nullptr;
    QPushButton *editSource_ = nullptr;
    QPushButton *applySource_ = nullptr;
    QPushButton *cancelSource_ = nullptr;
    SourceHighlighter *highlighter_ = nullptr;
    QAction *sourceToggle_ = nullptr;
    QAction *settingsAction_ = nullptr;
    QAction *backAction_ = nullptr;
    QDockWidget *outlineDock_ = nullptr;
    QTreeWidget *outline_ = nullptr;
    QHash<QString,QAction *> iconActions_;
    QPalette systemPalette_;
    QString theme_ = "system";
    bool darkPage_ = false;
    bool darkTheme_ = false;
    QString sourcePath_;
    QString sourceObservedText_,sourceCommittedText_; // compare actual text, not highlighter notifications or Qt modified flag
    QString sourceType_;
    QString pendingFragment_;
    QList<QPair<QString,QString>> navigation_;
    bool sourceEditing_ = false;
    bool sourceWritable_ = false;
    bool sourcePending_ = false;
    int sourceRevision_ = -1;
    int outlineRevision_ = -1;
    QToolBar *formatBar_ = nullptr;
    QToolBar *tableBar_ = nullptr;
    QHash<QString, QAction *> actions_;
    QList<QAction *> tableActions_;
    QComboBox *blocks_ = nullptr;
    QAction *open_ = nullptr;
    QAction *save_ = nullptr;
    QAction *saveAs_ = nullptr;
    std::unique_ptr<QTemporaryDir> session_;
    EpubBook book_;
    QHash<QString, QByteArray> drafts_;
    QString snapshot_;
    QString active_;
    QString originalPath_;
    QString savePath_;
    bool busy_ = false;
    bool loading_ = false;
    bool ready_ = false;
    bool unsaved_ = false;
    bool currentDirty_ = false;
    bool pollPending_ = false;
    bool closing_ = false;
    bool rendererLost_ = false;
    quint64 generation_ = 0;
};
