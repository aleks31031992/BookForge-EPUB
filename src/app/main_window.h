#pragma once

#include <QMainWindow>
#include <QString>
#include <QVector>

class QAction;
class QCloseEvent;
class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QDockWidget;
class EpubTextBrowser;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openEpub(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void selectChapter(int offset);
    void searchText(bool forward);
    bool saveCurrentChapter();
    bool confirmSaveChanges();

    QTreeWidget *tree_ = nullptr;
    QPlainTextEdit *sourceEditor_ = nullptr;
    QTabWidget *contentTabs_ = nullptr;
    QAction *saveAction_ = nullptr;
    QDockWidget *navigationDock_ = nullptr;
    EpubTextBrowser *reader_ = nullptr;
    QVector<QTreeWidgetItem *> chapters_;
    QString epubPath_;
    QString currentArchivePath_;
    QString bookInfo_;
    QString searchTerm_;
};
