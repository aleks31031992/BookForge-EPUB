#include "main_window.h"

#include "../epub/epub_archive.h"

#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QTreeWidget>

#include <exception>
#include <algorithm>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("BookForge EPUB");
    resize(1280, 800);

    auto *fileMenu = menuBar()->addMenu(tr("File"));
    auto *openAction = fileMenu->addAction(tr("Open EPUB…"));
    connect(openAction, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Open EPUB"), {}, tr("EPUB books (*.epub);;All files (*)"));
        if (!path.isEmpty()) openEpub(path);
    });

    auto *bookDock = new QDockWidget(tr("Book structure"), this);
    tree_ = new QTreeWidget(bookDock);
    tree_->setHeaderHidden(true);
    bookDock->setWidget(tree_);
    addDockWidget(Qt::LeftDockWidgetArea, bookDock);

    preview_ = new QLabel(tr("Open an EPUB to inspect its package structure."), this);
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setWordWrap(true);
    setCentralWidget(preview_);

    auto *propertiesDock = new QDockWidget(tr("Properties"), this);
    properties_ = new QLabel(tr("No resource selected"), propertiesDock);
    properties_->setMargin(12);
    propertiesDock->setWidget(properties_);
    addDockWidget(Qt::RightDockWidgetArea, propertiesDock);
}

void MainWindow::openEpub(const QString &path) {
    try {
        const EpubBook book = EpubArchive::inspect(path);
        tree_->clear();
        auto *root = new QTreeWidgetItem(tree_, {book.title.isEmpty() ? QFileInfo(path).fileName() : book.title});
        root->setExpanded(true);

        auto *spine = new QTreeWidgetItem(root, {tr("Reading order")});
        for (const QString &id : book.readingOrder) {
            const auto it = std::find_if(book.resources.cbegin(), book.resources.cend(),
                                         [&id](const EpubResource &item) { return item.id == id; });
            if (it != book.resources.cend()) new QTreeWidgetItem(spine, {it->href});
        }
        auto *resources = new QTreeWidgetItem(root, {tr("Package resources")});
        for (const auto &item : book.resources)
            new QTreeWidgetItem(resources, {item.href + "  ·  " + item.mediaType});
        root->setExpanded(true);
        spine->setExpanded(true);
        properties_->setText(tr("Title: %1\nCreator: %2\nPackage: %3\nResources: %4\n\nRead-only inspection; saving is not implemented.")
                                 .arg(book.title, book.creator, book.packagePath)
                                 .arg(book.resources.size()));
        preview_->setText(tr("EPUB package inspected. XHTML/CSS rendering is not implemented yet."));
        setWindowTitle(tr("%1 — BookForge EPUB").arg(QFileInfo(path).fileName()));
    } catch (const std::exception &error) {
        QMessageBox::critical(this, tr("Cannot open EPUB"), QString::fromUtf8(error.what()));
    }
}

