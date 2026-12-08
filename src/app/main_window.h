#pragma once

#include <QMainWindow>

class QLabel;
class QTreeWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openEpub(const QString &path);

private:
    QTreeWidget *tree_ = nullptr;
    QLabel *preview_ = nullptr;
    QLabel *properties_ = nullptr;
};

