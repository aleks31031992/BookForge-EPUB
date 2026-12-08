#pragma once

#include <QMainWindow>
#include <QString>

class QTreeWidget;
class QLabel;
class EpubTextBrowser;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openEpub(const QString &path);

private:
    QTreeWidget *tree_ = nullptr;
    EpubTextBrowser *reader_ = nullptr;
    QLabel *properties_ = nullptr;
    QString epubPath_;
};
