#include "main_window.h"

#include "../epub/epub_archive.h"

#include <QAction>
#include <QDir>
#include <QCloseEvent>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSettings>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QDesktopServices>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QImage>
#include <QLineEdit>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QXmlStreamReader>
#include <QTextOption>
#include <QColor>
#include <QRegularExpression>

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
void validateXhtml(const QByteArray &contents) {
    QXmlStreamReader xml(contents);
    bool hasHtmlRoot = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            hasHtmlRoot = xml.name().toString().compare(QStringLiteral("html"), Qt::CaseInsensitive) == 0;
            break;
        }
    }
    if (!hasHtmlRoot)
        throw std::runtime_error("The chapter does not have an XHTML html root element");
    while (!xml.atEnd()) xml.readNext();
    if (xml.hasError()) {
        const QString message = QStringLiteral("Invalid XHTML at line %1, column %2: %3")
                                    .arg(xml.lineNumber())
                                    .arg(xml.columnNumber())
                                    .arg(xml.errorString());
        throw std::runtime_error(message.toUtf8().constData());
    }
}

}

class XhtmlHighlighter final : public QSyntaxHighlighter {
public:
    explicit XhtmlHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {
        tagFormat_.setForeground(QColor(QStringLiteral("#2457a6")));
        tagFormat_.setFontWeight(QFont::Bold);
        attributeFormat_.setForeground(QColor(QStringLiteral("#8b3fa8")));
        valueFormat_.setForeground(QColor(QStringLiteral("#237a57")));
        commentFormat_.setForeground(QColor(QStringLiteral("#718096")));
        entityFormat_.setForeground(QColor(QStringLiteral("#b05a00")));
        commentFormat_.setFontItalic(true);
    }

protected:
    void highlightBlock(const QString &text) override {
        apply(text, QRegularExpression(QStringLiteral("</?[A-Za-z][^>]*>")), tagFormat_);
        apply(text, QRegularExpression(QStringLiteral("\\b[A-Za-z_:][\\w:.-]*(?=\\s*=)")), attributeFormat_);
        apply(text, QRegularExpression(QStringLiteral("\"(?:[^\"\\\\]|\\\\.)*\"|'(?:[^'\\\\]|\\\\.)*'")), valueFormat_);
        apply(text, QRegularExpression(QStringLiteral("<!--.*-->")), commentFormat_);
        apply(text, QRegularExpression(QStringLiteral("&(?:#\\d+|#x[0-9A-Fa-f]+|[A-Za-z][\\w.-]*);")), entityFormat_);
    }

private:
    void apply(const QString &text, const QRegularExpression &expression,
               const QTextCharFormat &format) {
        auto matches = expression.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            setFormat(match.capturedStart(), match.capturedLength(), format);
        }
    }

    QTextCharFormat tagFormat_;
    QTextCharFormat attributeFormat_;
    QTextCharFormat valueFormat_;
    QTextCharFormat commentFormat_;
    QTextCharFormat entityFormat_;
};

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
    recentMenu_ = fileMenu->addMenu(tr("Недавние книги"));
    recentMenu_->setObjectName(QStringLiteral("recentBooksMenu"));
    rebuildRecentMenu();
    saveAction_ = fileMenu->addAction(tr("Сохранить главу"));
    saveAction_->setObjectName(QStringLiteral("saveChapterAction"));
    saveAction_->setShortcut(QKeySequence::Save);
    saveAction_->setEnabled(false);
    connect(saveAction_, &QAction::triggered, this, [this] { saveCurrentChapter(); });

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

    contentTabs_ = new QTabWidget(this);
    reader_ = new EpubTextBrowser(contentTabs_);
    contentTabs_->addTab(reader_, tr("Предпросмотр"));
    sourceEditor_ = new QPlainTextEdit(contentTabs_);
    sourceEditor_->setObjectName(QStringLiteral("xhtmlSourceEditor"));
    sourceEditor_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    sourceEditor_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    sourceEditor_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    contentTabs_->addTab(sourceEditor_, tr("Исходный XHTML"));
    setCentralWidget(contentTabs_);
    resizeDocks({navigationDock_}, {255}, Qt::Horizontal);
    new XhtmlHighlighter(sourceEditor_->document());
    connect(sourceEditor_->document(), &QTextDocument::modificationChanged, this, [this](bool modified) {
        saveAction_->setEnabled(modified && !currentArchivePath_.isEmpty());
        contentTabs_->setTabText(1, modified ? tr("Исходный XHTML *") : tr("Исходный XHTML"));
    });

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

    auto *editMenu = menuBar()->addMenu(tr("Правка"));
    auto *undoAction = editMenu->addAction(tr("Отменить"));
    undoAction->setShortcut(QKeySequence::Undo);
    connect(undoAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::undo);
    auto *redoAction = editMenu->addAction(tr("Повторить"));
    redoAction->setShortcut(QKeySequence::Redo);
    connect(redoAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::redo);
    auto *cutAction = editMenu->addAction(tr("Вырезать"));
    cutAction->setShortcut(QKeySequence::Cut);
    connect(cutAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::cut);
    auto *copyAction = editMenu->addAction(tr("Копировать"));
    copyAction->setShortcut(QKeySequence::Copy);
    connect(copyAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::copy);
    auto *pasteAction = editMenu->addAction(tr("Вставить"));
    pasteAction->setShortcut(QKeySequence::Paste);
    connect(pasteAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::paste);
    auto *selectAllAction = editMenu->addAction(tr("Выделить всё"));
    selectAllAction->setShortcut(QKeySequence::SelectAll);
    connect(selectAllAction, &QAction::triggered, sourceEditor_, &QPlainTextEdit::selectAll);

    editMenu->addSeparator();
    auto *boldAction = editMenu->addAction(tr("Полужирный"));
    boldAction->setObjectName(QStringLiteral("formatBoldAction"));
    boldAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(boldAction, &QAction::triggered, this, [this] { wrapSelection("<strong>", "</strong>"); });
    auto *italicAction = editMenu->addAction(tr("Курсив"));
    italicAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    connect(italicAction, &QAction::triggered, this, [this] { wrapSelection("<em>", "</em>"); });
    auto *underlineAction = editMenu->addAction(tr("Подчёркнутый"));
    underlineAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    connect(underlineAction, &QAction::triggered, this, [this] { wrapSelection("<u>", "</u>"); });

    auto *paragraphAction = editMenu->addAction(tr("Абзац"));
    connect(paragraphAction, &QAction::triggered, this, [this] { wrapSelection("<p>", "</p>"); });
    auto *heading1Action = editMenu->addAction(tr("Заголовок 1"));
    connect(heading1Action, &QAction::triggered, this, [this] { wrapSelection("<h1>", "</h1>"); });
    auto *heading2Action = editMenu->addAction(tr("Заголовок 2"));
    connect(heading2Action, &QAction::triggered, this, [this] { wrapSelection("<h2>", "</h2>"); });
    auto *heading3Action = editMenu->addAction(tr("Заголовок 3"));
    connect(heading3Action, &QAction::triggered, this, [this] { wrapSelection("<h3>", "</h3>"); });
    auto *quoteAction = editMenu->addAction(tr("Цитата"));
    connect(quoteAction, &QAction::triggered, this, [this] { wrapSelection("<blockquote>", "</blockquote>"); });
    auto *unorderedListAction = editMenu->addAction(tr("Маркированный список"));
    connect(unorderedListAction, &QAction::triggered, this, [this] {
        wrapSelection("<ul>\n<li>", "</li>\n</ul>");
    });
    auto *orderedListAction = editMenu->addAction(tr("Нумерованный список"));
    connect(orderedListAction, &QAction::triggered, this, [this] {
        wrapSelection("<ol>\n<li>", "</li>\n</ol>");
    });
    auto *linkAction = editMenu->addAction(tr("Вставить ссылку…"));
    connect(linkAction, &QAction::triggered, this, [this] { insertLink(); });
    auto *imageAction = editMenu->addAction(tr("Вставить изображение из книги…"));
    connect(imageAction, &QAction::triggered, this, [this] { insertImage(); });
    auto *ruleAction = editMenu->addAction(tr("Горизонтальная линия"));
    connect(ruleAction, &QAction::triggered, this, [this] {
        QTextCursor cursor = sourceEditor_->textCursor();
        cursor.insertText(QStringLiteral("<hr />"));
        sourceEditor_->setTextCursor(cursor);
        sourceEditor_->setFocus();
    });

    auto *toolbar = addToolBar(tr("Книга"));
    toolbar->setMovable(false);
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction_);
    toolbar->addAction(backAction);
    toolbar->addAction(forwardAction);
    toolbar->addSeparator();
    toolbar->addAction(previousChapter);
    toolbar->addAction(nextChapter);
    toolbar->addSeparator();
    toolbar->addAction(zoomOutAction);
    toolbar->addAction(zoomInAction);
    toolbar->addAction(findAction);

    auto *formatToolbar = addToolBar(tr("Разметка"));
    formatToolbar->setMovable(false);
    formatToolbar->addAction(boldAction);
    formatToolbar->addAction(italicAction);
    formatToolbar->addAction(underlineAction);
    formatToolbar->addSeparator();
    formatToolbar->addAction(paragraphAction);
    formatToolbar->addAction(heading1Action);
    formatToolbar->addAction(heading2Action);
    formatToolbar->addAction(heading3Action);
    formatToolbar->addSeparator();
    formatToolbar->addAction(unorderedListAction);
    formatToolbar->addAction(orderedListAction);
    formatToolbar->addAction(linkAction);
    formatToolbar->addAction(imageAction);

    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *current, QTreeWidgetItem *previous) {
        if (!current) return;
        const QString archivePath = current->data(0, Qt::UserRole).toString();
        if (archivePath.isEmpty()) return;
        if (sourceEditor_->document()->isModified() && !confirmSaveChanges()) {
            QSignalBlocker blocker(tree_);
            tree_->setCurrentItem(previous);
            return;
        }
        try {
            const QByteArray source = EpubArchive::readResource(epubPath_, archivePath);
            currentArchivePath_ = archivePath;
            sourceEditor_->setPlainText(QString::fromUtf8(source));
            sourceEditor_->document()->setModified(false);
            reader_->openChapter(epubPath_, archivePath);
            const int chapterNumber = tree_->indexOfTopLevelItem(current) + 1;
            statusBar()->showMessage(
                tr("Глава %1 из %2 — %3")
                    .arg(chapterNumber)
                    .arg(chapters_.size())
                    .arg(current->text(0)));
        } catch (const std::exception &error) {
            QMessageBox::critical(this, tr("Не удалось открыть главу"), QString::fromUtf8(error.what()));
        }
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

void MainWindow::rebuildRecentMenu() {
    if (!recentMenu_) return;
    recentMenu_->clear();
    QSettings settings;
    QStringList recent = settings.value(QStringLiteral("recentBooks")).toStringList();
    recent.removeDuplicates();
    for (const QString &path : recent) {
        auto *action = recentMenu_->addAction(QFileInfo(path).fileName());
        action->setObjectName(QStringLiteral("recentBookAction"));
        action->setData(path);
        action->setToolTip(path);
        connect(action, &QAction::triggered, this, [this, path] { openEpub(path); });
    }
    if (recent.isEmpty()) {
        auto *empty = recentMenu_->addAction(tr("Список пуст"));
        empty->setEnabled(false);
    }
    recentMenu_->addSeparator();
    auto *clearAction = recentMenu_->addAction(tr("Очистить список"));
    connect(clearAction, &QAction::triggered, this, [this] {
        QSettings settings;
        settings.remove(QStringLiteral("recentBooks"));
        rebuildRecentMenu();
    });
}

void MainWindow::wrapSelection(const QString &openingTag, const QString &closingTag) {
    QTextCursor cursor = sourceEditor_->textCursor();
    const int start = cursor.selectionStart();
    if (cursor.hasSelection()) {
        QString selected = cursor.selectedText();
        selected.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        cursor.insertText(openingTag + selected + closingTag);
        cursor.setPosition(start);
    } else {
        cursor.insertText(openingTag + closingTag);
        cursor.setPosition(start + openingTag.size());
    }
    sourceEditor_->setTextCursor(cursor);
    sourceEditor_->setFocus();
}

void MainWindow::insertLink() {
    bool accepted = false;
    const QString target = QInputDialog::getText(
        this, tr("Вставить ссылку"), tr("Адрес или якорь:"), QLineEdit::Normal,
        QStringLiteral("https://"), &accepted).trimmed();
    if (!accepted || target.isEmpty()) return;
    const QString safeTarget = QUrl(target).toString(QUrl::FullyEncoded).toHtmlEscaped();
    wrapSelection(QStringLiteral("<a href=\\"") + safeTarget + QStringLiteral("\\">"),
                  QStringLiteral("</a>"));
}

void MainWindow::insertImage() {
    if (currentArchivePath_.isEmpty() || imageArchivePaths_.isEmpty()) {
        QMessageBox::information(this, tr("Вставить изображение"),
                                 tr("В этой книге не найдено изображений для вставки."));
        return;
    }
    bool accepted = false;
    const QString archiveImage = QInputDialog::getItem(
        this, tr("Вставить изображение"), tr("Изображение из книги:"),
        imageArchivePaths_, 0, false, &accepted);
    if (!accepted || archiveImage.isEmpty()) return;

    const QString chapterDirectory = QFileInfo(currentArchivePath_).path();
    const QString relativePath = QDir(chapterDirectory).relativeFilePath(archiveImage);
    QTextCursor cursor = sourceEditor_->textCursor();
    const QString alt = cursor.hasSelection()
                            ? cursor.selectedText().toHtmlEscaped()
                            : QFileInfo(archiveImage).completeBaseName().toHtmlEscaped();
    cursor.insertText(QStringLiteral("<img src=\\"") + relativePath.toHtmlEscaped() +
                      QStringLiteral("\\" alt=\\"") + alt + QStringLiteral("\\" />"));
    sourceEditor_->setTextCursor(cursor);
    sourceEditor_->setFocus();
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

bool MainWindow::saveCurrentChapter() {
    if (currentArchivePath_.isEmpty()) return false;
    const QByteArray contents = sourceEditor_->toPlainText().toUtf8();
    try {
        validateXhtml(contents);
        EpubArchive::writeResource(epubPath_, currentArchivePath_, contents);
        sourceEditor_->document()->setModified(false);
        reader_->openChapter(epubPath_, currentArchivePath_);
        statusBar()->showMessage(tr("Глава сохранена в EPUB"), 4000);
        return true;
    } catch (const std::exception &error) {
        QMessageBox::critical(this, tr("Не удалось сохранить главу"),
                              QString::fromUtf8(error.what()));
        return false;
    }
}

bool MainWindow::confirmSaveChanges() {
    if (!sourceEditor_->document()->isModified()) return true;
    const auto answer = QMessageBox::warning(
        this, tr("Есть несохранённые изменения"),
        tr("Сохранить изменения текущей главы?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if (answer == QMessageBox::Save) return saveCurrentChapter();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (confirmSaveChanges()) event->accept();
    else event->ignore();
}

void MainWindow::openEpub(const QString &path) {
    try {
        const EpubBook book = EpubArchive::inspect(path);
        if (!confirmSaveChanges()) return;
        epubPath_ = QFileInfo(path).absoluteFilePath();
        QStringList recent = QSettings().value(QStringLiteral("recentBooks")).toStringList();
        recent.removeAll(epubPath_);
        recent.prepend(epubPath_);
        while (recent.size() > 10) recent.removeLast();
        QSettings().setValue(QStringLiteral("recentBooks"), recent);
        rebuildRecentMenu();
        imageArchivePaths_.clear();
        for (const EpubResource &resource : book.resources) {
            if (resource.mediaType.startsWith(QStringLiteral("image/")))
                imageArchivePaths_.push_back(resource.archivePath);
        }
        currentArchivePath_.clear();
        tree_->clear();
        chapters_.clear();
        reader_->clear();
        sourceEditor_->clear();
        sourceEditor_->document()->setModified(false);
        searchTerm_.clear();

        bookInfo_ = tr("Название: %1\nАвтор: %2\nФайл: %3\nМатериалов: %4\n\nГлавы книги можно редактировать и сохранять в EPUB.")
                        .arg(book.title, book.creator, QFileInfo(path).fileName())
                        .arg(book.resources.size());

        for (const QString &id : book.readingOrder) {
            const auto it = std::find_if(book.resources.cbegin(), book.resources.cend(),
                                         [&id](const EpubResource &item) { return item.id == id; });
            if (it == book.resources.cend()) continue;
            auto *chapter = new QTreeWidgetItem(tree_);
            chapter->setText(0, chapterHeading(epubPath_, *it));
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
