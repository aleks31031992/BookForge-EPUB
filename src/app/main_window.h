#pragma once

#include <QMainWindow>
#include <QString>

class QTreeWidget;
class QTextBrowser;
class QLabel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openEpub(const QString &path);

private:
    QTreeWidget *tree_ = nullptr;
    QTextBrowser *reader_ = nullptr;
    QLabel *properties_ = nullptr;
    QString epubPath_;
};
