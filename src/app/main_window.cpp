#include "main_window.h"

#include "../epub/epub_archive.h"

#include <QAction>
#include <QDesktopServices>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QImage>
#include <QLineEdit>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <exception>

namespace {
QString chapterHeading(const QString &epubPath, const EpubResource &resource) {
    try {
        const QByteArray contents = EpubArchive::readResource(epubPath, resource.archivePath);
        QXmlStreamReader xml(contents);
        QString documentTitle;
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement()) continue;
            const QString name = xml.name().toString().toLower();
            if (name == QStringLiteral("title") && documentTitle.isEmpty()) {
                documentTitle = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
            } else if (name == QStringLiteral("h1") || name == QStringLiteral("h2")) {
                const QString heading = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
                if (!heading.isEmpty()) return heading;
            }
        }
        if (!documentTitle.isEmpty()) return documentTitle;
    } catch (const std::exception &) {
    }
    return QFileInfo(resource.href.section('#', 0, 0).section('?', 0, 0)).completeBaseName();
}
}

class EpubTextBrowser final : public QTextBrowser {
public:
    explicit EpubTextBrowser(QWidget *parent = nullptr) : QTextBrowser(parent) {
        setOpenExternalLinks(false);
        setOpenLinks(false);
        document()->setDocumentMargin(30);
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
                if (image.loadFromData(bytes)) return image;
                return {};
            }
            return QString::fromUtf8(bytes);
        } catch (const std::exception &) {
            return {};
        }
    }

private:
    QString epubPath_;
};

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(tr("BookForge EPUB"));
    resize(1280, 850);

    auto *fileMenu = menuBar()->addMenu(tr("Файл"));
    auto *openAction = fileMenu->addAction(tr("Открыть книгу…"));
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Открыть EPUB"), {}, tr("Книги EPUB (*.epub);;Все файлы (*)"));
        if (!path.isEmpty()) openEpub(path);
    });
    auto *infoAction = fileMenu->addAction(tr("Сведения о книге"));
    connect(infoAction, &QAction::triggered, this, [this] {
        if (!bookInfo_.isEmpty())
            QMessageBox::information(this, tr("Сведения о книге"), bookInfo_);
    });
    fileMenu->addSeparator();
    auto *exitAction = fileMenu->addAction(tr("Выход"));
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    auto *viewMenu = menuBar()->addMenu(tr("Вид"));
    navigationDock_ = new QDockWidget(tr("Содержание"), this);
    tree_ = new QTreeWidget(navigationDock_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    navigationDock_->setWidget(tree_);
    navigationDock_->setMinimumWidth(210);
    addDockWidget(Qt::LeftDockWidgetArea, navigationDock_);
    viewMenu->addAction(navigationDock_->toggleViewAction());

    reader_ = new EpubTextBrowser(this);
    setCentralWidget(reader_);
    resizeDocks({navigationDock_}, {255}, Qt::Horizontal);

    auto *navigationMenu = menuBar()->addMenu(tr("Переход"));
    auto *backAction = navigationMenu->addAction(tr("Назад"));
    backAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    connect(backAction, &QAction::triggered, reader_, &QTextBrowser::backward);
    auto *forwardAction = navigationMenu->addAction(tr("Вперёд"));
    forwardAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    connect(forwardAction, &QAction::triggered, reader_, &QTextBrowser::forward);
    navigationMenu->addSeparator();
    auto *previousChapter = navigationMenu->addAction(tr("Предыдущая глава"));
    previousChapter->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    connect(previousChapter, &QAction::triggered, this, [this] { selectChapter(-1); });
    auto *nextChapter = navigationMenu->addAction(tr("Следующая глава"));
    nextChapter->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    connect(nextChapter, &QAction::triggered, this, [this] { selectChapter(1); });

    auto *zoomInAction = viewMenu->addAction(tr("Увеличить текст"));
    zoomInAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Plus));
    connect(zoomInAction, &QAction::triggered, reader_, [this] { reader_->zoomIn(1); });
    auto *zoomOutAction = viewMenu->addAction(tr("Уменьшить текст"));
    zoomOutAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    connect(zoomOutAction, &QAction::triggered, reader_, [this] { reader_->zoomOut(1); });
    auto *resetZoomAction = viewMenu->addAction(tr("Обычный размер"));
    resetZoomAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(resetZoomAction, &QAction::triggered, this, [this] {
        if (!chapters_.isEmpty()) {
            const int index = tree_->indexOfTopLevelItem(tree_->currentItem());
            if (index >= 0) reader_->openChapter(epubPath_, chapters_.at(index)->data(0, Qt::UserRole).toString());
        }
    });
    auto *fullScreenAction = viewMenu->addAction(tr("Полный экран"));
    fullScreenAction->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fullScreenAction, &QAction::triggered, this, [this] {
        isFullScreen() ? showNormal() : showFullScreen();
    });

    auto *searchMenu = menuBar()->addMenu(tr("Поиск"));
    auto *findAction = searchMenu->addAction(tr("Найти в книге…"));
    findAction->setShortcut(QKeySequence::Find);
    connect(findAction, &QAction::triggered, this, [this] { searchTerm_.clear(); searchText(true); });
    auto *findNextAction = searchMenu->addAction(tr("Найти далее"));
    findNextAction->setShortcut(QKeySequence(Qt::Key_F3));
    connect(findNextAction, &QAction::triggered, this, [this] { searchText(true); });
    auto *findPreviousAction = searchMenu->addAction(tr("Найти выше"));
    findPreviousAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3));
    connect(findPreviousAction, &QAction::triggered, this, [this] { searchText(false); });

    auto *toolbar = addToolBar(tr("Чтение"));
    toolbar->setMovable(false);
    toolbar->addAction(openAction);
    toolbar->addAction(backAction);
    toolbar->addAction(forwardAction);
    toolbar->addSeparator();
    toolbar->addAction(previousChapter);
    toolbar->addAction(nextChapter);
    toolbar->addSeparator();
    toolbar->addAction(zoomOutAction);
    toolbar->addAction(zoomInAction);
    toolbar->addAction(findAction);

    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *current, QTreeWidgetItem *) {
        if (!current) return;
        const QString archivePath = current->data(0, Qt::UserRole).toString();
        if (archivePath.isEmpty()) return;
        reader_->openChapter(epubPath_, archivePath);
        const int chapterNumber = tree_->indexOfTopLevelItem(current) + 1;
        statusBar()->showMessage(
            tr("Глава %1 из %2 — %3")
                .arg(chapterNumber)
                .arg(chapters_.size())
                .arg(current->text(0)));
    });
    connect(reader_, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        if (url.scheme() == QStringLiteral("epub")) {
            reader_->setSource(url);
        } else if (url.scheme() == QStringLiteral("https") ||
                   url.scheme() == QStringLiteral("http") ||
                   url.scheme() == QStringLiteral("mailto")) {
            QDesktopServices::openUrl(url);
        }
    });
}

void MainWindow::selectChapter(int offset) {
    if (chapters_.isEmpty()) return;
    int index = tree_->indexOfTopLevelItem(tree_->currentItem());
    if (index < 0) index = 0;
    index = std::clamp(index + offset, 0, static_cast<int>(chapters_.size()) - 1);
    tree_->setCurrentItem(chapters_.at(index));
    tree_->scrollToItem(chapters_.at(index));
}

void MainWindow::searchText(bool forward) {
    if (chapters_.isEmpty()) return;
    if (searchTerm_.isEmpty()) {
        bool accepted = false;
        searchTerm_ = QInputDialog::getText(this, tr("Найти в книге"),
                                            tr("Текст для поиска:"), QLineEdit::Normal,
                                            {}, &accepted);
        if (!accepted || searchTerm_.isEmpty()) {
            searchTerm_.clear();
            return;
        }
    }

    QTextDocument::FindFlags flags;
    if (!forward) flags |= QTextDocument::FindBackward;
    if (reader_->find(searchTerm_, flags)) {
        statusBar()->showMessage(tr("Найдено: %1").arg(searchTerm_), 3000);
        return;
    }

    // Continue the search in the next or previous chapter, wrapping at book ends.
    int index = tree_->indexOfTopLevelItem(tree_->currentItem());
    const int direction = forward ? 1 : -1;
    for (int checked = 0; checked < chapters_.size(); ++checked) {
        index = (index + direction + chapters_.size()) % chapters_.size();
        tree_->setCurrentItem(chapters_.at(index));
        QTextCursor cursor = reader_->textCursor();
        cursor.movePosition(forward ? QTextCursor::Start : QTextCursor::End);
        reader_->setTextCursor(cursor);
        if (reader_->find(searchTerm_, flags)) {
            statusBar()->showMessage(tr("Найдено: %1").arg(searchTerm_), 3000);
            return;
        }
    }
    statusBar()->showMessage(tr("Не найдено: %1").arg(searchTerm_), 5000);
}

void MainWindow::openEpub(const QString &path) {
    try {
        const EpubBook book = EpubArchive::inspect(path);
        epubPath_ = path;
        tree_->clear();
        chapters_.clear();
        reader_->clear();
        searchTerm_.clear();

        bookInfo_ = tr("Название: %1\nАвтор: %2\nФайл: %3\nМатериалов: %4\n\nКнига открыта только для чтения.")
                        .arg(book.title, book.creator, QFileInfo(path).fileName())
                        .arg(book.resources.size());

        for (const QString &id : book.readingOrder) {
            const auto it = std::find_if(book.resources.cbegin(), book.resources.cend(),
                                         [&id](const EpubResource &item) { return item.id == id; });
            if (it == book.resources.cend()) continue;
            auto *chapter = new QTreeWidgetItem(tree_);
            chapter->setText(0, chapterHeading(path, *it));
            chapter->setToolTip(0, it->href);
            chapter->setData(0, Qt::UserRole, it->archivePath);
            chapters_.push_back(chapter);
        }

        setWindowTitle(tr("%1 — BookForge EPUB").arg(QFileInfo(path).fileName()));
        if (!chapters_.isEmpty()) {
            tree_->setCurrentItem(chapters_.first());
            reader_->setFocus();
        } else {
            reader_->setHtml(tr("<p>В этой книге не найдено глав для чтения.</p>"));
        }
        if (chapters_.isEmpty()) statusBar()->showMessage(tr("В книге нет глав"));
    } catch (const std::exception &error) {
        QMessageBox::critical(this, tr("Не удалось открыть EPUB"),
                              QString::fromUtf8(error.what()));
    }
}
