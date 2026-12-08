#include "main_window.h"

#include "../epub/epub_archive.h"

#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTreeWidget>
#include <QUrl>

#include <algorithm>
#include <exception>

namespace {
class EpubTextBrowser final : public QTextBrowser {
public:
    explicit EpubTextBrowser(QWidget *parent = nullptr) : QTextBrowser(parent) {
        setOpenExternalLinks(false);
    }

    void openChapter(const QString &epubPath, const QString &archivePath) {
        epubPath_ = epubPath;
        QUrl source;
        source.setScheme(QStringLiteral("epub"));
        source.setPath(QStringLiteral("/") + archivePath);
        setSource(source);
    }

protected:
    QVariant loadResource(int type, const QUrl &name) override {
        if (name.scheme() != QStringLiteral("epub")) {
            return QTextBrowser::loadResource(type, name);
        }

        QString archivePath = name.path();
        while (archivePath.startsWith('/')) archivePath.remove(0, 1);
        try {
            const QByteArray bytes = EpubArchive::readResource(epubPath_, archivePath);
            if (type == QTextDocument::ImageResource) {
                QImage image;
                image.loadFromData(bytes);
                return image;
            }
            return QString::fromUtf8(bytes);
        } catch (const std::exception &) {
            return {};
        }
    }

private:
    QString epubPath_;
};
}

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

    reader_ = new EpubTextBrowser(this);
    reader_->setOpenLinks(true);
    setCentralWidget(reader_);

    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *current, QTreeWidgetItem *) {
        if (!current) return;
        const QString archivePath = current->data(0, Qt::UserRole).toString();
        if (archivePath.isEmpty()) return;
        try {
            reader_->openChapter(epubPath_, archivePath);
        } catch (const std::exception &error) {
            QMessageBox::critical(this, tr("Cannot display chapter"),
                                  QString::fromUtf8(error.what()));
        }
    });

    auto *propertiesDock = new QDockWidget(tr("Properties"), this);
    properties_ = new QLabel(tr("No resource selected"), propertiesDock);
    properties_->setMargin(12);
    propertiesDock->setWidget(properties_);
    addDockWidget(Qt::RightDockWidgetArea, propertiesDock);
}

void MainWindow::openEpub(const QString &path) {
    try {
        const EpubBook book = EpubArchive::inspect(path);
        epubPath_ = path;
        tree_->clear();
        reader_->clear();

        auto *root = new QTreeWidgetItem(
            tree_, {book.title.isEmpty() ? QFileInfo(path).fileName() : book.title});
        root->setExpanded(true);

        auto *spine = new QTreeWidgetItem(root, {tr("Reading order")});
        QTreeWidgetItem *firstChapter = nullptr;
        for (const QString &id : book.readingOrder) {
            const auto it = std::find_if(book.resources.cbegin(), book.resources.cend(),
                                         [&id](const EpubResource &item) { return item.id == id; });
            if (it == book.resources.cend()) continue;
            auto *chapter = new QTreeWidgetItem(spine, {it->href});
            chapter->setData(0, Qt::UserRole, it->archivePath);
            if (!firstChapter) firstChapter = chapter;
        }

        auto *resources = new QTreeWidgetItem(root, {tr("Package resources")});
        for (const auto &item : book.resources)
            new QTreeWidgetItem(resources, {item.href + "  ·  " + item.mediaType});
        spine->setExpanded(true);

        properties_->setText(tr("Title: %1\nCreator: %2\nPackage: %3\nResources: %4\n\nRead-only inspection; saving is not implemented.")
                                 .arg(book.title, book.creator, book.packagePath)
                                 .arg(book.resources.size()));
        setWindowTitle(tr("%1 — BookForge EPUB").arg(QFileInfo(path).fileName()));

        if (firstChapter) tree_->setCurrentItem(firstChapter);
        else reader_->setHtml(tr("This EPUB has no readable chapters in its spine."));
    } catch (const std::exception &error) {
        QMessageBox::critical(this, tr("Cannot open EPUB"), QString::fromUtf8(error.what()));
    }
}
