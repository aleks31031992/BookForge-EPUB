#include "main_window.h"

#include "../editor/book_page.h"

#include <QAction>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QFont>
#include <QLineEdit>
#include <stdexcept>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <QCheckBox>

#include <algorithm>
#include <exception>

namespace {
constexpr auto world = QWebEngineScript::ApplicationWorld;
constexpr int ResourceRole = Qt::UserRole;

QString jsCall(const QString &name, const QVariant &value) {
    const auto args = QJsonArray{QJsonValue(name), QJsonValue::fromVariant(value)};
    return "globalThis.BookForge.command(..."
        + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)) + ")";
}
QString errorText(const QVariantMap &result) {
    return result.value("error", QObject::tr("The visual editor did not respond.")).toString();
}
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    resize(1400, 900);
    setDockNestingEnabled(true);
    setWindowTitle("BookForge EPUB[*]");
    auto *bookDock = new QDockWidget(tr("Структура книги"), this);
    tree_ = new QTreeWidget(bookDock);
    tree_->setHeaderHidden(true);
    tree_->setMinimumWidth(220);
    bookDock->setWidget(tree_);
    addDockWidget(Qt::LeftDockWidgetArea, bookDock);

    auto *propertiesDock = new QDockWidget(tr("Свойства"), this);
    properties_ = new QLabel(tr("Книга не открыта"), propertiesDock);
    properties_->setWordWrap(true);
    properties_->setTextFormat(Qt::PlainText);
    properties_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    properties_->setMargin(12);
    properties_->setMinimumWidth(200);
    propertiesDock->setWidget(properties_);
    addDockWidget(Qt::RightDockWidgetArea, propertiesDock);

    stack_ = new QStackedWidget(this);
    placeholder_ = new QLabel(tr("Откройте EPUB, чтобы начать редактирование.\nCtrl+O"), stack_);
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setWordWrap(true);
    stack_->addWidget(placeholder_);
    view_ = new QWebEngineView(stack_);
    view_->setContextMenuPolicy(Qt::NoContextMenu);
    view_->setAcceptDrops(false);
    profile_ = createBookProfile(this);
    handler_ = new BookSchemeHandler(profile_);
    profile_->installUrlSchemeHandler("bookforge", handler_);
    page_ = new BookPage(profile_, view_);
    view_->setPage(page_);
    stack_->addWidget(view_);
    setCentralWidget(stack_);

    status_ = new QLabel(tr("Нет открытой книги"), this);
    statusBar()->addPermanentWidget(status_, 1);
    buildActions();
    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item, QTreeWidgetItem *) { chooseResource(item); });
    connect(page_, &QWebEnginePage::loadFinished, this, [this](bool ok) {
        if (!loading_ || active_.isEmpty()) return;
        loading_ = false;
        if (!ok) {
            placeholder_->setText(tr("Не удалось открыть главу."));
            stack_->setCurrentWidget(placeholder_);
            setBusy(false);
            return;
        }
        QFile script(":/editor/visual_editor.js");
        if (!script.open(QIODevice::ReadOnly)) {
            showError(tr("Не найден модуль редактора."));
            setBusy(false);
            return;
        }
        const auto token = generation_;
        page_->runJavaScript(QString::fromUtf8(script.readAll()), world,
            [guard = QPointer<MainWindow>(this), token](const QVariant &result) {
                if (!guard || token != guard->generation_) return;
                guard->ready_ = result.toBool();
                if (!guard->ready_) {
                    guard->placeholder_->setText(guard->tr("Глава не является поддерживаемым XHTML."));
                    guard->stack_->setCurrentWidget(guard->placeholder_);
                } else {
                    guard->stack_->setCurrentWidget(guard->view_);
                    guard->view_->setFocus();
                }
                guard->setBusy(false);
                guard->pollState();
            });
    });
    connect(page_, &QWebEnginePage::renderProcessTerminated, this, [this](auto, int) {
        if (!active_.isEmpty()) {
            rendererLost_ = true;
            loading_ = false;
            ++generation_;
            pollPending_ = false;
            ready_ = false;
            setBusy(false);
            showError(tr("Движок редактора остановился. Несохранённые изменения текущей главы "
                         "могут быть потеряны. Сохранение заблокировано; откройте книгу заново только "
                         "после проверки сохранённой копии."));
        }
    });
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &MainWindow::pollState);
    timer->start(500);
    refreshUi();
}

MainWindow::~MainWindow() {
    // The page must be destroyed before its off-the-record profile.
    ++generation_;
    ready_ = false;
    delete view_;
    view_ = nullptr;
    delete profile_;
    profile_ = nullptr;
}

void MainWindow::buildActions() {
    auto *file = menuBar()->addMenu(tr("Файл"));
    open_ = file->addAction(tr("Открыть EPUB…"), QKeySequence(QKeySequence::Open), this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Открыть EPUB"), {}, tr("Книги EPUB (*.epub)"));
        if (!path.isEmpty()) openEpub(path);
    });
    save_ = file->addAction(tr("Сохранить"), QKeySequence(QKeySequence::Save), this, [this] { saveBook(false); });
    saveAs_ = file->addAction(tr("Сохранить как…"), QKeySequence(QKeySequence::SaveAs), this, [this] { saveBook(true); });
    file->addSeparator();
    file->addAction(tr("Выход"), QKeySequence(QKeySequence::Quit), this, &QWidget::close);

    auto *editMenu = menuBar()->addMenu(tr("Правка"));
    auto *formatMenu = menuBar()->addMenu(tr("Формат"));
    auto *tableMenu = menuBar()->addMenu(tr("Таблица"));
    formatBar_ = addToolBar(tr("Форматирование"));
    formatBar_->setObjectName("formatBar");
    formatBar_->setMovable(true);
    addToolBarBreak();
    tableBar_ = addToolBar(tr("Таблицы"));
    tableBar_->setObjectName("tableBar");
    auto add = [&](const QString &id, const QString &caption, const QString &tip,
                   QToolBar *bar, QMenu *menu, bool toggle = false,
                   const QKeySequence &key = QKeySequence{}) {
        auto *a = new QAction(caption, this);
        a->setToolTip(tip);
        a->setStatusTip(tip);
        a->setCheckable(toggle);
        a->setShortcut(key);
        bar->addAction(a);
        menu->addAction(a);
        actions_.insert(id, a);
        if (id.startsWith("table:") && id != "table:insert") tableActions_.append(a);
        connect(a, &QAction::triggered, this, [this, id] { command(id); });
        return a;
    };
    add("undo", tr("↶"), tr("Отменить"), formatBar_, editMenu);
    add("redo", tr("↷"), tr("Повторить"), formatBar_, editMenu);
    formatBar_->addSeparator();
    blocks_ = new QComboBox(formatBar_);
    blocks_->addItem(tr("Абзац"), "p");
    for (int i = 1; i <= 6; ++i) blocks_->addItem(tr("Заголовок %1").arg(i), "h" + QString::number(i));
    blocks_->addItem(tr("Цитата"), "blockquote");
    blocks_->addItem(tr("Предформатированный"), "pre");
    formatBar_->addWidget(blocks_);
    connect(blocks_, &QComboBox::activated, this, [this](int index) { command("formatBlock", blocks_->itemData(index)); });
    add("bold", tr("Ж"), tr("Полужирный (Ctrl+B)"), formatBar_, formatMenu, true, QKeySequence::Bold)->setFont([]{ QFont f; f.setBold(true); return f; }());
    add("italic", tr("К"), tr("Курсив (Ctrl+I)"), formatBar_, formatMenu, true, QKeySequence::Italic)->setFont([]{ QFont f; f.setItalic(true); return f; }());
    add("underline", tr("Ч"), tr("Подчёркнутый"), formatBar_, formatMenu, true, QKeySequence::Underline)->setFont([]{ QFont f; f.setUnderline(true); return f; }());
    add("strikeThrough", tr("З"), tr("Зачёркнутый"), formatBar_, formatMenu, true)->setFont([]{ QFont f; f.setStrikeOut(true); return f; }());
    add("subscript", "x₂", tr("Подстрочный индекс"), formatBar_, formatMenu, true, QKeySequence("Ctrl+="));
    add("superscript", "x²", tr("Надстрочный индекс"), formatBar_, formatMenu, true, QKeySequence("Ctrl+Shift+="));
    formatBar_->addSeparator();
    auto color = [&](const QString &id, const QString &label, const QString &title, QToolBar *bar, QMenu *menu) {
        auto *a = new QAction(label, this);
        a->setToolTip(title);
        bar->addAction(a); menu->addAction(a);
        connect(a, &QAction::triggered, this, [this,id,title] { chooseColor(id,title); });
        actions_.insert(id, a);
        if (id.startsWith("table:")) tableActions_.append(a);
    };
    color("foreColor", tr("Цвет"), tr("Цвет текста"), formatBar_, formatMenu);
    color("hiliteColor", tr("Маркер"), tr("Фон выделенного текста"), formatBar_, formatMenu);
    color("pageColor", tr("Фон"), tr("Цвет фона всей главы"), formatBar_, formatMenu);
    auto *family = new QComboBox(formatBar_);
    for (const QString &font : QStringList{"serif", "sans-serif", "monospace", "Georgia", "Arial", "Times New Roman"})
        family->addItem(font);
    family->setToolTip(tr("Семейство шрифта"));
    formatBar_->addWidget(family);
    connect(family, &QComboBox::textActivated, this, [this](const QString &font){ command("fontName", font); });
    auto *size = new QComboBox(formatBar_);
    for (int i = 1; i <= 7; ++i) size->addItem(QString::number(i), QString::number(i));
    size->setCurrentIndex(2);
    size->setToolTip(tr("Размер шрифта (относительный, 1–7)"));
    formatBar_->addWidget(size);
    connect(size, &QComboBox::activated, this, [this,size](int i){ command("fontSize", size->itemData(i)); });
    formatBar_->addSeparator();
    add("justifyLeft", tr("←"), tr("По левому краю"), formatBar_, formatMenu, true);
    add("justifyCenter", tr("↔"), tr("По центру"), formatBar_, formatMenu, true);
    add("justifyRight", tr("→"), tr("По правому краю"), formatBar_, formatMenu, true);
    add("justifyFull", tr("≡"), tr("По ширине"), formatBar_, formatMenu, true);
    add("insertUnorderedList", tr("• Список"), tr("Маркированный список"), formatBar_, formatMenu, true);
    add("insertOrderedList", tr("1. Список"), tr("Нумерованный список"), formatBar_, formatMenu, true);
    add("indent", tr("→|"), tr("Увеличить отступ"), formatBar_, formatMenu);
    add("outdent", tr("|←"), tr("Уменьшить отступ"), formatBar_, formatMenu);
    add("removeFormat", tr("Очистить"), tr("Очистить форматирование выделения"), formatBar_, formatMenu);
    auto *link = formatMenu->addAction(tr("Вставить ссылку…"), this, &MainWindow::createLink);
    formatBar_->addAction(link); actions_.insert("link", link);
    add("unlink", tr("Убрать ссылку"), tr("Удалить ссылку"), formatBar_, formatMenu);
    auto *paragraph = formatMenu->addMenu(tr("Свойства абзаца"));
    auto *paragraphColor = paragraph->addAction(tr("Цвет фона абзаца…"), this,
        [this] { chooseColor("paragraphBackground", tr("Цвет фона абзаца")); });
    actions_.insert("paragraphBackground", paragraphColor);
    auto numericStyle = [this](QMenu *menu, const QString &id, const QString &label,
        double initial, double minimum, double maximum, int decimals, const QString &unit) {
        auto *a = menu->addAction(label);
        actions_.insert(id, a);
        if (id.startsWith("table:")) tableActions_.append(a);
        connect(a, &QAction::triggered, this, [=,this] {
            bool ok = false;
            double number = QInputDialog::getDouble(this, label, label, initial, minimum, maximum, decimals, &ok);
            if (ok) {
                if (unit == "%numeric") command(id, number);
                else command(id, QString::number(number, 'f', decimals) + unit);
            }
        });
    };
    numericStyle(paragraph,"paragraphLineHeight",tr("Межстрочный интервал (множитель)"),1.4,0.8,4.0,1,"");
    numericStyle(paragraph,"paragraphIndent",tr("Отступ первой строки (em)"),1.2,0,8,1,"em");
    numericStyle(paragraph,"paragraphSpaceBefore",tr("Интервал перед абзацем (em)"),0.5,0,10,1,"em");
    numericStyle(paragraph,"paragraphSpaceAfter",tr("Интервал после абзаца (em)"),0.5,0,10,1,"em");
    auto *clearParagraph = paragraph->addAction(tr("Сбросить применённые свойства абзаца"), this,
        [this] { command("paragraphReset"); });
    actions_.insert("paragraphReset", clearParagraph);
    auto *search = editMenu->addAction(tr("Найти в главе…"), QKeySequence(QKeySequence::Find), this, [this] {
        if (!ready_ || busy_) return;
        bool ok = false;
        const auto query = QInputDialog::getText(this, tr("Поиск"), tr("Найти текст:"), QLineEdit::Normal, {}, &ok);
        if (ok && !query.isEmpty()) {
            page_->findText(query);
            view_->setFocus();
        }
    });
    actions_.insert("find", search);
    auto *viewMenu = menuBar()->addMenu(tr("Вид"));
    viewMenu->addAction(tr("Увеличить масштаб"), QKeySequence("Ctrl++"), this,
        [this] { view_->setZoomFactor(qMin(3.0, view_->zoomFactor() + 0.1)); });
    viewMenu->addAction(tr("Уменьшить масштаб"), QKeySequence("Ctrl+-"), this,
        [this] { view_->setZoomFactor(qMax(0.5, view_->zoomFactor() - 0.1)); });
    viewMenu->addAction(tr("Масштаб 100%"), QKeySequence("Ctrl+0"), this,
        [this] { view_->setZoomFactor(1.0); });

    auto *insert = tableMenu->addAction(tr("Вставить таблицу…"), this, &MainWindow::insertTable);
    tableBar_->addAction(insert); actions_.insert("table:insert", insert);
    add("table:rowBefore", tr("+ Строка ↑"), tr("Добавить строку выше"), tableBar_, tableMenu);
    add("table:rowAfter", tr("+ Строка ↓"), tr("Добавить строку ниже"), tableBar_, tableMenu);
    add("table:rowDelete", tr("− Строка"), tr("Удалить текущую строку"), tableBar_, tableMenu);
    tableBar_->addSeparator();
    add("table:colBefore", tr("+ Столбец ←"), tr("Добавить столбец слева"), tableBar_, tableMenu);
    add("table:colAfter", tr("+ Столбец →"), tr("Добавить столбец справа"), tableBar_, tableMenu);
    add("table:colDelete", tr("− Столбец"), tr("Удалить столбец"), tableBar_, tableMenu);
    tableBar_->addSeparator();
    add("table:mergeRight", tr("Объед. →"), tr("Объединить с ячейкой справа"), tableBar_, tableMenu);
    add("table:mergeDown", tr("Объед. ↓"), tr("Объединить с ячейкой снизу"), tableBar_, tableMenu);
    add("table:split", tr("Разделить"), tr("Разделить объединённую ячейку"), tableBar_, tableMenu);
    add("table:header", tr("TH/TD"), tr("Переключить заголовочную/обычную ячейку"), tableBar_, tableMenu);
    color("table:cellColor", tr("Фон ячейки"), tr("Цвет фона текущей ячейки"), tableBar_, tableMenu);
    auto *align = new QComboBox(tableBar_);
    align->addItem(tr("Верх"), "top"); align->addItem(tr("Центр"), "middle"); align->addItem(tr("Низ"), "bottom");
    align->setToolTip(tr("Вертикальное выравнивание ячейки"));
    tableBar_->addWidget(align);
    connect(align, &QComboBox::activated, this, [this,align](int i) { command("table:cellAlign", align->itemData(i)); });
    auto *cellProperties = tableMenu->addMenu(tr("Свойства таблицы и ячейки"));
    numericStyle(cellProperties,"table:cellPadding",tr("Внутренний отступ ячейки (px)"),4,0,50,0,"%numeric");
    numericStyle(cellProperties,"table:cellBorder",tr("Толщина границы (px)"),1,0,10,0,"%numeric");
    numericStyle(cellProperties,"table:tableWidth",tr("Ширина таблицы (%)"),100,10,100,0,"%numeric");
    add("table:delete", tr("Удалить таблицу"), tr("Удалить всю таблицу"), tableBar_, tableMenu);
}

void MainWindow::refreshUi() {
    open_->setEnabled(!busy_);
    save_->setEnabled(!busy_ && session_ && !rendererLost_);
    saveAs_->setEnabled(save_->isEnabled());
    tree_->setEnabled(!busy_);
    view_->setEnabled(!busy_ && ready_);
    formatBar_->setEnabled(!busy_ && ready_);
    tableBar_->setEnabled(!busy_ && ready_);
    for (auto *a : actions_) a->setEnabled(!busy_ && ready_);
    // Table actions are enabled after the next state poll, only while inside a cell.
    for (auto *a : tableActions_) a->setEnabled(false);
    setWindowModified(unsaved_ || currentDirty_ || rendererLost_);
    status_->setText(active_.isEmpty() ? tr("Выберите главу XHTML") :
        busy_ ? tr("Обработка…") : rendererLost_ ? tr("Движок остановлен") :
        ready_ ? tr("Визуальный режим • %1").arg(active_) : tr("Глава недоступна"));
}

void MainWindow::setBusy(bool value) {
    busy_ = value;
    refreshUi();
}

void MainWindow::openEpub(const QString &path) {
    if (busy_) return;
    confirmLeave([this,path] { openBook(path); });
}

void MainWindow::openBook(const QString &path) {
    try {
        auto next = std::make_unique<QTemporaryDir>();
        if (!next->isValid() || !QFile::copy(path, next->filePath("source.epub")))
            throw std::runtime_error("Cannot create private EPUB snapshot");
        const auto book = EpubArchive::inspect(next->filePath("source.epub"));
        ++generation_;
        pollPending_ = false;
        ready_ = false; loading_ = false; active_.clear(); currentItem_ = nullptr;
        drafts_.clear(); unsaved_ = currentDirty_ = rendererLost_ = false;
        session_ = std::move(next);
        snapshot_ = session_->filePath("source.epub");
        originalPath_ = path;
        savePath_.clear(); book_ = book;
        handler_->setBook(snapshot_, book_);
        QSignalBlocker block(tree_);
        tree_->clear();
        auto *root = new QTreeWidgetItem(tree_, {book.title.isEmpty() ? QFileInfo(path).fileName() : book.title});
        auto *spine = new QTreeWidgetItem(root, {tr("Главы (порядок чтения)")});
        auto *resources = new QTreeWidgetItem(root, {tr("Ресурсы EPUB")});
        QTreeWidgetItem *first = nullptr;
        for (const auto &id : book.readingOrder) {
            for (int i = 0; i < book.resources.size(); ++i) if (book.resources[i].id == id) {
                auto *item = new QTreeWidgetItem(spine, {book.resources[i].href});
                item->setData(0, ResourceRole, i);
                if (!first && book.resources[i].editable()) first = item;
                break;
            }
        }
        for (int i = 0; i < book.resources.size(); ++i) {
            auto *item = new QTreeWidgetItem(resources, {book.resources[i].href});
            item->setData(0, ResourceRole, i);
            if (!first && book.resources[i].editable()) first = item;
        }
        root->setExpanded(true); spine->setExpanded(true);
        setWindowTitle(QFileInfo(path).fileName() + " — BookForge EPUB[*]");
        tree_->setCurrentItem(first ? first : root);
        loadResource(first ? first : root);
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

void MainWindow::chooseResource(QTreeWidgetItem *item) {
    if (busy_ || item == currentItem_) return;
    capture([this,item](bool ok) {
        if (ok) loadResource(item);
        else {
            QSignalBlocker block(tree_);
            tree_->setCurrentItem(currentItem_);
        }
    });
}

void MainWindow::loadResource(QTreeWidgetItem *item) {
    ++generation_; pollPending_ = false;
    currentItem_ = item;
    ready_ = false; loading_ = false; currentDirty_ = false; active_.clear();
    stack_->setCurrentWidget(placeholder_);
    const auto data = item ? item->data(0, ResourceRole) : QVariant();
    properties_->setText(tr("Название: %1\nАвтор: %2\nПакет: %3\nРесурсов: %4")
        .arg(book_.title, book_.creator, book_.packagePath).arg(book_.resources.size()));
    if (!data.isValid()) {
        placeholder_->setText(tr("Выберите главу в дереве книги."));
        setBusy(false);
        return;
    }
    const auto &resource = book_.resources.at(data.toInt());
    properties_->setText(properties_->text() + tr("\n\nФайл: %1\nТип: %2\nID: %3").arg(resource.href, resource.mediaType, resource.id));
    if (!resource.editable()) {
        placeholder_->setText(tr("Этот ресурс не является главой XHTML.\nНеизменённый ресурс будет сохранён в EPUB."));
        setBusy(false);
        return;
    }
    try {
        const auto bytes = drafts_.contains(resource.archivePath)
            ? drafts_.value(resource.archivePath) : EpubArchive::read(snapshot_, resource.archivePath);
        EpubArchive::validateXhtml(bytes);
        active_ = resource.archivePath;
        placeholder_->setText(tr("Загрузка главы…"));
        loading_ = true;
        setBusy(true);
        page_->loadChapter(BookSchemeHandler::urlFor(active_));
    } catch (const std::exception &e) {
        placeholder_->setText(tr("Глава не может быть открыта:\n%1").arg(QString::fromUtf8(e.what())));
        setBusy(false);
    }
}

void MainWindow::capture(std::function<void(bool)> done) {
    if (rendererLost_) { showError(tr("Состояние главы потеряно; сохранение заблокировано.")); done(false); return; }
    if (!ready_) { done(true); return; }
    setBusy(true);
    const auto token = generation_;
    page_->runJavaScript("globalThis.BookForge.capture()", world,
        [guard = QPointer<MainWindow>(this), token, done = std::move(done)](const QVariant &value) mutable {
            if (!guard || token != guard->generation_) return;
            auto *self = guard.data();
            const auto result = value.toMap();
            if (!result.value("ok").toBool()) {
                self->setBusy(false); self->showError(errorText(result)); done(false); return;
            }
            if (result.value("changed").toBool()) {
                try {
                    const QByteArray xml = result.value("xml").toString().toUtf8();
                    EpubArchive::validateXhtml(xml);
                    self->drafts_.insert(self->active_, xml);
                    self->handler_->setDraft(self->active_, xml);
                    self->unsaved_ = true;
                } catch (const std::exception &e) {
                    self->setBusy(false); self->showError(QString::fromUtf8(e.what())); done(false); return;
                }
                self->page_->runJavaScript("globalThis.BookForge.accept()", world);
            }
            self->currentDirty_ = false;
            self->setBusy(false);
            done(true);
        });
}

void MainWindow::saveBook(bool saveAs, std::function<void(bool)> done) {
    if (busy_ || !session_ || rendererLost_) { if (done) done(false); return; }
    capture([this,saveAs,done = std::move(done)](bool ok) mutable {
        if (!ok) { if (done) done(false); return; }
        QString target = savePath_;
        if (saveAs || target.isEmpty()) {
            const QFileInfo info(originalPath_);
            target = QFileDialog::getSaveFileName(this, tr("Сохранить EPUB"),
                target.isEmpty() ? info.dir().filePath(info.completeBaseName() + "-edited.epub") : target,
                tr("Книги EPUB (*.epub)"));
            if (target.isEmpty()) { if (done) done(false); return; }
            if (!target.endsWith(".epub", Qt::CaseInsensitive)) target += ".epub";
            if (QFileInfo::exists(target) && QMessageBox::question(this, tr("Подтвердите замену"),
                tr("Заменить существующий файл?\n%1").arg(target)) != QMessageBox::Yes) {
                if (done) done(false); return;
            }
        }
        setBusy(true);
        try {
            EpubArchive::save(snapshot_, target, drafts_);
            savePath_ = target; unsaved_ = false; currentDirty_ = false;
            setWindowTitle(QFileInfo(target).fileName() + " — BookForge EPUB[*]");
            statusBar()->showMessage(tr("EPUB сохранён и проверен"), 5000);
            setBusy(false);
            if (done) done(true);
        } catch (const std::exception &e) {
            setBusy(false); showError(QString::fromUtf8(e.what()));
            if (done) done(false);
        }
    });
}

void MainWindow::confirmLeave(std::function<void()> done) {
    if (rendererLost_) {
        if (QMessageBox::question(this, tr("Движок остановлен"),
            tr("Оставить текущую сессию без сохранения?")) == QMessageBox::Yes) done();
        return;
    }
    capture([this,done = std::move(done)](bool ok) {
        if (!ok) return;
        if (!unsaved_) { done(); return; }
        const auto choice = QMessageBox::warning(this, tr("Несохранённые изменения"),
            tr("Сохранить изменения книги перед продолжением?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (choice == QMessageBox::Discard) done();
        else if (choice == QMessageBox::Save) saveBook(false, [done](bool saved) { if (saved) done(); });
    });
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (closing_) { event->accept(); return; }
    event->ignore();
    if (busy_) return;
    confirmLeave([this] { closing_ = true; QTimer::singleShot(0, this, &QWidget::close); });
}

void MainWindow::command(const QString &name, const QVariant &value) {
    if (!ready_ || busy_) return;
    if ((name == "table:delete" || name == "table:rowDelete" || name == "table:colDelete") &&
        QMessageBox::question(this, tr("Удалить"), tr("Удалить выбранный элемент таблицы вместе с содержимым?")) != QMessageBox::Yes)
        return;
    // Do not disable the view before JS restores the bookmarked selection.
    const auto token = generation_;
    page_->runJavaScript(jsCall(name, value), world,
        [guard = QPointer<MainWindow>(this), token](const QVariant &result) {
            if (!guard || token != guard->generation_) return;
            const auto map = result.toMap();
            if (!map.value("ok").toBool()) guard->statusBar()->showMessage(errorText(map), 5000);
            guard->view_->setFocus();
            guard->pollState();
        });
}

void MainWindow::chooseColor(const QString &commandName, const QString &title) {
    if (!ready_ || busy_) return;
    auto c = QColorDialog::getColor(Qt::black, this, title);
    if (c.isValid()) command(commandName, c.name());
}

void MainWindow::insertTable() {
    if (!ready_ || busy_) return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Вставить таблицу"));
    auto *layout = new QFormLayout(&dlg);
    auto *rows = new QSpinBox(&dlg); rows->setRange(1,100); rows->setValue(3);
    auto *cols = new QSpinBox(&dlg); cols->setRange(1,30); cols->setValue(3);
    auto *header = new QCheckBox(tr("Первая строка — заголовки"), &dlg);
    layout->addRow(tr("Строки"), rows); layout->addRow(tr("Столбцы"), cols); layout->addRow(header);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addRow(buttons);
    if (dlg.exec() == QDialog::Accepted)
        command("table:insert", QVariantMap{{"rows", rows->value()}, {"cols", cols->value()}, {"header", header->isChecked()}});
}

void MainWindow::createLink() {
    if (!ready_ || busy_) return;
    bool ok = false;
    const auto href = QInputDialog::getText(this, tr("Ссылка"), tr("Адрес или относительный путь к главе:"), QLineEdit::Normal, {}, &ok).trimmed();
    const QUrl url(href, QUrl::StrictMode);
    if (ok && !href.isEmpty() && url.isValid() &&
        (url.isRelative() || url.scheme() == "https" || url.scheme() == "http" || url.scheme() == "mailto"))
        command("createLink", href);
    else if (ok) showError(tr("Недопустимый адрес ссылки."));
}

void MainWindow::pollState() {
    if (!ready_ || busy_ || pollPending_) return;
    pollPending_ = true;
    const auto token = generation_;
    page_->runJavaScript("globalThis.BookForge.state()", world,
        [guard = QPointer<MainWindow>(this), token](const QVariant &value) {
            if (!guard || token != guard->generation_) return;
            auto *self = guard.data();
            self->pollPending_ = false;
            if (!self->ready_ || self->busy_) return;
            const auto state = value.toMap();
            if (state.isEmpty()) return;
            self->currentDirty_ = state.value("dirty").toBool();
            self->setWindowModified(self->unsaved_ || self->currentDirty_);
            self->actions_.value("undo")->setEnabled(state.value("undo").toBool());
            self->actions_.value("redo")->setEnabled(state.value("redo").toBool());
            const auto formats = state.value("formats").toMap();
            for (auto it = formats.cbegin(); it != formats.cend(); ++it)
                if (auto *a = self->actions_.value(it.key())) a->setChecked(it.value().toBool());
            const int block = self->blocks_->findData(state.value("block").toString().toLower());
            if (block >= 0) { QSignalBlocker blocker(self->blocks_); self->blocks_->setCurrentIndex(block); }
            for (auto *a : self->tableActions_) a->setEnabled(state.value("table").toBool());
        });
}
void MainWindow::showError(const QString &message) {
    QMessageBox::critical(this, tr("BookForge EPUB"), message);
}
