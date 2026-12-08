#pragma once

#include <QMainWindow>
#include <QString>
#include <QVector>

class QTreeWidget;
class QTreeWidgetItem;
class QDockWidget;
class EpubTextBrowser;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openEpub(const QString &path);

private:
    void selectChapter(int offset);
    void searchText(bool forward);

    QTreeWidget *tree_ = nullptr;
    QDockWidget *navigationDock_ = nullptr;
    EpubTextBrowser *reader_ = nullptr;
    QVector<QTreeWidgetItem *> chapters_;
    QString epubPath_;
    QString bookInfo_;
    QString searchTerm_;
};
