#include "main_window.h"

#include "../editor/book_page.h"
#include "source_highlighter.h"
#include "toolbar_icons.h"
#include "style_panel.h"

#include <QAction>
#include <QCloseEvent>
#include <QColorDialog>
#include <QClipboard>
#include <QComboBox>
#include <QTabBar>
#include <QDoubleSpinBox>
#include <QCompleter>
#include <QAbstractItemView>
#include <QDialog>
#include <QUuid>
#include <QListWidget>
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
#include <QApplication>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QToolButton>
#include <QSettings>
#include <QDateTime>
#include <QStyle>
#include <QStringDecoder>
#include <QRegularExpression>
#include <QTextDocument>
#include <QScrollBar>
#include <QSizePolicy>
#include <utility>
#include <QTreeWidgetItemIterator>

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
    systemPalette_ = QApplication::palette();
    QSettings settings;
    theme_ = settings.value("appearance/theme", "system").toString();
    darkPage_ = settings.value("appearance/darkPage", false).toBool();
    resize(1500, 900);
    setDockNestingEnabled(true);
    setWindowTitle("BookForge EPUB[*]");
    auto *bookDock = new QDockWidget(tr("Структура книги"), this);
    tree_ = new QTreeWidget(bookDock);
    tree_->setHeaderHidden(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_,&QTreeWidget::customContextMenuRequested,this,[this](const QPoint &point){
        auto *item=tree_->itemAt(point);if(!item||busy_||sourceEditing_||!item->data(0,ResourceRole).isValid())return;
        if(!item->isSelected()){QSignalBlocker block(tree_);tree_->clearSelection();tree_->setCurrentItem(item);item->setSelected(true);}
        const auto entries=selectedResources();if(entries.isEmpty())return;
        QMenu menu(this);menu.addSection(tr("Ресурсов: %1").arg(entries.size()));
        menu.addAction(tr("Переименовать… (F2)"),this,&MainWindow::renameSelectedResources);
        menu.addAction(tr("Удалить… (Del)"),this,&MainWindow::deleteSelectedResources);
        menu.exec(tree_->viewport()->mapToGlobal(point));
    });
    auto *removeResource=new QAction(tr("Удалить ресурсы"),tree_);removeResource->setShortcut(QKeySequence(Qt::Key_Delete));removeResource->setShortcutContext(Qt::WidgetWithChildrenShortcut);tree_->addAction(removeResource);
    connect(removeResource,&QAction::triggered,this,&MainWindow::deleteSelectedResources);
    auto *renameResourceAction=new QAction(tr("Переименовать ресурсы"),tree_);renameResourceAction->setShortcut(QKeySequence(Qt::Key_F2));renameResourceAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);tree_->addAction(renameResourceAction);
    connect(renameResourceAction,&QAction::triggered,this,&MainWindow::renameSelectedResources);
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
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view_,&QWidget::customContextMenuRequested,this,&MainWindow::showElementMenu);
    view_->setAcceptDrops(false);
    profile_ = createBookProfile(this);
    handler_ = new BookSchemeHandler(profile_);
    profile_->installUrlSchemeHandler("bookforge", handler_);
    page_ = new BookPage(profile_, view_);
    view_->setPage(page_);
    stack_->addWidget(view_);
    auto *editorArea=new QWidget(this);
    auto *editorLayout=new QVBoxLayout(editorArea);editorLayout->setContentsMargins(0,0,0,0);editorLayout->setSpacing(0);
    fileTabs_=new QTabBar(editorArea);fileTabs_->setObjectName("openFileTabs");fileTabs_->setTabsClosable(true);fileTabs_->setMovable(true);fileTabs_->setExpanding(false);fileTabs_->setUsesScrollButtons(true);fileTabs_->setElideMode(Qt::ElideMiddle);
    fileTabs_->hide();editorLayout->addWidget(fileTabs_);editorLayout->addWidget(stack_,1);setCentralWidget(editorArea);
    connect(fileTabs_,&QTabBar::currentChanged,this,[this](int index){
        if(index<0||busy_||sourceEditing_)return;
        if(auto *item=itemForEntry(fileTabs_->tabData(index).toString()))tree_->setCurrentItem(item);
    });
    connect(fileTabs_,&QTabBar::tabCloseRequested,this,&MainWindow::closeTab);

    status_ = new QLabel(tr("Нет открытой книги"), this);
    statusBar()->addPermanentWidget(status_, 1);
    buildSourceDock();
    buildActions();
    applyTheme();
    connect(tree_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item, QTreeWidgetItem *) { chooseResource(item); });
    connect(tree_,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int){chooseResource(item);});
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
                    if(!guard->sourceRestoreFocus_)guard->view_->setFocus();
                    guard->updateDarkPreview();
                    if(!guard->sourceRestoreFocus_)guard->jumpToFragment();
                    guard->refreshOutline();
                    guard->applyPendingChapterActions();
                }
                guard->setBusy(false);
                if(guard->sourceRestoreFocus_){guard->sourceRestoreFocus_=false;guard->source_->setFocus();}
                guard->applySearchSelection();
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
#ifndef BOOKFORGE_TESTING
    if(QSettings().value("updates/automatic",true).toBool())QTimer::singleShot(3500,this,[this]{
        const auto last=QSettings().value("updates/lastCheck").toDateTime();
        if(QSettings().value("updates/automatic",true).toBool() &&
           (!last.isValid()||last.secsTo(QDateTime::currentDateTimeUtc())>=86400))checkUpdates(false);
    });
#endif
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
    auto *topBar = addToolBar(tr("Основные команды"));
    topBar->setObjectName("mainBar");
    topBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    topBar->setIconSize(QSize(22,22));
    topBar->addAction(open_); addIconAction("open",open_);
    topBar->addAction(save_); addIconAction("save",save_);
    topBar->addAction(saveAs_); addIconAction("saveAs",saveAs_);
    topBar->addSeparator();
    sourceToggle_ = sourceDock_->toggleViewAction();
    sourceToggle_->setText(tr("Код текущего файла"));
    sourceToggle_->setToolTip(tr("Показать или скрыть код текущего файла (F4)"));
    sourceToggle_->setShortcut(QKeySequence("F4"));
    topBar->addAction(sourceToggle_); addIconAction("source",sourceToggle_);
    backAction_=topBar->addAction(tr("Назад по ссылке"),this,[this]{
        if(busy_ || sourceEditing_ || navigation_.isEmpty()) return;
        const auto target=navigation_.takeLast(); navigateTo(target.first,target.second);
    });
    backAction_->setObjectName("backLink");
    addIconAction("back",backAction_);
    backAction_->setShortcut(QKeySequence("Alt+Left"));
    auto *outlineAction=topBar->addAction(tr("Оглавление главы"),this,&MainWindow::showOutline);
    addIconAction("outline",outlineAction);
    auto *spacer=new QWidget(topBar);
    spacer->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    topBar->addWidget(spacer);
    settingsAction_=topBar->addAction(tr("Настройки программы"), this, &MainWindow::showSettings);
    settingsAction_->setToolTip(tr("Настройки программы: тема, холст, масштаб"));
    addIconAction("settings",settingsAction_);
    addToolBarBreak();
    formatBar_ = addToolBar(tr("Форматирование"));
    formatBar_->setObjectName("formatBar");
    formatBar_->setMovable(true);
    addToolBarBreak();
    tableBar_ = addToolBar(tr("Таблицы"));
    tableBar_->setObjectName("tableBar");
    // A rounded group is one toolbar item. Related commands stay together when moved.
    auto group = [](QToolBar *bar, const QString &tip) {
        auto *frame = new QFrame(bar);
        frame->setObjectName("toolGroup"); frame->setToolTip(tip);
        auto *row = new QHBoxLayout(frame);
        row->setContentsMargins(3,2,3,2); row->setSpacing(1);
        bar->addWidget(frame);
        return row;
    };
    auto *historyGroup=group(formatBar_,tr("История"));
    auto *paragraphGroup=group(formatBar_,tr("Уровень заголовка и тип абзаца"));
    auto *textGroup=group(formatBar_,tr("Начертание текста"));
    auto *colorGroup=group(formatBar_,tr("Цвета и шрифт"));
    auto *alignGroup=group(formatBar_,tr("Выравнивание и отступы"));
    auto *listGroup=group(formatBar_,tr("Списки"));
    auto *insertGroup=group(formatBar_,tr("Ссылки, линии и очистка"));
    auto *tableGeneral=group(tableBar_,tr("Таблица"));
    auto *rowGroup=group(tableBar_,tr("Строки"));
    auto *columnGroup=group(tableBar_,tr("Столбцы"));
    auto *cellGroup=group(tableBar_,tr("Ячейки и объединения"));
    auto *tableStyle=group(tableBar_,tr("Оформление таблицы"));
    auto groupFor=[&](const QString &id)->QHBoxLayout* {
        if(id=="undo"||id=="redo")return historyGroup;
        if(QStringList{"bold","italic","underline","strikeThrough","subscript","superscript"}.contains(id))return textGroup;
        if(QStringList{"foreColor","hiliteColor","pageColor"}.contains(id))return colorGroup;
        if(id.startsWith("justify")||id=="indent"||id=="outdent")return alignGroup;
        if(id.endsWith("List"))return listGroup;
        if(id=="paragraphize")return paragraphGroup;
        if(id=="table:insert"||id=="table:delete")return tableGeneral;
        if(id.startsWith("table:row"))return rowGroup;
        if(id.startsWith("table:col"))return columnGroup;
        if(id=="table:cellColor"||id=="table:tableWidth"||id.startsWith("table:align"))return tableStyle;
        if(id.startsWith("table:"))return cellGroup;
        return insertGroup;
    };
    auto put=[&](const QString &id,QAction *a){
        addIconAction(id,a);
        auto *button=new QToolButton;
        button->setDefaultAction(a);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setIconSize(QSize(21,21));button->setAutoRaise(true);
        button->setFixedSize(29,30);
        groupFor(id)->addWidget(button);
    };
    auto add = [&](const QString &id, const QString &caption, const QString &tip,
                   QToolBar *bar, QMenu *menu, bool toggle = false,
                   const QKeySequence &key = QKeySequence{}) {
        auto *a = new QAction(tip, this);
        a->setToolTip(tip);
        a->setStatusTip(tip);
        a->setCheckable(toggle);
        a->setShortcut(key);
        Q_UNUSED(bar); Q_UNUSED(caption);
        put(id,a);
        menu->addAction(a);
        actions_.insert(id, a);
        if (id.startsWith("table:") && id != "table:insert") tableActions_.append(a);
        connect(a, &QAction::triggered, this, [this, id] { command(id); });
        return a;
    };
    add("undo", tr("↶"), tr("Отменить"), formatBar_, editMenu);
    add("redo", tr("↷"), tr("Повторить"), formatBar_, editMenu);

    blocks_ = new QComboBox(formatBar_);
    blocks_->addItem(tr("Абзац"), "p");
    for (int i = 1; i <= 6; ++i) blocks_->addItem(tr("H%1 — Заголовок").arg(i), "h" + QString::number(i));
    blocks_->addItem(tr("Цитата"), "blockquote");
    blocks_->addItem(tr("Предформатированный"), "pre");
    blocks_->setMinimumContentsLength(12); blocks_->setToolTip(tr("Абзац, заголовки H1–H6, цитата"));
    paragraphGroup->addWidget(blocks_);
    connect(blocks_, &QComboBox::activated, this, [this](int index) { command("formatBlock", blocks_->itemData(index)); });
    add("paragraphize", "¶", tr("Преобразовать выделение в абзацы (Ctrl+Shift+P)"), formatBar_, formatMenu, false, QKeySequence("Ctrl+Shift+P"));
    add("bold", tr("Ж"), tr("Полужирный (Ctrl+B)"), formatBar_, formatMenu, true, QKeySequence::Bold)->setFont([]{ QFont f; f.setBold(true); return f; }());
    add("italic", tr("К"), tr("Курсив (Ctrl+I)"), formatBar_, formatMenu, true, QKeySequence::Italic)->setFont([]{ QFont f; f.setItalic(true); return f; }());
    add("underline", tr("Ч"), tr("Подчёркнутый"), formatBar_, formatMenu, true, QKeySequence::Underline)->setFont([]{ QFont f; f.setUnderline(true); return f; }());
    add("strikeThrough", tr("З"), tr("Зачёркнутый"), formatBar_, formatMenu, true)->setFont([]{ QFont f; f.setStrikeOut(true); return f; }());
    add("subscript", "x₂", tr("Подстрочный индекс"), formatBar_, formatMenu, true, QKeySequence("Ctrl+="));
    add("superscript", "x²", tr("Надстрочный индекс"), formatBar_, formatMenu, true, QKeySequence("Ctrl+Shift+="));

    auto color = [&](const QString &id, const QString &label, const QString &title, QToolBar *bar, QMenu *menu) {
        auto *a = new QAction(title, this);
        a->setToolTip(title);
        Q_UNUSED(bar); Q_UNUSED(label);
        put(id,a); menu->addAction(a);
        connect(a, &QAction::triggered, this, [this,id,title] { chooseColor(id,title); });
        actions_.insert(id, a);
        if (id.startsWith("table:")) tableActions_.append(a);
    };
    color("foreColor", tr("Цвет"), tr("Цвет текста"), formatBar_, formatMenu);
    color("hiliteColor", tr("Маркер"), tr("Фон выделенного текста"), formatBar_, formatMenu);
    color("pageColor", tr("Фон"), tr("Цвет фона всей главы"), formatBar_, formatMenu);
    family_ = new QComboBox(formatBar_);
    auto fonts=QFontDatabase::families();fonts.prepend("Google Sans");fonts.prepend("monospace");fonts.prepend("sans-serif");fonts.prepend("serif");fonts.removeDuplicates();
    family_->addItems(fonts);family_->setEditable(true);family_->setInsertPolicy(QComboBox::NoInsert);family_->setToolTip(tr("Все установленные шрифты и шрифты книги"));family_->setMinimumWidth(150);family_->setMaximumWidth(205);
    family_->completer()->setFilterMode(Qt::MatchContains);colorGroup->addWidget(family_);
    connect(family_,&QComboBox::textActivated,this,[this](const QString &font){if(!font.trimmed().isEmpty())command("fontName",font.trimmed());});
    fontSize_=new QComboBox(formatBar_);fontSize_->setEditable(true);fontSize_->setInsertPolicy(QComboBox::NoInsert);
    for(int pt:{8,9,10,11,12,14,16,18,20,24,28,32,36,48,72})fontSize_->addItem(QString::number(pt)+"pt");
    fontSize_->setCurrentText("12pt");fontSize_->setToolTip(tr("Размер шрифта: pt, px, em, rem или %"));fontSize_->setMaximumWidth(90);colorGroup->addWidget(fontSize_);
    connect(fontSize_,&QComboBox::textActivated,this,[this](QString size){size=size.trimmed();if(QRegularExpression("^\\d+(?:[.,]\\d+)?$").match(size).hasMatch())size+="pt";command("fontSizeCss",size);});

    add("justifyLeft", tr("←"), tr("По левому краю"), formatBar_, formatMenu, true);
    add("justifyCenter", tr("↔"), tr("По центру"), formatBar_, formatMenu, true);
    add("justifyRight", tr("→"), tr("По правому краю"), formatBar_, formatMenu, true);
    add("justifyFull", tr("≡"), tr("По ширине"), formatBar_, formatMenu, true);
    add("insertUnorderedList", tr("• Список"), tr("Маркированный список"), formatBar_, formatMenu, true);
    add("insertOrderedList", tr("1. Список"), tr("Нумерованный список"), formatBar_, formatMenu, true);
    auto *markers=new QComboBox(formatBar_);markers->setToolTip(tr("Форма маркера списка"));markers->setObjectName("listMarkers");
    markers->addItem(tr("● Круг"),"disc");markers->addItem(tr("○ Пустой круг"),"circle");markers->addItem(tr("■ Квадрат"),"square");markers->addItem(tr("▸ Треугольник"),"triangle");markers->addItem(tr("◆ Ромб"),"diamond");markers->addItem(tr("➜ Стрелка"),"arrow");markers->addItem(tr("– Тире"),"dash");markers->addItem(tr("✓ Галочка"),"check");markers->setMaximumWidth(125);listGroup->addWidget(markers);
    connect(markers,&QComboBox::activated,this,[this,markers](int i){command("listMarker",markers->itemData(i));});
    auto *numberMenu=formatMenu->addMenu(tr("Нумерация и вложенные списки"));
    for(const auto &pair:QList<QPair<QString,QString>>{{"continueNumbering",tr("Продолжить нумерацию")},{"restartNumbering",tr("Начать с 1")},{"nestBullets",tr("Вложить маркированный список в предыдущий пункт")}}){
        auto *action=numberMenu->addAction(pair.second,this,[this,id=pair.first]{command(id);});actions_[pair.first]=action;
    }
    auto *numberButton=new QToolButton(formatBar_);numberButton->setText("1→");numberButton->setMenu(numberMenu);numberButton->setPopupMode(QToolButton::InstantPopup);numberButton->setToolTip(tr("Продолжить / начать заново / вложить список"));listGroup->addWidget(numberButton);
    auto *caseMenu=formatMenu->addMenu(tr("Регистр текста"));
    auto *caseButton=new QToolButton(formatBar_);caseButton->setText("Aa");caseButton->setToolTip(tr("Изменить регистр текста"));caseButton->setPopupMode(QToolButton::InstantPopup);caseButton->setMenu(caseMenu);textGroup->addWidget(caseButton);
    for(const auto &[name,mode]:QList<QPair<QString,QString>>{{tr("все строчные"),"lower"},{tr("ВСЕ ПРОПИСНЫЕ"),"upper"},{tr("Как в предложении"),"sentence"}}){
        auto *a=caseMenu->addAction(name,this,[this,mode]{command("textCase",mode);});actions_.insert("case:"+mode,a);
    }
    add("indent", tr("→|"), tr("Увеличить отступ"), formatBar_, formatMenu);
    add("outdent", tr("|←"), tr("Уменьшить отступ"), formatBar_, formatMenu);
    add("removeFormat", tr("Очистить"), tr("Очистить форматирование выделения"), formatBar_, formatMenu);
    auto *link = formatMenu->addAction(tr("Вставить ссылку…"), this, &MainWindow::createLink);
    put("link",link); actions_.insert("link", link);
    add("unlink", tr("Убрать ссылку"), tr("Удалить ссылку"), formatBar_, formatMenu);
    add("insertHorizontalRule",tr("Линия"),tr("Вставить разделительную линию"),formatBar_,formatMenu);
    add("removeHorizontalRule",tr("Удалить линию"),tr("Удалить выбранную разделительную линию"),formatBar_,formatMenu);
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
    auto *border=paragraph->addAction(tr("Рамка абзаца…"),this,&MainWindow::editBorder);put("paragraphBorder",border);actions_.insert("paragraphBorder",border);
    auto *clearParagraph = paragraph->addAction(tr("Сбросить применённые свойства абзаца"), this,
        [this] { command("paragraphReset"); });
    actions_.insert("paragraphReset", clearParagraph);
    auto *viewMenu = menuBar()->addMenu(tr("Вид"));
    viewMenu->addAction(sourceToggle_);
    viewMenu->addAction(outlineAction);
    viewMenu->addAction(settingsAction_);
    viewMenu->addAction(tr("Увеличить масштаб"), QKeySequence("Ctrl++"), this,
        [this] { view_->setZoomFactor(qMin(3.0, view_->zoomFactor() + 0.1)); });
    viewMenu->addAction(tr("Уменьшить масштаб"), QKeySequence("Ctrl+-"), this,
        [this] { view_->setZoomFactor(qMax(0.5, view_->zoomFactor() - 0.1)); });
    viewMenu->addAction(tr("Масштаб 100%"), QKeySequence("Ctrl+0"), this,
        [this] { view_->setZoomFactor(1.0); });

    auto *insert = tableMenu->addAction(tr("Вставить таблицу…"), this, &MainWindow::insertTable);
    put("table:insert",insert); actions_.insert("table:insert", insert);
    add("table:rowBefore", tr("+ Строка ↑"), tr("Добавить строку выше"), tableBar_, tableMenu);
    add("table:rowAfter", tr("+ Строка ↓"), tr("Добавить строку ниже"), tableBar_, tableMenu);
    add("table:rowDelete", tr("− Строка"), tr("Удалить текущую строку"), tableBar_, tableMenu);

    add("table:colBefore", tr("+ Столбец ←"), tr("Добавить столбец слева"), tableBar_, tableMenu);
    add("table:colAfter", tr("+ Столбец →"), tr("Добавить столбец справа"), tableBar_, tableMenu);
    add("table:colDelete", tr("− Столбец"), tr("Удалить столбец"), tableBar_, tableMenu);

    add("table:mergeRight", tr("Объед. →"), tr("Объединить с ячейкой справа"), tableBar_, tableMenu);
    add("table:mergeDown", tr("Объед. ↓"), tr("Объединить с ячейкой снизу"), tableBar_, tableMenu);
    add("table:split", tr("Разделить"), tr("Разделить объединённую ячейку"), tableBar_, tableMenu);
    add("table:header", tr("TH/TD"), tr("Переключить выделенные ячейки TH/TD"), tableBar_, tableMenu);
    add("table:makeHeader", tr("TH"), tr("Сделать выделенные ячейки заголовочными (th)"), tableBar_, tableMenu);
    add("table:makeData", tr("TD"), tr("Сделать выделенные ячейки обычными (td)"), tableBar_, tableMenu);
    color("table:cellColor", tr("Фон ячейки"), tr("Цвет фона текущей ячейки"), tableBar_, tableMenu);
    auto *cellAlignmentMenu=tableMenu->addMenu(tr("Выравнивание ячеек"));
    for(const auto &pair: QList<QPair<QString,QString>>{{"table:alignLeft",tr("По левому краю")},{"table:alignCenter",tr("По центру горизонтально")},{"table:alignRight",tr("По правому краю")},{"table:alignTop",tr("По верхнему краю")},{"table:alignMiddle",tr("По центру вертикально")},{"table:alignBottom",tr("По нижнему краю")}})
        add(pair.first,pair.second,pair.second,tableBar_,cellAlignmentMenu);
    auto *cellProperties = tableMenu->addMenu(tr("Свойства таблицы и ячейки"));
    numericStyle(cellProperties,"table:cellPadding",tr("Внутренний отступ ячейки (px)"),4,0,50,0,"%numeric");
    numericStyle(cellProperties,"table:cellBorder",tr("Толщина границы (px)"),1,0,10,0,"%numeric");
    auto *tableWidth=cellProperties->addAction(tr("Ширина таблицы…"),this,&MainWindow::editTableWidth);actions_["table:tableWidth"]=tableWidth;tableActions_.append(tableWidth);put("table:tableWidth",tableWidth);
    add("table:joinPrevious", tr("Объед. ↑"), tr("Объединить с предыдущей таблицей"), tableBar_, tableMenu);
    add("table:joinNext", tr("Объед. ↓"), tr("Объединить со следующей таблицей"), tableBar_, tableMenu);
    add("table:delete", tr("Удалить таблицу"), tr("Удалить всю таблицу"), tableBar_, tableMenu);
    buildWorkspaceTools(file,editMenu,viewMenu,topBar);
    buildImageBar();
}

void MainWindow::refreshUi() {
    open_->setEnabled(!busy_ && !sourceEditing_);
    if(recentMenu_)recentMenu_->setEnabled(!busy_&&!sourceEditing_);
    if(metadataAction_)metadataAction_->setEnabled(session_&&!busy_&&!sourceEditing_&&!rendererLost_);
    if(validatorAction_)validatorAction_->setEnabled(session_&&!busy_&&!sourceEditing_&&!rendererLost_);
    if(autoNavigation_)autoNavigation_->setEnabled(session_&&!busy_&&!sourceEditing_&&!rendererLost_);
    if(stylesAction_)stylesAction_->setEnabled(session_&&!sourceEditing_&&!rendererLost_);
    if(stylesPanel_)stylesPanel_->setEnabled(session_&&!busy_&&!sourceEditing_&&!rendererLost_);
    if(searchAction_)searchAction_->setEnabled(session_&&!busy_&&!rendererLost_);
    if(replaceAction_)replaceAction_->setEnabled(session_&&!busy_&&!rendererLost_);
    if(searchDialog_)searchDialog_->setEnabled(session_&&!busy_&&!rendererLost_);
    if(fileTabs_)fileTabs_->setEnabled(!busy_&&!sourceEditing_);
    if(imageBar_)imageBar_->setEnabled(!busy_&&ready_&&!sourceEditing_);
    if(globalStylesAction_)globalStylesAction_->setEnabled(session_&&!busy_&&!sourceEditing_&&!rendererLost_);
    save_->setEnabled(!busy_ && !sourceEditing_ && session_ && !rendererLost_);
    saveAs_->setEnabled(save_->isEnabled());
    tree_->setEnabled(!busy_ && !sourceEditing_);
    view_->setEnabled(!busy_ && ready_ && !sourceEditing_);
    formatBar_->setEnabled(!busy_ && ready_ && !sourceEditing_);
    tableBar_->setEnabled(!busy_ && ready_ && !sourceEditing_);
    for (auto *a : actions_) a->setEnabled(!busy_ && ready_ && !sourceEditing_);
    // Table actions are enabled after the next state poll, only while inside a cell.
    for (auto *a : tableActions_) a->setEnabled(false);
    if(sourceToggle_) sourceToggle_->setEnabled(!sourceEditing_);
    if(backAction_) backAction_->setEnabled(!busy_ && !sourceEditing_ && !navigation_.isEmpty());
    if(editSource_) editSource_->setEnabled(!busy_ && sourceWritable_ && !sourceEditing_ &&
        (sourceType_!="application/xhtml+xml" || !loading_));
    if(applySource_) applySource_->setEnabled(!busy_ && sourceEditing_);
    if(cancelSource_) cancelSource_->setEnabled(!busy_ && sourceEditing_);
    if(formatSource_)formatSource_->setEnabled(!busy_&&sourceWritable_&&ready_&&sourceType_=="application/xhtml+xml");
    if(source_) source_->setReadOnly(!sourceWritable_ || busy_ || sourcePending_);
    if(cancelSource_)cancelSource_->setVisible(sourceEditing_);
    if(textStyleBar_)textStyleBar_->setEnabled(!busy_&&ready_&&!sourceEditing_);
    setWindowModified(unsaved_ || currentDirty_ || rendererLost_ || (sourceEditing_ && sourceObservedText_!=sourceCommittedText_));
    status_->setText(sourceEditing_ ? tr("Редактирование кода • %1").arg(sourcePath_) : active_.isEmpty() ? tr("Выберите главу XHTML") :
        busy_ ? tr("Обработка…") : rendererLost_ ? tr("Движок остановлен") :
        ready_ ? tr("Визуальный режим • %1").arg(active_) : tr("Глава недоступна"));
}

void MainWindow::setBusy(bool value) {
    busy_ = value;
    refreshUi();
}

void MainWindow::openEpub(const QString &path) {
    if (busy_ || sourceEditing_) return;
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
        navigation_.clear(); pendingFragment_.clear();
        drafts_.clear(); unsaved_ = currentDirty_ = rendererLost_ = false;
        session_ = std::move(next);
        snapshot_ = session_->filePath("source.epub");
        originalPath_ = path;
        rememberRecent(path);
        resetSearch();
        savePath_.clear(); book_ = book;
        navigationSignature_.clear();if(navigationTimer_)navigationTimer_->stop();
        if(autoNavigation_){bool enabled=false;for(const auto &r:book_.resources)if(r.editable())try{if(resourceBytes(r.archivePath).contains("data-bf-navigation")){enabled=true;break;}}catch(...){}QSignalBlocker b(autoNavigation_);autoNavigation_->setChecked(enabled);}
        handler_->setBook(snapshot_, book_);
        refreshStyles();
        {QSignalBlocker tabs(fileTabs_);while(fileTabs_->count())fileTabs_->removeTab(0);}
        outlineCache_.clear();outlineCacheDraft_.clear();pendingHeading_=-1;pendingImage_.clear();pendingBookmark_.clear();pendingSourceElement_.clear();
        setWindowTitle(QFileInfo(path).fileName()+" — BookForge EPUB[*]");
        rebuildBookTree();
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

void MainWindow::rebuildBookTree(const QString &target) {
        QSignalBlocker block(tree_);
        tree_->clear();
        auto *root = new QTreeWidgetItem(tree_, {book_.title.isEmpty() ? QFileInfo(originalPath_).fileName() : book_.title});
        auto *spine = new QTreeWidgetItem(root, {tr("Главы (порядок чтения)")});
        auto *resources = new QTreeWidgetItem(root, {tr("Ресурсы EPUB")});
        QTreeWidgetItem *first = nullptr;
        for (const auto &id : book_.readingOrder) {
            for (int i = 0; i < book_.resources.size(); ++i) if (book_.resources[i].id == id) {
                auto *item = new QTreeWidgetItem(spine, {book_.resources[i].href});
                item->setData(0, ResourceRole, i);
                if (!first && book_.resources[i].editable()) first = item;
                break;
            }
        }
        // Keep spine in reading order; show the same manifest resources grouped
        // by media type and their actual archive directory. No ZIP paths change.
        QHash<QString,QTreeWidgetItem*> types,folders;
        for (int i = 0; i < book_.resources.size(); ++i) {
            const auto &r=book_.resources[i];if(r.archivePath.isEmpty())continue;
            QString type=tr("Прочее");
            if(r.editable())type=tr("Текст (XHTML)");
            else if(r.mediaType=="text/css")type=tr("Стили CSS");
            else if(r.mediaType.startsWith("image/"))type=tr("Изображения");
            else if(r.mediaType.startsWith("font/")||r.mediaType.contains("font")||r.mediaType.contains("opentype"))type=tr("Шрифты");
            else if(r.mediaType.startsWith("audio/")||r.mediaType.startsWith("video/"))type=tr("Аудио и видео");
            else if(r.mediaType=="application/x-dtbncx+xml")type=tr("Оглавление NCX");
            auto *category=types.value(type);
            if(!category){category=new QTreeWidgetItem(resources,{type});category->setIcon(0,style()->standardIcon(QStyle::SP_DirIcon));category->setFlags(category->flags()&~Qt::ItemIsSelectable);types[type]=category;}
            const auto dir=QFileInfo(r.archivePath).path();const auto key=type+"|"+dir;
            auto *folder=folders.value(key);
            if(!folder){folder=new QTreeWidgetItem(category,{dir});folder->setIcon(0,style()->standardIcon(QStyle::SP_DirIcon));folder->setFlags(folder->flags()&~Qt::ItemIsSelectable);folders[key]=folder;}
            auto *item=new QTreeWidgetItem(folder,{QFileInfo(r.archivePath).fileName()});item->setIcon(0,style()->standardIcon(QStyle::SP_FileIcon));item->setToolTip(0,r.archivePath);item->setData(0,ResourceRole,i);
            if(!first&&r.editable())first=item;
        }
        for(auto *group:{root,spine,resources})group->setFlags(group->flags()&~Qt::ItemIsSelectable);
        resources->setExpanded(true);
        root->setExpanded(true); spine->setExpanded(true);
        auto *chosen=target.isEmpty()?first:itemForEntry(target);if(!chosen)chosen=first?first:root;
        tree_->setCurrentItem(chosen);loadResource(chosen);
}

void MainWindow::chooseResource(QTreeWidgetItem *item) {
    if (busy_ || sourceEditing_ || item == currentItem_ || !item || !item->data(0,ResourceRole).isValid()) return;
    if(QApplication::keyboardModifiers().testFlag(Qt::ControlModifier)||QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier))return;
    pendingFragment_.clear();
    capture([this,item](bool ok) {
        if (ok) loadResource(item);
        else {
            QSignalBlocker block(tree_);
            tree_->setCurrentItem(currentItem_);
        }
    });
}

void MainWindow::loadResource(QTreeWidgetItem *item) {
    ++generation_; pollPending_ = false; sourcePending_=false; sourceRevision_=-1; outlineRevision_=-1;
    const auto previousSource=sourcePath_;
    const auto nextData=item?item->data(0,ResourceRole):QVariant();
    const bool sameResource=nextData.isValid()&&book_.resources.at(nextData.toInt()).archivePath==previousSource;
    sourcePath_.clear(); sourceType_.clear(); sourceWritable_=false; sourceEditing_=false;
    visualSourceTarget_.clear();lastSourceTarget_.clear();sourceLocations_.clear();sourceMapText_.clear();
    if(!sameResource)setSourceText(QString());
    sourceStatus_->setText(tr("Выберите текстовый ресурс."));
    if(outline_) outline_->clear();
    currentItem_ = item;
    updateImageBar({});updateTextStyles({});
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
    ensureTab(resource.archivePath);
    properties_->setText(properties_->text() + tr("\n\nФайл: %1\nТип: %2\nID: %3").arg(resource.href, resource.mediaType, resource.id));
    sourcePath_=resource.archivePath;sourceType_=resource.mediaType;sourceWritable_=resource.sourceEditable();
    highlighter_->setLanguage(sourceType_=="text/css");
    updateSourceFromDisk();
    if(sourceRestorePos_>=0){
        QTextCursor c(source_->document());c.setPosition(qMin(sourceRestoreAnchor_,int(source_->toPlainText().size())));c.setPosition(qMin(sourceRestorePos_,int(source_->toPlainText().size())),QTextCursor::KeepAnchor);source_->setTextCursor(c);
        source_->verticalScrollBar()->setValue(sourceRestoreScroll_);sourceRestorePos_=sourceRestoreAnchor_=-1;
    }
    if (!resource.editable()) {
        if(sourceWritable_) sourceDock_->show();
        placeholder_->setText(tr("Этот ресурс не является главой XHTML.\nТекстовые ресурсы доступны в панели кода (F4)."));
        setBusy(false);
        applySearchSelection();
        refreshOutline();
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
        placeholder_->setText(tr("Черновик XHTML требует исправления:\n%1").arg(QString::fromUtf8(e.what())));
        sourceDock_->show();
        sourceStatus_->setText(tr("Некорректный XHTML — исправьте код или выполните следующую замену. Сохранение EPUB заблокировано."));
        setBusy(false);applySearchSelection();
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
            self->refreshNavigationDrafts();
            self->currentDirty_ = false;
            self->sourceRevision_ = -1;
            if(self->sourceDock_->isVisible())self->updateSourceFromDisk();
            self->setBusy(false);
            done(true);
        });
}

void MainWindow::saveBook(bool saveAs, std::function<void(bool)> done) {
    if (busy_ || sourceEditing_ || !session_ || rendererLost_) { if (done) done(false); return; }
    capture([this,saveAs,done = std::move(done)](bool ok) mutable {
        if (!ok) { if (done) done(false); return; }
        for(const auto &r:book_.resources)if(r.editable()&&drafts_.contains(r.archivePath)){
            try{EpubArchive::validateXhtml(drafts_.value(r.archivePath));}catch(const std::exception &e){
                showError(tr("Нельзя сохранить EPUB: исправьте черновик %1.\n%2").arg(r.href,QString::fromUtf8(e.what())));if(done)done(false);return;
            }
        }
        const QFileInfo info(savePath_.isEmpty()?originalPath_:savePath_);
        QString stem=info.completeBaseName();int version=1;
        const QRegularExpression versionRx(R"((?:[-_ ]v)([0-9]+)$)",QRegularExpression::CaseInsensitiveOption);
        const auto previous=versionRx.match(stem);if(previous.hasMatch()){version=previous.captured(1).toInt()+1;stem.chop(previous.capturedLength());}
        stem.remove(QRegularExpression(R"((?:[-_ ]edited)+$)",QRegularExpression::CaseInsensitiveOption));
        QString target;
        do{target=info.dir().filePath(stem+QString("-v%1.epub").arg(version++,3,10,QChar('0')));}while(QFileInfo::exists(target));
        if(saveAs||savePath_.isEmpty()){
            target=QFileDialog::getSaveFileName(this,tr("Сохранить версию EPUB"),target,tr("Книги EPUB (*.epub)"));
            if(target.isEmpty()){if(done)done(false);return;}
            if(!target.endsWith(".epub",Qt::CaseInsensitive))target+=".epub";
            if(QFileInfo::exists(target)&&QMessageBox::question(this,tr("Подтвердите замену"),tr("Заменить существующий файл?\n%1").arg(target))!=QMessageBox::Yes){if(done)done(false);return;}
        }
        setBusy(true);
        try {
            EpubArchive::save(snapshot_, target, drafts_);
            savePath_ = target; rememberRecent(target); unsaved_ = false; currentDirty_ = false;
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
    if(stylesPanel_&&!stylesPanel_->confirmDiscard())return;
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
    if(sourceEditing_) {
        QMessageBox::information(this,tr("Код"),tr("Исправьте некорректный XHTML или отмените неприменённые изменения кода."));
        return;
    }
    confirmLeave([this] { closing_ = true; QTimer::singleShot(0, this, &QWidget::close); });
}

void MainWindow::command(const QString &name, const QVariant &value) {
    if (!ready_ || busy_ || sourceEditing_) return;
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
            if(map.contains("message"))guard->statusBar()->showMessage(map.value("message").toString(),5000);
            else if(map.contains("count"))guard->statusBar()->showMessage(guard->tr("Соединено абзацев: %1").arg(map.value("count").toInt()),5000);
            guard->view_->setFocus();
            guard->pollState();
        });
}

void MainWindow::chooseColor(const QString &commandName, const QString &title) {
    if (!ready_ || busy_ || sourceEditing_) return;
    auto c = QColorDialog::getColor(Qt::black, this, title);
    if (c.isValid()) command(commandName, c.name());
}

void MainWindow::insertTable() {
    if (!ready_ || busy_ || sourceEditing_) return;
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
    if(!ready_||busy_||sourceEditing_)return;
    capture([this](bool ok){
        if(!ok)return;
        struct Choice{QString path;BookStructure::Target target;};
        QList<Choice> choices;QDialog dialog(this);dialog.setWindowTitle(tr("Вставить ссылку"));dialog.resize(720,560);
        auto *layout=new QVBoxLayout(&dialog);auto *filter=new QLineEdit(&dialog);filter->setPlaceholderText(tr("Найти главу, таблицу, рисунок или якорь…"));layout->addWidget(filter);
        auto *list=new QListWidget(&dialog);layout->addWidget(list,1);
        for(const auto &r:book_.resources)if(r.editable()){
            choices.append({r.archivePath,{}});list->addItem(tr("Файл • %1").arg(QFileInfo(r.href).fileName()));
            try{for(const auto &t:BookStructure::linkTargets(resourceBytes(r.archivePath))){
                choices.append({r.archivePath,t});auto *item=new QListWidgetItem(QString("%1 • %2 — %3").arg(t.tag.toUpper(),t.title,QFileInfo(r.href).fileName()),list);item->setToolTip(r.archivePath+" #"+t.id);
            }}catch(...){}
        }
        connect(filter,&QLineEdit::textChanged,&dialog,[list](const QString &s){for(int i=0;i<list->count();++i)list->item(i)->setHidden(!list->item(i)->text().contains(s,Qt::CaseInsensitive));});
        auto *form=new QFormLayout;auto *address=new QLineEdit(&dialog);address->setPlaceholderText(tr("Или введите URL / относительный путь"));auto *label=new QLineEdit(&dialog);label->setPlaceholderText(tr("Необязательно — использовать выделение"));form->addRow(tr("Адрес"),address);form->addRow(tr("Текст ссылки"),label);layout->addLayout(form);
        connect(list,&QListWidget::currentRowChanged,&dialog,[&](int i){if(i>=0){const auto &c=choices[i];address->setText(BookStructure::relativeUrl(active_,c.path,c.target.id));}});
        connect(address,&QLineEdit::textEdited,&dialog,[list]{list->clearSelection();list->setCurrentRow(-1);});
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);layout->addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted)return;
        auto href=address->text().trimmed();const int row=list->currentRow();QVariantMap ensure;
        try{
            if(row>=0){const auto c=choices[row];QString id=c.target.id;
                if(!c.target.tag.isEmpty()&&id.isEmpty()){
                    id="bf-link-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
                    if(c.path==active_)ensure={{"path",c.target.path},{"tag",c.target.tag},{"id",id}};
                    else{const auto bytes=BookStructure::ensureAnchor(resourceBytes(c.path),c.target,id);EpubArchive::validateXhtml(bytes);drafts_[c.path]=bytes;handler_->setDraft(c.path,bytes);unsaved_=true;}
                }
                href=BookStructure::relativeUrl(active_,c.path,id);
            }
            const QUrl url(href,QUrl::StrictMode);if(href.isEmpty()||!url.isValid()||!(url.isRelative()||url.scheme()=="https"||url.scheme()=="http"||url.scheme()=="mailto"))throw std::runtime_error("Недопустимый адрес ссылки");
            const QVariantMap link{{"href",href},{"text",label->text()}};
            if(ensure.isEmpty())command("insertLink",link);
            else{const auto a=QJsonDocument(QJsonArray::fromVariantList({ensure,link})).toJson(QJsonDocument::Compact);
                page_->runJavaScript("((a)=>{const r=BookForge.command('ensureTarget',a[0]);return r.ok?BookForge.command('insertLink',a[1]):r;})("+QString::fromUtf8(a)+")",world,[g=QPointer<MainWindow>(this)](const QVariant &v){if(g&&!v.toMap().value("ok").toBool())g->showError(v.toMap().value("error").toString());});
            }
        }catch(const std::exception &e){showError(QString::fromUtf8(e.what()));}
    });
}

void MainWindow::refreshNavigationDrafts(){
    if(!autoNavigation_||!session_||(!autoNavigation_->isChecked()&&navigationSignature_!="disable"))return;
    try{
        const auto changes=BookStructure::navigation(book_,[this](const QString &p){return resourceBytes(p);},autoNavigation_->isChecked());
        for(auto it=changes.cbegin();it!=changes.cend();++it){EpubArchive::validateXhtml(it.value());}
        for(auto it=changes.cbegin();it!=changes.cend();++it){drafts_[it.key()]=it.value();handler_->setDraft(it.key(),it.value());unsaved_=true;}
        if(ready_&&changes.contains(active_)){
            const auto a=QJsonDocument(QJsonArray{QString::fromUtf8(changes.value(active_))}).toJson(QJsonDocument::Compact);
            page_->runJavaScript("BookForge.installNavigation(..."+QString::fromUtf8(a)+")",world);
        }
    }catch(const std::exception &e){statusBar()->showMessage(tr("Навигация: %1").arg(QString::fromUtf8(e.what())),7000);}
    if(!autoNavigation_->isChecked())navigationSignature_.clear();
}
void MainWindow::refreshNavigationLive(){
    if(!session_||!ready_||busy_||sourceEditing_||QApplication::mouseButtons()!=Qt::NoButton){if(navigationTimer_&&session_&&autoNavigation_->isChecked())navigationTimer_->start();return;}
    const auto token=generation_;page_->runJavaScript("BookForge.capture()",world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!g||token!=g->generation_||g->busy_||g->sourceEditing_)return;
        const auto m=v.toMap();if(!m.value("ok").toBool())return;
        if(m.value("changed").toBool()){const auto bytes=m.value("xml").toString().toUtf8();try{EpubArchive::validateXhtml(bytes);}catch(...){return;}g->drafts_[g->active_]=bytes;g->handler_->setDraft(g->active_,bytes);g->unsaved_=true;}
        g->refreshNavigationDrafts();
    });
}

void MainWindow::pollState() {
    if (!ready_ || busy_ || sourceEditing_ || pollPending_) return;
    pollPending_ = true;
    const auto token = generation_;
    page_->runJavaScript("globalThis.BookForge.state()", world,
        [guard = QPointer<MainWindow>(this), token](const QVariant &value) {
            if (!guard || token != guard->generation_) return;
            auto *self = guard.data();
            self->pollPending_ = false;
            if (!self->ready_ || self->busy_ || self->sourceEditing_) return;
            const auto state = value.toMap();
            if (state.isEmpty()) return;
            self->currentDirty_ = state.value("dirty").toBool();
            self->setWindowModified(self->unsaved_ || self->currentDirty_);
            self->actions_.value("undo")->setEnabled(state.value("undo").toBool());
            self->actions_.value("redo")->setEnabled(state.value("redo").toBool());
            self->updateImageBar(state.value("image").toMap());
            if(!state.value("pointerSelecting").toBool())self->updateTextStyles(state.value("styleInfo").toMap());
            if(self->family_&&!self->family_->hasFocus()&&!self->family_->lineEdit()->hasFocus()&&!self->family_->view()->isVisible()){
                QString name=state.value("fontFamily").toString().section(',',0,0).trimmed();name.remove('"');name.remove('\'');
                if(!name.isEmpty()){QSignalBlocker b(self->family_);self->family_->setCurrentText(name);}
            }
            if(self->fontSize_&&!self->fontSize_->hasFocus()&&!self->fontSize_->lineEdit()->hasFocus()&&!self->fontSize_->view()->isVisible()){
                const auto size=state.value("fontSize").toString();if(!size.isEmpty()){QSignalBlocker b(self->fontSize_);self->fontSize_->setCurrentText(size);}
            }
            const auto formats = state.value("formats").toMap();
            for (auto it = formats.cbegin(); it != formats.cend(); ++it)
                if (auto *a = self->actions_.value(it.key())) a->setChecked(it.value().toBool());
            const int block = self->blocks_->findData(state.value("block").toString().toLower());
            if (block >= 0) { QSignalBlocker blocker(self->blocks_); self->blocks_->setCurrentIndex(block); }
            for (auto *a : self->tableActions_) a->setEnabled(state.value("table").toBool());
            if(auto *a=self->actions_.value("removeHorizontalRule"))a->setEnabled(state.value("rule").toBool());
            const int cells=state.value("selectedCells").toInt();
            self->status_->setText(cells>0 ? self->tr("Выделено ячеек: %1 • %2").arg(cells).arg(self->active_) :
                self->tr("Визуальный режим • %1").arg(self->active_));
            const int revision=state.value("revision").toInt();
            const auto signature=state.value("navigationSignature").toString();
            if(self->autoNavigation_&&self->autoNavigation_->isChecked()&&signature!=self->navigationSignature_){self->navigationSignature_=signature;self->navigationTimer_->start();}

            self->visualSourceTarget_=state.value("sourceTarget").toMap();
            self->syncSource(revision,state.value("dirty").toBool());
            if(!state.value("pointerSelecting").toBool())self->highlightSourceTarget();
            if(self->outlineDock_ && self->outlineDock_->isVisible() && revision!=self->outlineRevision_) {
                self->outlineRevision_=revision; self->refreshOutline();
            }
            // Clear the link only after accepting the poll, not while an asynchronous save is running.
            const QVariant copied=state.value("copy");
            if(copied.isValid()&&!copied.isNull()) {
                QApplication::clipboard()->setText(copied.toString());
                self->page_->runJavaScript("BookForge.takeCopy()",world);
                self->statusBar()->showMessage(self->tr("Выделенные ячейки скопированы"),3000);
            }
            const QString link=state.value("link").toString();
            if(!link.isEmpty()) {
                self->page_->runJavaScript("BookForge.takeLink()",world);
                self->followLink(link);
            }
        });
}
void MainWindow::showError(const QString &message) {
    QMessageBox::critical(this, tr("BookForge EPUB"), message);
}

void MainWindow::addIconAction(const QString &id,QAction *action) {
    iconActions_.insert(id,action);
    action->setIcon(toolbarIcon(id,palette().color(QPalette::WindowText)));
    if(action->toolTip().isEmpty())action->setToolTip(action->text());
}

void MainWindow::buildSourceDock() {
    sourceDock_=new QDockWidget(tr("Код текущего файла"),this);
    sourceDock_->setObjectName("sourceDock");
    auto *panel=new QWidget(sourceDock_);
    auto *layout=new QVBoxLayout(panel);layout->setContentsMargins(6,6,6,6);
    auto *controls=new QHBoxLayout;
    editSource_=new QPushButton(tr("Редактировать код"),panel);editSource_->setObjectName("editSource");
    applySource_=new QPushButton(tr("Применить"),panel);applySource_->setObjectName("applySource");
    cancelSource_=new QPushButton(tr("Отменить неприменённый код"),panel);cancelSource_->setObjectName("cancelSource");
    editSource_->hide();applySource_->hide();controls->addWidget(cancelSource_);cancelSource_->hide();
    controls->addStretch();
    layout->addLayout(controls);
    formatSource_=new QPushButton(tr("Форматировать XHTML"),panel);formatSource_->setObjectName("formatSource");
    fullSource_=new QPushButton(tr("Код на весь экран"),panel);
    connect(formatSource_,&QPushButton::clicked,this,&MainWindow::formatSource);
    connect(fullSource_,&QPushButton::clicked,this,[this]{
        if(sourceDock_->isFloating()&&sourceDock_->isMaximized()){sourceDock_->showNormal();sourceDock_->setFloating(false);fullSource_->setText(tr("Код на весь экран"));}
        else{sourceDock_->setFloating(true);sourceDock_->showMaximized();fullSource_->setText(tr("Вернуть разделённый вид"));}
    });
    auto *sourceViewControls=new QHBoxLayout;sourceViewControls->addWidget(formatSource_);sourceViewControls->addWidget(fullSource_);sourceViewControls->addStretch();layout->addLayout(sourceViewControls);
    sourceStatus_=new QLabel(tr("Выберите текстовый ресурс."),panel);sourceStatus_->setWordWrap(true);
    sourceStatus_->setTextFormat(Qt::PlainText);
    layout->addWidget(sourceStatus_);
    source_=new QPlainTextEdit(panel);source_->setObjectName("sourceEditor");
    source_->setReadOnly(true);
    syncPositions_=new QCheckBox(tr("Связать выделение с визуальным редактором"),panel);syncPositions_->setChecked(QSettings().value("editor/syncPositions",true).toBool());layout->addWidget(syncPositions_);
    connect(syncPositions_,&QCheckBox::toggled,this,[this](bool on){QSettings().setValue("editor/syncPositions",on);lastSourceTarget_.clear();if(on)highlightSourceTarget();});
    sourceSelectionTimer_=new QTimer(this);sourceSelectionTimer_->setSingleShot(true);sourceSelectionTimer_->setInterval(140);
    connect(sourceSelectionTimer_,&QTimer::timeout,this,&MainWindow::syncVisualFromSource);
    connect(source_,&QPlainTextEdit::cursorPositionChanged,this,[this]{sourceSelectionTimer_->start();});
    connect(source_,&QPlainTextEdit::selectionChanged,this,[this]{sourceSelectionTimer_->start();});
    sourceTimer_=new QTimer(this);sourceTimer_->setSingleShot(true);sourceTimer_->setInterval(750);
    connect(sourceTimer_,&QTimer::timeout,this,[this]{endSourceEdit(true,true);});
    connect(source_,&QPlainTextEdit::textChanged,this,[this]{
        // QSyntaxHighlighter can trigger document notifications without editing
        // a single character. Never enter pending-source mode for such changes.
        const auto text=source_->toPlainText();
        if(text==sourceObservedText_)return;
        sourceObservedText_=text;
        if(busy_||!sourceWritable_)return;
        sourceEditing_=true;source_->document()->setModified(true);sourceDock_->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
        sourceStatus_->setText(tr("Проверка и обновление XHTML…"));sourceTimer_->start();refreshUi();
    });
    connect(qApp,&QApplication::focusChanged,this,[this](QWidget *,QWidget *now){
        if(now!=source_||!ready_||busy_||sourceEditing_||sourcePending_)return;
        // Obtain the latest visual snapshot before accepting keystrokes in code.
        sourcePending_=true;source_->setReadOnly(true);const auto token=generation_;
        page_->runJavaScript("BookForge.capture()",world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
            if(!g||token!=g->generation_)return;g->sourcePending_=false;
            const auto m=v.toMap();if(m.value("ok").toBool()&&m.value("changed").toBool())g->setSourceText(m.value("xml").toString());
            g->refreshUi();
        });
    });
    auto *wrapCode=new QCheckBox(tr("Перенос строк"),panel);wrapCode->setChecked(QSettings().value("editor/codeWrap",false).toBool());layout->addWidget(wrapCode);
    source_->setLineWrapMode(wrapCode->isChecked()?QPlainTextEdit::WidgetWidth:QPlainTextEdit::NoWrap);
    connect(wrapCode,&QCheckBox::toggled,this,[this](bool on){QSettings().setValue("editor/codeWrap",on);source_->setLineWrapMode(on?QPlainTextEdit::WidgetWidth:QPlainTextEdit::NoWrap);});
    auto font=QFontDatabase::systemFont(QFontDatabase::FixedFont);font.setPointSize(10);
    source_->setFont(font);source_->setTabStopDistance(32);
    source_->setPlaceholderText(tr("XHTML, CSS и XML текущего ресурса"));
    layout->addWidget(source_,1);
    highlighter_=new SourceHighlighter(source_->document());
    sourceDock_->setWidget(panel);sourceDock_->setMinimumWidth(300);
    addDockWidget(Qt::RightDockWidgetArea,sourceDock_);
    sourceDock_->hide();
    connect(editSource_,&QPushButton::clicked,this,&MainWindow::beginSourceEdit);
    connect(applySource_,&QPushButton::clicked,this,[this]{endSourceEdit(true);});
    connect(cancelSource_,&QPushButton::clicked,this,[this]{endSourceEdit(false);});
    connect(source_->document(),&QTextDocument::modificationChanged,this,[this](bool modified){
        if(sourceEditing_)setWindowModified(unsaved_||currentDirty_||modified);
    });
    connect(sourceDock_,&QDockWidget::visibilityChanged,this,[this](bool visible){
        if(visible && !sourceEditing_) {sourceRevision_=-1;pollState();}
    });
    outlineDock_=new QDockWidget(tr("Заголовки"),this);
    outlineDock_->setObjectName("outlineDock");
    auto *outlinePanel=new QWidget(outlineDock_);auto *outlineLayout=new QVBoxLayout(outlinePanel);outlineLayout->setContentsMargins(4,4,4,4);
    outlineScope_=new QComboBox(outlinePanel);outlineScope_->setObjectName("outlineScope");outlineScope_->addItems({tr("Вся книга"),tr("Текущий файл")});outlineScope_->setCurrentIndex(QSettings().value("outline/scope",0).toInt());
    outline_=new QTreeWidget(outlinePanel);outline_->setHeaderHidden(true);outlineLayout->addWidget(outlineScope_);outlineLayout->addWidget(outline_,1);outlineDock_->setWidget(outlinePanel);
    addDockWidget(Qt::LeftDockWidgetArea,outlineDock_);outlineDock_->hide();
    connect(outlineScope_,&QComboBox::currentIndexChanged,this,[this](int index){QSettings().setValue("outline/scope",index);refreshOutline();});
    connect(outline_,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item,int){
        if(busy_||sourceEditing_)return;
        const auto entry=item->data(0,Qt::UserRole+1).toString();if(entry.isEmpty())return;
        const int idx=item->data(0,Qt::UserRole).toInt();
        if(entry==active_&&ready_){page_->runJavaScript(QString("BookForge.jumpHeading(%1)").arg(idx),world);view_->setFocus();}
        else{pendingHeading_=idx;navigateTo(entry,{});}
    });
}

void MainWindow::setSourceText(const QString &text) {
    if(source_->toPlainText()==text){sourceObservedText_=sourceCommittedText_=source_->toPlainText();return;}
    const auto old=source_->verticalScrollBar()->value();
    const auto previous=source_->textCursor();
    QSignalBlocker b(source_);
    source_->setPlainText(text);
    sourceObservedText_=sourceCommittedText_=source_->toPlainText();
    QTextCursor cursor(source_->document());cursor.setPosition(qMin(previous.anchor(),int(text.size())));cursor.setPosition(qMin(previous.position(),int(text.size())),QTextCursor::KeepAnchor);source_->setTextCursor(cursor);
    sourceLocations_.clear();sourceMapText_.clear();lastSourceTarget_.clear();
    source_->document()->setModified(false);
    source_->verticalScrollBar()->setValue(old);
}

void MainWindow::updateSourceFromDisk() {
    if(sourcePath_.isEmpty()) {
        setSourceText({});
        sourceStatus_->setText(tr("Выберите текстовый ресурс."));
        return;
    }
    const bool text=sourceType_.startsWith("text/")||sourceType_.contains("xml")||sourceType_=="application/javascript"||sourceType_=="application/json";
    if(!text){setSourceText({});sourceStatus_->setText(tr("Двоичный ресурс: %1").arg(sourcePath_));return;}
    try {
        const auto bytes=drafts_.contains(sourcePath_)?drafts_.value(sourcePath_):EpubArchive::read(snapshot_,sourcePath_);
        if(bytes.size()>16*1024*1024)throw std::runtime_error("Text resource exceeds 16 MiB");
        const auto encoding=QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
        QStringDecoder decoder(encoding);const QString decoded=decoder.decode(bytes);
        if(decoder.hasError()||decoded.contains(QChar(0)))throw std::runtime_error("Unsupported text encoding");
        setSourceText(decoded);
        sourceStatus_->setText(sourceWritable_?
            tr("%1 • изменения применяются автоматически.").arg(sourcePath_):
            tr("%1 • только чтение").arg(sourcePath_));
    } catch(const std::exception &e) {
        setSourceText({});
        sourceWritable_=false;
        sourceStatus_->setText(tr("Код недоступен: %1").arg(QString::fromUtf8(e.what())));
    }
}

void MainWindow::syncSource(int revision,bool dirty) {
    if(!sourceDock_->isVisible()||sourceEditing_||sourcePending_||sourceRevision_==revision)return;
    sourceRevision_=revision;
    if(!dirty) {updateSourceFromDisk();highlightSourceTarget();return;}
    sourcePending_=true;source_->setReadOnly(true);
    const auto token=generation_;
    page_->runJavaScript("BookForge.capture()",world,[guard=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!guard||token!=guard->generation_)return;
        auto *self=guard.data();self->sourcePending_=false;self->source_->setReadOnly(!self->sourceWritable_||self->busy_);
        if(self->busy_||self->sourceEditing_||!self->sourceDock_->isVisible()) {self->sourceRevision_=-1;return;}
        const auto result=v.toMap();
        if(!result.value("ok").toBool()){self->sourceRevision_=-1;return;}
        if(result.value("changed").toBool()) {
            self->setSourceText(result.value("xml").toString());
            self->sourceStatus_->setText(self->tr("%1 • текущие визуальные изменения").arg(self->sourcePath_));
        } else self->updateSourceFromDisk();
        self->highlightSourceTarget();
    });
}

void MainWindow::beginSourceEdit() {
    if(busy_||sourceEditing_||!sourceWritable_)return;
    if(stylesPanel_&&!stylesPanel_->confirmDiscard())return;
    capture([this](bool ok){
        if(!ok)return;
        updateSourceFromDisk();
        if(!sourceWritable_)return;
        sourceEditing_=true;
        source_->document()->setModified(false);
        sourceDock_->setFeatures(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
        sourceStatus_->setText(tr("Редактирование кода • визуальный режим приостановлен. Применение проверит XHTML и обновит страницу."));
        refreshUi();
        source_->setFocus();
    });
}

void MainWindow::endSourceEdit(bool apply,bool automatic) {
    if(!sourceEditing_||busy_)return;
    sourceTimer_->stop();
    const bool changed=source_->toPlainText()!=sourceCommittedText_;
    if(!apply && changed && QMessageBox::question(this,tr("Отмена"),
        tr("Отменить неприменённые изменения кода?"))!=QMessageBox::Yes)return;
    if(apply && changed) {
        try {
            if(sourceType_=="application/xhtml+xml"&&syncPositions_->isChecked()){pendingSourceElement_=sourceElementAtCursor();pendingSourceElement_["select"]=source_->textCursor().hasSelection();}
            QString text=source_->toPlainText();
            // The edited source is persisted in UTF-8, with a matching declaration.
            if(sourceType_=="application/xhtml+xml") {
                static const QRegularExpression xmlDecl(R"(^\s*<\?xml\s+[^?]*\?>)", QRegularExpression::CaseInsensitiveOption);
                const auto m=xmlDecl.match(text);
                if(m.hasMatch()) {
                    QString decl=m.captured();
                    decl.replace(QRegularExpression(R"(encoding\s*=\s*(['"])[^'"]+\1)",QRegularExpression::CaseInsensitiveOption),"encoding=\"UTF-8\"");
                    text.replace(m.capturedStart(),m.capturedLength(),decl);
                }
            } else {
                text.replace(QRegularExpression(R"(^\s*@charset\s+['"][^'"]+['"]\s*;)",QRegularExpression::CaseInsensitiveOption),"@charset \"UTF-8\";");
            }
            const QByteArray bytes=text.toUtf8();
            if(bytes.size()>16*1024*1024||text.contains(QChar(0)))throw std::runtime_error("Text resource exceeds 16 MiB or contains NUL");
            if(sourceType_=="application/xhtml+xml")EpubArchive::validateXhtml(bytes);
            drafts_.insert(sourcePath_,bytes);handler_->setDraft(sourcePath_,bytes);
            unsaved_=true;
        } catch(const std::exception &e){pendingSourceElement_.clear();sourceStatus_->setText(tr("Код пока не применён: %1").arg(QString::fromUtf8(e.what())));if(!automatic)showError(sourceStatus_->text());return;}
    }
    sourceEditing_=false;
    if(apply&&changed&&autoNavigation_&&autoNavigation_->isChecked()){const bool wasReady=ready_;ready_=false;refreshNavigationDrafts();ready_=wasReady;}
    sourceDock_->setFeatures(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
    source_->document()->setModified(false);
    if(apply&&changed){
        sourceRestorePos_=source_->textCursor().position();sourceRestoreAnchor_=source_->textCursor().anchor();sourceRestoreScroll_=source_->verticalScrollBar()->value();sourceRestoreFocus_=source_->hasFocus();
        resetSearch();refreshStyles();loadResource(currentItem_);
        if(!loading_&&sourceRestoreFocus_){sourceRestoreFocus_=false;source_->setFocus();}
    }
    else {updateSourceFromDisk();sourceRevision_=-1;setBusy(false);if(ready_){view_->setFocus();pollState();}}
}

void MainWindow::showSettings() {
    QDialog dialog(this);dialog.setWindowTitle(tr("Настройки BookForge EPUB"));
    auto *form=new QFormLayout(&dialog);
    auto *theme=new QComboBox(&dialog);
    theme->addItem(tr("Системная"),"system");theme->addItem(tr("Светлая"),"light");theme->addItem(tr("Тёмная"),"dark");
    theme->setCurrentIndex(qMax(0,theme->findData(theme_)));
    auto *autoUpdate=new QCheckBox(tr("Автоматически проверять обновления GitHub (раз в сутки)"),&dialog);autoUpdate->setChecked(QSettings().value("updates/automatic",true).toBool());
    auto *darkPage=new QCheckBox(tr("Тёмная подложка в редакторе (не сохраняется в EPUB)"),&dialog);darkPage->setChecked(darkPage_);
    auto *zoom=new QSpinBox(&dialog);zoom->setRange(50,300);zoom->setSuffix("%");zoom->setValue(qRound(view_->zoomFactor()*100));
    form->addRow(tr("Тема интерфейса"),theme);form->addRow(darkPage);form->addRow(tr("Масштаб книги"),zoom);form->addRow(autoUpdate);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return;
    theme_=theme->currentData().toString();darkPage_=darkPage->isChecked();
    QSettings settings;settings.setValue("appearance/theme",theme_);settings.setValue("appearance/darkPage",darkPage_);
    settings.setValue("appearance/zoom",zoom->value());settings.setValue("updates/automatic",autoUpdate->isChecked());
    view_->setZoomFactor(zoom->value()/100.0);
    applyTheme();
}

void MainWindow::applyTheme() {
    darkTheme_=theme_=="dark"||(theme_=="system"&&systemPalette_.color(QPalette::Window).lightness()<128);
    QApplication::setStyle("Fusion");
    QPalette palette=systemPalette_;
    if(theme_=="light")palette=QApplication::style()->standardPalette();
    if(darkTheme_) {
        palette.setColor(QPalette::Window,QColor("#242933"));
        palette.setColor(QPalette::WindowText,QColor("#edf1f6"));
        palette.setColor(QPalette::Base,QColor("#1b1f27"));
        palette.setColor(QPalette::AlternateBase,QColor("#2d3440"));
        palette.setColor(QPalette::Text,QColor("#edf1f6"));
        palette.setColor(QPalette::PlaceholderText,QColor("#a5afbf"));
        palette.setColor(QPalette::Button,QColor("#313946"));
        palette.setColor(QPalette::ButtonText,QColor("#edf1f6"));
        palette.setColor(QPalette::Mid,QColor("#4d586b"));
        palette.setColor(QPalette::Dark,QColor("#161a21"));
        palette.setColor(QPalette::Highlight,QColor("#3977c6"));
        palette.setColor(QPalette::HighlightedText,Qt::white);
        palette.setColor(QPalette::ToolTipBase,QColor("#303846"));
        palette.setColor(QPalette::ToolTipText,QColor("#edf1f6"));
        palette.setColor(QPalette::Disabled,QPalette::Text,QColor("#8992a2"));
        palette.setColor(QPalette::Disabled,QPalette::ButtonText,QColor("#8992a2"));
    }
    QApplication::setPalette(palette);
    setStyleSheet("QFrame#toolGroup { border: 1px solid palette(mid); border-radius: 6px; }"
                  "QToolButton { border-radius: 4px; }"
                  "QToolButton:hover { background: palette(midlight); }"
                  "QToolButton:checked { background: palette(highlight); color: palette(highlighted-text); }"
                  "QToolButton:disabled { background: transparent; }");
    for(auto it=iconActions_.cbegin();it!=iconActions_.cend();++it)
        it.value()->setIcon(toolbarIcon(it.key(),palette.color(QPalette::WindowText)));
    highlighter_->setDark(darkTheme_);
    view_->setZoomFactor(qBound(0.5,QSettings().value("appearance/zoom",100).toInt()/100.0,3.0));
    updateDarkPreview();
}

void MainWindow::updateDarkPreview() {
    page_->setBackgroundColor(darkPage_?QColor("#20242c"):Qt::white);
    if(ready_)page_->runJavaScript(darkPage_?"BookForge.setDark(true)":"BookForge.setDark(false)",world);
}

QTreeWidgetItem *MainWindow::itemForEntry(const QString &entry) const {
    QTreeWidgetItemIterator it(tree_);
    while(*it) {
        const auto data=(*it)->data(0,ResourceRole);
        if(data.isValid()&&data.toInt()>=0&&data.toInt()<book_.resources.size()) {
            const auto &r=book_.resources.at(data.toInt());
            if(!entry.isEmpty()&&r.archivePath==entry)return *it;
        }
        ++it;
    }
    return nullptr;
}

void MainWindow::followLink(const QString &href) {
    const QUrl url=BookSchemeHandler::urlFor(active_).resolved(QUrl(href,QUrl::StrictMode));
    if(!url.isValid()||url.scheme()!="bookforge"||url.host()!="book") {
        statusBar()->showMessage(tr("Внешние ссылки не открываются из редактора: %1").arg(href),6000);
        return;
    }
    const QString entry=url.path(QUrl::FullyDecoded).mid(1);
    auto *target=itemForEntry(entry);
    if(!target||!book_.resources.at(target->data(0,ResourceRole).toInt()).editable()){statusBar()->showMessage(tr("Раздел по ссылке не найден: %1").arg(entry),6000);return;}
    navigation_.append({active_,QString()});
    navigateTo(entry,url.fragment(QUrl::FullyDecoded));
}

void MainWindow::navigateTo(const QString &entry,const QString &fragment) {
    if(busy_||sourceEditing_)return;
    auto *target=itemForEntry(entry);
    if(!target)return;
    pendingFragment_=fragment;
    if(entry==active_) {jumpToFragment();refreshUi();pollState();return;}
    capture([this,target](bool ok){
        if(!ok){pendingFragment_.clear();return;}
        QSignalBlocker block(tree_);tree_->setCurrentItem(target);
        tree_->scrollToItem(target);
        loadResource(target);
    });
}

void MainWindow::jumpToFragment() {
    if(!ready_)return;
    // No action for ordinary chapter open; same-file empty links scroll to top.
    const auto fragment=std::exchange(pendingFragment_,QString());
    const auto args=QJsonDocument(QJsonArray{fragment}).toJson(QJsonDocument::Compact);
    const auto token=generation_;
    page_->runJavaScript("BookForge.jumpTo(..."+QString::fromUtf8(args)+")",world,
        [guard=QPointer<MainWindow>(this),token,fragment](const QVariant &v){
            if(guard&&token==guard->generation_&&!v.toBool()&&!fragment.isEmpty())
                guard->statusBar()->showMessage(guard->tr("Якорь не найден: %1").arg(fragment),5000);
        });
}

void MainWindow::showOutline() {
    outlineDock_->setVisible(!outlineDock_->isVisible());
    if(outlineDock_->isVisible())refreshOutline();
}

void MainWindow::refreshOutline() {
    if(!outlineDock_->isVisible()||!session_)return;
    const auto token=generation_;
    auto render=[guard=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!guard||token!=guard->generation_)return;
        auto *self=guard.data();auto *tree=self->outline_;tree->clear();
        QList<QPair<int,QString>> live;for(const auto &item:v.toList()){const auto m=item.toMap();live.append({m.value("level").toInt(),m.value("text").toString()});}
        QList<QPair<int,QTreeWidgetItem*>> stack;
        auto append=[&](QTreeWidgetItem *parent,const QString &entry,const QList<QPair<int,QString>> &headings){
            for(int i=0;i<headings.size();++i){const auto &h=headings[i];while(!stack.isEmpty()&&stack.last().first>=h.first)stack.removeLast();
                QString label=QString("H%1  %2").arg(h.first).arg(h.second.left(150));
                auto *node=stack.isEmpty()?(parent?new QTreeWidgetItem(parent,{label}):new QTreeWidgetItem(tree,{label})):new QTreeWidgetItem(stack.last().second,{label});
                node->setData(0,Qt::UserRole,i);node->setData(0,Qt::UserRole+1,entry);stack.append({h.first,node});
            }
        };
        if(self->outlineScope_->currentIndex()==1)append(nullptr,self->active_,live);
        else{
            for(const auto &id:self->book_.readingOrder)for(const auto &r:self->book_.resources)if(r.id==id&&r.editable()){
                QList<QPair<int,QString>> heads;
                if(r.archivePath==self->active_)heads=live;
                else try{
                    const auto draft=self->drafts_.value(r.archivePath);
                    if(!self->outlineCache_.contains(r.archivePath)||self->outlineCacheDraft_.value(r.archivePath)!=draft){
                        self->outlineCache_[r.archivePath]=BookStructure::headings(self->resourceBytes(r.archivePath));self->outlineCacheDraft_[r.archivePath]=draft;
                    }
                    heads=self->outlineCache_.value(r.archivePath);
                }catch(...){continue;}
                if(!heads.isEmpty())append(nullptr,r.archivePath,heads);
                break;
            }
        }tree->expandAll();
    };
    if(ready_)page_->runJavaScript("BookForge.outline()",world,render);else render(QVariant());
}
