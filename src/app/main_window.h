#pragma once

#include <QHash>
#include <QMainWindow>
#include <QVariant>

#include <QList>
#include <functional>
#include <memory>

#include "../epub/epub_archive.h"

class QAction;
class QCloseEvent;
class QComboBox;
class QLabel;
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
    void pollState();
    void showError(const QString &message);

    QTreeWidget *tree_ = nullptr;
    QTreeWidgetItem *currentItem_ = nullptr;
    QLabel *placeholder_ = nullptr;
    QLabel *properties_ = nullptr;
    QLabel *status_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    QWebEngineView *view_ = nullptr;
    QWebEngineProfile *profile_ = nullptr;
    BookPage *page_ = nullptr;
    BookSchemeHandler *handler_ = nullptr;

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
