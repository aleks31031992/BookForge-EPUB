#include "main_window.h"
#include "style_panel.h"
#include "../editor/book_page.h"

#include <QAction>
#include <QTimer>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFileInfo>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolBar>
#include <QTabBar>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QVersionNumber>
#include <QStandardPaths>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <QMap>
#include <QSet>
#include <stdexcept>
#include <algorithm>

namespace {
constexpr auto world=QWebEngineScript::ApplicationWorld;
const QString repository="https://github.com/aleks31031992/BookForge-EPUB";
const QString releasePage=repository+"/releases/latest";
const QStringList metadataNames{"title","creator","language","publisher","subject","description","date","rights","contributor","identifier","type","format","source","relation","coverage"};
QString metadataLabel(const QString &key){
    static const QHash<QString,QString> labels{{"title","Название"},{"creator","Автор"},{"language","Язык"},{"publisher","Издательство"},{"subject","Тематика"},{"description","Описание"},{"date","Дата"},{"rights","Права"},{"contributor","Участник"},{"identifier","Идентификатор"},{"type","Тип"},{"format","Формат"},{"source","Источник"},{"relation","Связь"},{"coverage","Охват"}};
    return labels.value(key,key);
}
QString metadataValue(const QByteArray &data,const QString &name){
    for(const auto &f:BookTools::metadata(data))if(f.name==name)return f.value;
    return {};
}
QString sourceText(QString s){s.replace("\r\n","\n");s.replace('\r','\n');return s;}
bool sameMatch(const BookTools::Match &a,const BookTools::Match &b){return a.segment==b.segment&&a.offset==b.offset&&a.length==b.length&&a.matched==b.matched;}
}
void MainWindow::buildWorkspaceTools(QMenu *file,QMenu *edit,QMenu *view,QToolBar *top){
    recentMenu_=new QMenu(tr("Открыть недавние"),file);recentMenu_->setObjectName("recentBooks");file->insertMenu(save_,recentMenu_);
    connect(recentMenu_,&QMenu::aboutToShow,this,&MainWindow::refreshRecent);refreshRecent();
    auto *bookMenu=menuBar()->addMenu(tr("Книга"));
    bookMenu->addAction(tr("Переименовать выделенные ресурсы…"),this,&MainWindow::renameSelectedResources);
    bookMenu->addAction(tr("Удалить выделенные ресурсы…"),this,&MainWindow::deleteSelectedResources);
    bookMenu->addAction(tr("Отправить на Kindle…"),this,&MainWindow::sendToKindle);
    edit->addAction(tr("Проверить орфографию…"),QKeySequence("F6"),this,&MainWindow::spellCheck);
    metadataAction_=bookMenu->addAction(tr("Метаданные книги…"),QKeySequence("Ctrl+Shift+M"),this,&MainWindow::editMetadata);
    validatorAction_=bookMenu->addAction(tr("Проверить EPUB…"),QKeySequence("F7"),this,&MainWindow::validateBook);validatorAction_->setObjectName("validatorAction");top->insertAction(settingsAction_,validatorAction_);addIconAction("validate",validatorAction_);
    metadataAction_->setObjectName("metadataAction");top->insertAction(settingsAction_,metadataAction_);addIconAction("metadata",metadataAction_);
    stylesDock_=new QDockWidget(tr("Стили CSS"),this);stylesDock_->setObjectName("stylesDock");
    stylesPanel_=new StylePanel([this](const QString &path,const QString &before,const QString &after){applyStyle(path,before,after);},[this](const QString &path,const QString &selector,const QList<BookTools::CssProperty> &props,bool remove){
        const auto entry=active_.isEmpty()?sourcePath_:active_;
        performStructure([entry,path,selector,props,remove](const QString &p){return BookStructure::globalRule(p,entry,path,selector,props,remove);},
            [this,selector](const BookStructure::Edit &e){stylesPanel_->selectFile(e.resource);stylesPanel_->selectRule(selector);},true);
    },stylesDock_);
    stylesDock_->setWidget(stylesPanel_);stylesDock_->setMinimumWidth(370);addDockWidget(Qt::RightDockWidgetArea,stylesDock_);stylesDock_->setFloating(true);stylesDock_->resize(560,720);stylesDock_->hide();
    stylesAction_=stylesDock_->toggleViewAction();stylesAction_->setText(tr("Редактор стилей CSS"));stylesAction_->setShortcut(QKeySequence("F5"));stylesAction_->setObjectName("stylesAction");
    bookMenu->addAction(stylesAction_);view->addAction(stylesAction_);top->insertAction(settingsAction_,stylesAction_);addIconAction("styles",stylesAction_);

    globalStylesAction_=bookMenu->addAction(tr("Общие стили всей книги…"),this,&MainWindow::globalStyleEditor);
    top->insertAction(settingsAction_,globalStylesAction_);addIconAction("globalStyles",globalStylesAction_);
    auto *split=bookMenu->addAction(tr("Разделить XHTML в позиции курсора…"),QKeySequence("Ctrl+Shift+D"),this,&MainWindow::splitChapter);actions_["splitChapter"]=split;addIconAction("splitChapter",split);formatBar_->addAction(split);
    actions_["mergePrevious"]=bookMenu->addAction(tr("Объединить с предыдущим XHTML…"),this,[this]{mergeChapter(true);});
    actions_["mergeNext"]=bookMenu->addAction(tr("Объединить со следующим XHTML…"),this,[this]{mergeChapter(false);});
    formatBar_->addAction(actions_["mergePrevious"]);formatBar_->addAction(actions_["mergeNext"]);
    auto *closeTabAction=view->addAction(tr("Закрыть текущую вкладку"),QKeySequence("Ctrl+W"),this,[this]{if(fileTabs_)closeTab(fileTabs_->currentIndex());});
    closeTabAction->setShortcutContext(Qt::WindowShortcut);
    view->addAction(tr("Следующая вкладка"),QKeySequence("Ctrl+Tab"),this,[this]{if(!busy_&&!sourceEditing_&&fileTabs_&&fileTabs_->count()>1)fileTabs_->setCurrentIndex((fileTabs_->currentIndex()+1)%fileTabs_->count());});
    view->addAction(tr("Предыдущая вкладка"),QKeySequence("Ctrl+Shift+Tab"),this,[this]{if(!busy_&&!sourceEditing_&&fileTabs_&&fileTabs_->count()>1)fileTabs_->setCurrentIndex((fileTabs_->currentIndex()+fileTabs_->count()-1)%fileTabs_->count());});
    autoNavigation_=bookMenu->addAction(tr("Автоматические навигационные блоки под заголовками"));autoNavigation_->setCheckable(true);
    navigationTimer_=new QTimer(this);navigationTimer_->setSingleShot(true);navigationTimer_->setInterval(1200);
    connect(navigationTimer_,&QTimer::timeout,this,&MainWindow::refreshNavigationLive);
    connect(autoNavigation_,&QAction::toggled,this,[this](bool enabled){
        if(!session_||busy_||sourceEditing_)return;
        navigationSignature_=enabled?QString():QString("disable");
        capture([this](bool ok){if(ok){refreshNavigationDrafts();if(ready_)pollState();}});
    });
    auto *scripts=menuBar()->addMenu(tr("Скрипты"));auto *repair=scripts->addAction(tr("Соединить разрывы выделенных абзацев…"),this,[this]{
        if(!ready_||busy_||sourceEditing_)return;
        if(QMessageBox::question(this,tr("Исправление разрывов"),tr("Соединить соседние выделенные абзацы, если первый не оканчивается знаком конца предложения, а следующий начинается со строчной буквы? Проверьте результат; отмена Ctrl+Z."))==QMessageBox::Yes)command("repairParagraphs");
    });actions_["repairParagraphs"]=repair;
    auto *runLocal=scripts->addAction(tr("Выполнить локальный JavaScript…"),this,[this]{
        if(!ready_||busy_||sourceEditing_)return;
        auto path=QFileDialog::getOpenFileName(this,tr("Выберите доверенный скрипт"),{},tr("JavaScript (*.js)"));if(path.isEmpty())return;
        QFile f(path);if(f.size()>1024*1024||!f.open(QIODevice::ReadOnly)){showError(tr("Не удалось прочитать скрипт."));return;}
        if(QMessageBox::question(this,tr("Запуск скрипта"),tr("Скрипт получит доступ к XHTML текущей главы. Запускайте только доверенные скрипты. Продолжить?"))!=QMessageBox::Yes)return;
        const auto a=QJsonDocument(QJsonArray{QString::fromUtf8(f.readAll())}).toJson(QJsonDocument::Compact);
        page_->runJavaScript("BookForge.runScript(..."+QString::fromUtf8(a)+")",world,[g=QPointer<MainWindow>(this)](const QVariant &v){if(g){const auto m=v.toMap();if(!m.value("ok").toBool())g->showError(m.value("error").toString());g->pollState();}});
    });actions_["runLocalScript"]=runLocal;
    auto *picture=bookMenu->addAction(tr("Вставить изображение…"),this,&MainWindow::insertPicture);actions_["insertPicture"]=picture;addIconAction("image",picture);formatBar_->addAction(picture);
    textStyleBar_=new QToolBar(tr("Свойства текста"),this);textStyleBar_->setObjectName("textStyleBar");textStyleBar_->setMovable(false);addToolBarBreak();addToolBar(textStyleBar_);
    textStyleInfo_=new QLabel(textStyleBar_);textStyleBar_->addWidget(textStyleInfo_);
    auto *editCurrent=new QPushButton(tr("Редактировать текущий стиль…"),textStyleBar_);
    editCurrent->setObjectName("editCurrentStyle");editCurrent->setToolTip(tr("Открыть CSS-правило выбранного элемента (Ctrl+Shift+E)"));
    textStyleBar_->addWidget(editCurrent);connect(editCurrent,&QPushButton::clicked,this,[this]{editCurrentStyle();});
    auto *currentStyleAction=bookMenu->addAction(tr("Редактировать текущий стиль…"),QKeySequence("Ctrl+Shift+E"),this,[this]{editCurrentStyle();});
    actions_["editCurrentStyle"]=currentStyleAction;
    auto classBox=[this](const QString &label){textStyleBar_->addWidget(new QLabel(label,textStyleBar_));auto *box=new QComboBox(textStyleBar_);box->setEditable(true);box->setMinimumWidth(125);box->setMaximumWidth(220);textStyleBar_->addWidget(box);return box;};
    blockStyleClass_=classBox(tr("Абзац:"));inlineStyleClass_=classBox(tr("Текст:"));
    auto button=[this](const QString &label,const QString &cmd,QComboBox *box){auto *b=new QPushButton(label,textStyleBar_);textStyleBar_->addWidget(b);connect(b,&QPushButton::clicked,this,[this,cmd,box]{command(cmd,box->currentText());});};
    button(tr("Стиль абзаца"),"blockClass",blockStyleClass_);button(tr("Стиль текста"),"inlineClass",inlineStyleClass_);
    auto *clearBlock=new QPushButton(tr("Сброс абзаца"),textStyleBar_);textStyleBar_->addWidget(clearBlock);connect(clearBlock,&QPushButton::clicked,this,[this]{command("blockClass",QString());});
    auto *clearInline=new QPushButton(tr("Сброс текста"),textStyleBar_);textStyleBar_->addWidget(clearInline);connect(clearInline,&QPushButton::clicked,this,[this]{command("inlineClass",QString());});
    auto *local=new QPushButton(tr("Локальный CSS…"),textStyleBar_);textStyleBar_->addWidget(local);
    connect(local,&QPushButton::clicked,this,[this]{
        if(!ready_||busy_||sourceEditing_)return;
        page_->runJavaScript("BookForge.state().styleInfo",world,[g=QPointer<MainWindow>(this)](const QVariant &v){
            if(!g)return;const auto info=v.toMap();QDialog dlg(g.data());dlg.setWindowTitle(g->tr("Локальные свойства элемента"));auto *form=new QFormLayout(&dlg);
            auto *block=new QLineEdit(info.value("blockStyle").toString(),&dlg);auto *in=new QLineEdit(info.value("inlineStyle").toString(),&dlg);
            form->addRow(g->tr("CSS абзаца"),block);form->addRow(g->tr("CSS текста"),in);
            auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
            if(dlg.exec()!=QDialog::Accepted)return;
            const bool b=block->text()!=info.value("blockStyle").toString(),i=in->text()!=info.value("inlineStyle").toString();
            if(b&&i){const auto a=QJsonDocument(QJsonArray{block->text(),in->text()}).toJson(QJsonDocument::Compact);
                g->page_->runJavaScript("((a)=>{BookForge.command('localStyle',{inline:false,css:a[0]});return BookForge.command('localStyle',{inline:true,css:a[1]});})("+QString::fromUtf8(a)+")",world);
            }else if(b||i)g->command("localStyle",QVariantMap{{"inline",i},{"css",i?in->text():block->text()}});
        });
    });
    auto *props=new QPushButton(tr("ID / свойства…"),textStyleBar_);textStyleBar_->addWidget(props);connect(props,&QPushButton::clicked,this,[this]{selectElementProperties("block");});
    auto *span=new QPushButton(tr("SPAN…"),textStyleBar_);textStyleBar_->addWidget(span);connect(span,&QPushButton::clicked,this,[this]{selectElementProperties("span");});
    textStyleBar_->hide();
    searchDialog_=new QDialog(this,Qt::Tool);searchDialog_->setWindowTitle(tr("Поиск и замена"));searchDialog_->setObjectName("searchDialog");searchDialog_->resize(700,395);
    auto *panel=searchDialog_;auto *layout=new QVBoxLayout(panel);layout->setContentsMargins(8,6,8,6);
    searchTabs_=new QTabBar(panel);searchTabs_->addTab(tr("Найти"));searchTabs_->addTab(tr("Заменить"));searchTabs_->addTab(tr("Вся книга"));layout->addWidget(searchTabs_);
    auto *form=new QFormLayout;searchPattern_=new QLineEdit(panel);searchPattern_->setObjectName("searchPattern");searchReplacement_=new QLineEdit(panel);searchReplacement_->setObjectName("searchReplacement");form->addRow(tr("Найти"),searchPattern_);form->addRow(tr("Заменить на"),searchReplacement_);
    searchMode_=new QComboBox(panel);searchMode_->addItem(tr("Визуальный текст"),false);searchMode_->addItem(tr("Исходный код (XHTML/CSS)"),true);searchMode_->setObjectName("searchMode");
    searchScope_=new QComboBox(panel);searchScope_->addItems({tr("Текущий файл"),tr("Вся книга")});searchScope_->setObjectName("searchScope");
    form->addRow(tr("Режим"),searchMode_);form->addRow(tr("Область"),searchScope_);layout->addLayout(form);
    auto *opts=new QHBoxLayout;searchRegex_=new QCheckBox(tr("Регулярное выражение"),panel);searchRegex_->setObjectName("searchRegex");searchCase_=new QCheckBox(tr("Регистр"),panel);searchWords_=new QCheckBox(tr("Целые слова"),panel);
    opts->addWidget(searchRegex_);opts->addWidget(searchCase_);opts->addWidget(searchWords_);opts->addStretch();layout->addLayout(opts);
    auto *more=new QHBoxLayout;searchExtended_=new QCheckBox(tr("Расширенный (\\n, \\t)"),panel);searchWrap_=new QCheckBox(tr("С начала / конца"),panel);searchWrap_->setChecked(true);more->addWidget(searchExtended_);more->addWidget(searchWrap_);more->addStretch();layout->addLayout(more);
    connect(searchExtended_,&QCheckBox::toggled,this,[this](bool on){if(on)searchRegex_->setChecked(false);resetSearch();});
    connect(searchRegex_,&QCheckBox::toggled,this,[this](bool on){if(on)searchExtended_->setChecked(false);});
    connect(searchTabs_,&QTabBar::currentChanged,this,[this](int i){searchScope_->setCurrentIndex(i==2?1:0);});
    auto *btns=new QHBoxLayout;
    auto make=[&](const QString &name,const QString &id,int op){auto *b=new QPushButton(name,panel);b->setObjectName(id);btns->addWidget(b);connect(b,&QPushButton::clicked,this,[this,op]{runSearch(op);});return b;};
    make(tr("Найти все"),"findAll",0);make(tr("←"),"findPrevious",-1)->setToolTip(tr("Предыдущее совпадение"));make(tr("→"),"findNext",1)->setToolTip(tr("Следующее совпадение"));make(tr("Заменить"),"replaceOne",2);make(tr("Заменить все"),"replaceAll",3);layout->addLayout(btns);
    searchStatus_=new QLabel(tr("Поддерживаются группы $1, \\1, ${name}, \\n и \\t в замене."),panel);searchStatus_->setObjectName("searchStatus");searchStatus_->setWordWrap(true);searchStatus_->setTextFormat(Qt::PlainText);layout->addWidget(searchStatus_);
    searchResults_=new QListWidget(panel);searchResults_->setObjectName("searchResults");searchResults_->setAlternatingRowColors(true);searchResults_->setMinimumHeight(70);layout->addWidget(searchResults_,1);
    auto *close=new QPushButton(tr("Закрыть"),panel);layout->addWidget(close,0,Qt::AlignRight);connect(close,&QPushButton::clicked,searchDialog_,&QDialog::hide);searchDialog_->hide();
    searchAction_=edit->addAction(tr("Найти…"),QKeySequence::Find,this,[this]{showSearch(false);});
    replaceAction_=edit->addAction(tr("Найти и заменить…"),QKeySequence("Ctrl+H"),this,[this]{showSearch(true);});
    searchAction_->setObjectName("searchAction");replaceAction_->setObjectName("replaceAction");top->insertAction(settingsAction_,searchAction_);addIconAction("find",searchAction_);
    edit->addAction(tr("Найти далее"),QKeySequence("F3"),this,[this]{if(session_)runSearch(1);});
    edit->addAction(tr("Найти ранее"),QKeySequence("Shift+F3"),this,[this]{if(session_)runSearch(-1);});
    view->addAction(tr("Окно поиска"),this,[this]{showSearch(false);});
    connect(searchPattern_,&QLineEdit::returnPressed,this,[this]{runSearch(1);});
    connect(searchResults_,&QListWidget::itemClicked,this,[this](QListWidgetItem *item){chooseSearchHit(searchResults_->row(item));});
    auto reset=[this]{resetSearch();};
    connect(searchPattern_,&QLineEdit::textChanged,this,reset);connect(searchReplacement_,&QLineEdit::textChanged,this,reset);
    connect(searchRegex_,&QCheckBox::toggled,this,reset);connect(searchCase_,&QCheckBox::toggled,this,reset);connect(searchWords_,&QCheckBox::toggled,this,reset);
    connect(searchMode_,&QComboBox::currentIndexChanged,this,reset);connect(searchScope_,&QComboBox::currentIndexChanged,this,reset);

    auto *help=menuBar()->addMenu(tr("Справка"));
    help->addAction(tr("О программе BookForge EPUB…"),this,&MainWindow::showAbout);
    help->addAction(tr("Проверить обновления…"),this,[this]{checkUpdates(true);});
    help->addAction(tr("Журнал работы программы…"),this,[this]{
        const auto folder=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/logs";
        QDir().mkpath(folder);QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    help->addAction(tr("Проект на GitHub"),this,[]{QDesktopServices::openUrl(QUrl(repository));});
}
void MainWindow::rememberRecent(const QString &path){
    auto absolute=QFileInfo(path).absoluteFilePath();auto canonical=QFileInfo(absolute).canonicalFilePath();if(!canonical.isEmpty())absolute=canonical;
    QSettings settings;auto paths=settings.value("files/recent").toStringList();paths.removeAll(absolute);paths.prepend(absolute);
    while(paths.size()>12)paths.removeLast();settings.setValue("files/recent",paths);refreshRecent();
}
void MainWindow::refreshRecent(){
    if(!recentMenu_)return;recentMenu_->clear();const auto paths=QSettings().value("files/recent").toStringList();
    for(int i=0;i<paths.size();++i){
        const auto path=paths[i];auto *a=recentMenu_->addAction(QString("%1. %2").arg(i+1).arg(QFileInfo(path).fileName().replace("&","&&")));
        a->setToolTip(QDir::toNativeSeparators(path));a->setStatusTip(path);
        connect(a,&QAction::triggered,this,[this,path]{
            if(!QFileInfo::exists(path)){
                QMessageBox::information(this,tr("Недавние книги"),tr("Файл перемещён или удалён:\n%1").arg(path));
                QSettings s;auto list=s.value("files/recent").toStringList();list.removeAll(path);s.setValue("files/recent",list);refreshRecent();return;
            }openEpub(path);
        });
    }
    if(paths.isEmpty())recentMenu_->addAction(tr("Нет недавних книг"))->setEnabled(false);
    else{recentMenu_->addSeparator();recentMenu_->addAction(tr("Очистить список"),this,[this]{QSettings().remove("files/recent");refreshRecent();});}
}
QByteArray MainWindow::resourceBytes(const QString &entry) const{return drafts_.contains(entry)?drafts_.value(entry):EpubArchive::read(snapshot_,entry);}
void MainWindow::editMetadata(){
    if(!session_||busy_||sourceEditing_||rendererLost_)return;
    capture([this](bool ok){
        if(!ok)return;
        try{
            const auto original=resourceBytes(book_.packagePath);const auto fields=BookTools::metadata(original);
            QDialog dlg(this);dlg.setWindowTitle(tr("Метаданные EPUB"));dlg.resize(820,570);
            auto *layout=new QVBoxLayout(&dlg);auto *description=new QLabel(tr("Измените библиографические данные. Дополнительные и повторяющиеся поля можно добавлять ниже. Служебный идентификатор книги и неизвестные метаданные защищены."),&dlg);description->setWordWrap(true);layout->addWidget(description);
            auto *table=new QTableWidget(0,3,&dlg);table->setObjectName("metadataTable");table->setHorizontalHeaderLabels({tr("Поле"),tr("Значение"),tr("Атрибуты / уточнения")});table->verticalHeader()->hide();table->setAlternatingRowColors(true);table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
            layout->addWidget(table,1);
            auto append=[&](const BookTools::MetadataField &f){
                const int i=table->rowCount();table->insertRow(i);
                auto *name=new QTableWidgetItem(f.name.startsWith("dc:")?metadataLabel(f.name.mid(3))+" ("+f.name+")":f.name);
                name->setData(Qt::UserRole,f.name);name->setData(Qt::UserRole+1,f.index);name->setFlags(name->flags()&~Qt::ItemIsEditable);
                auto *value=new QTableWidgetItem(f.value);if(!f.editable)value->setFlags(value->flags()&~Qt::ItemIsEditable);
                auto *details=new QTableWidgetItem(f.details+(f.editable?QString():tr(" • защищено")));details->setFlags(details->flags()&~Qt::ItemIsEditable);
                table->setItem(i,0,name);table->setItem(i,1,value);table->setItem(i,2,details);
            };
            QSet<QString> names;for(const auto &f:fields){append(f);names.insert(f.name);}
            for(const auto &key:metadataNames)if(!names.contains("dc:"+key)&&key!="identifier")append({"dc:"+key,{}, {},true,-1});
            auto *row=new QHBoxLayout;auto *field=new QComboBox(&dlg);for(const auto &name:metadataNames)field->addItem(metadataLabel(name),"dc:"+name);
            auto *add=new QPushButton(tr("Добавить поле"),&dlg);auto *clear=new QPushButton(tr("Очистить выбранное поле"),&dlg);
            row->addWidget(field);row->addWidget(add);row->addWidget(clear);layout->addLayout(row);
            connect(add,&QPushButton::clicked,&dlg,[&]{append({field->currentData().toString(),{}, {},true,-1});table->setCurrentCell(table->rowCount()-1,1);table->editItem(table->currentItem());});
            connect(clear,&QPushButton::clicked,&dlg,[&]{const int i=table->currentRow();if(i>=0&&table->item(i,1)->flags().testFlag(Qt::ItemIsEditable))table->item(i,1)->setText({});});
            auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel,&dlg);layout->addWidget(buttons);
            connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
            connect(buttons,&QDialogButtonBox::accepted,&dlg,[&]{
                try{
                    QList<BookTools::MetadataField> next;
                    for(int i=0;i<table->rowCount();++i)next.append({table->item(i,0)->data(Qt::UserRole).toString(),table->item(i,1)->text(),{},true,table->item(i,0)->data(Qt::UserRole+1).toInt()});
                    auto edited=BookTools::editMetadata(original,next);BookTools::validateMetadataChange(original,edited);
                    // No-op dialog does not reserialize or dirty the original.
                    bool changed=false;for(const auto &f:next)if(f.index<0?!f.value.trimmed().isEmpty():fields[f.index].editable&&fields[f.index].value!=f.value){changed=true;break;}
                    if(changed){drafts_[book_.packagePath]=edited;unsaved_=true;book_.title=metadataValue(edited,"dc:title");book_.creator=metadataValue(edited,"dc:creator");
                        if(tree_->topLevelItemCount())tree_->topLevelItem(0)->setText(0,book_.title);properties_->setText(tr("Название: %1\nАвтор: %2\nПакет: %3\nРесурсов: %4").arg(book_.title,book_.creator,book_.packagePath).arg(book_.resources.size()));refreshUi();statusBar()->showMessage(tr("Метаданные обновлены. Сохраните EPUB."),5000);}
                    dlg.accept();
                }catch(const std::exception &e){QMessageBox::warning(&dlg,tr("Метаданные не применены"),QString::fromUtf8(e.what()));}
            });
            dlg.exec();
        }catch(const std::exception &e){showError(QString::fromUtf8(e.what()));}
    });
}
void MainWindow::refreshStyles(){
    if(!stylesPanel_)return;QMap<QString,QString> files;
    if(session_)for(const auto &r:book_.resources)if(r.mediaType=="text/css"&&!r.archivePath.isEmpty()){
        try{files.insert(r.archivePath,BookTools::decodeText(resourceBytes(r.archivePath)));}catch(...){/* unreadable CSS is accessible only after repair */}
    }
    stylesPanel_->setFiles(files);
    QStringList classes;const QRegularExpression classRx(R"(\.([\p{L}_][\p{L}\p{N}_-]*))");
    for(const auto &css:files)try{for(const auto &rule:BookTools::cssRules(css)){auto matches=classRx.globalMatch(rule.selector);while(matches.hasNext())classes.append(matches.next().captured(1));}}catch(...){}
    classes.removeDuplicates();classes.sort(Qt::CaseInsensitive);
    for(auto *box:{blockStyleClass_,inlineStyleClass_})if(box){QSignalBlocker blocker(box);const auto current=box->currentText();box->clear();box->addItem(QString());box->addItems(classes);box->setCurrentText(current);}
    if(family_){const QRegularExpression fontFace(R"(@font-face\s*\{[^}]*?font-family\s*:\s*([^;{}]+))",QRegularExpression::CaseInsensitiveOption);for(const auto &css:files){auto it=fontFace.globalMatch(css);while(it.hasNext()){auto name=it.next().captured(1).trimmed();name.remove('"');name.remove('\'');if(!name.isEmpty()&&family_->findText(name)<0)family_->addItem(name);}}}
}
void MainWindow::editCurrentStyle(const QVariantMap &target){
    if(!ready_||busy_||sourceEditing_||rendererLost_||!stylesPanel_)return;
    // Read the current draft versions, keeping the source indices intact even
    // when a stylesheet contains repeated selector names.
    QJsonObject files;QMap<QString,QList<BookTools::CssRule>> parsed;QMap<QString,QString> text;
    for(const auto &r:book_.resources)if(r.mediaType=="text/css"){
        try{
            const auto css=BookTools::decodeText(resourceBytes(r.archivePath));const auto rules=BookTools::cssRules(css);
            QJsonArray selectors;for(const auto &rule:rules)selectors.append(rule.selector);
            files.insert(r.archivePath,selectors);parsed.insert(r.archivePath,rules);text.insert(r.archivePath,css);
        }catch(...){/* malformed CSS remains accessible in code */}
    }
    const auto args=QJsonDocument(QJsonArray{files,QJsonObject::fromVariantMap(target)}).toJson(QJsonDocument::Compact);
    const auto token=generation_;
    page_->runJavaScript("BookForge.currentStyleRules(..."+QString::fromUtf8(args)+")",world,
        [g=QPointer<MainWindow>(this),token,parsed,text](const QVariant &v){
        if(!g||token!=g->generation_||!g->ready_||g->busy_||g->sourceEditing_)return;
        struct Candidate{QString path;int index,distance;bool named;QString label;};QList<Candidate> matches;
        for(const auto &item:v.toList()){
            const auto m=item.toMap();const auto path=m.value("path").toString();
            const int i=m.value("index",-1).toInt();
            const auto rules=parsed.constFind(path);
            if(rules==parsed.cend()||i<0||i>=rules->size()||!rules->at(i).editable)continue;
            const auto &rule=rules->at(i);const auto css=text.value(path);
            const int line=css.left(rule.start).count('\n')+1;
            matches.append({path,i,m.value("distance").toInt(),m.value("named").toBool(),
                QString("%1 — %2:%3").arg(rule.selector,path).arg(line)});
        }
        if(matches.isEmpty()){
            QMessageBox::information(g.data(),g->tr("Текущий стиль"),g->tr("Для выбранного элемента не найдено активное правило в CSS-файлах книги. Локальный атрибут style можно изменить кнопкой «Локальный CSS…», а встроенные в XHTML правила — в коде."));
            return;
        }
        // Prefer a named style nearest to the selected element. If several
        // rules are equally plausible, allow the user to choose by file/line.
        int selected=0;QList<int> preferred;int bestDistance=100000;
        const bool named=std::any_of(matches.cbegin(),matches.cend(),[](const Candidate &c){return c.named;});
        for(int i=0;i<matches.size();++i){
            const auto &c=matches.at(i);if(named&&!c.named)continue;
            if(c.distance<bestDistance){bestDistance=c.distance;preferred.clear();}
            if(c.distance==bestDistance)preferred.append(i);
        }
        if(preferred.size()==1)selected=preferred.first();
        else{
            QStringList choices;for(const auto &c:matches)choices.append(c.label);
            bool ok=false;const auto chosen=QInputDialog::getItem(g.data(),g->tr("Редактировать текущий стиль"),g->tr("Выберите подходящее правило (селектор — файл:строка):"),choices,preferred.isEmpty()?0:preferred.first(),false,&ok);
            if(!ok)return;selected=choices.indexOf(chosen);if(selected<0)return;
        }
        if(token!=g->generation_||g->busy_||g->sourceEditing_)return;
        const auto c=matches.at(selected);
        try{
            if(BookTools::decodeText(g->resourceBytes(c.path))!=text.value(c.path)){
                g->showError(g->tr("CSS изменился. Откройте текущий стиль ещё раз."));return;
            }
        }catch(const std::exception &e){g->showError(QString::fromUtf8(e.what()));return;}
        if(!g->stylesPanel_->confirmDiscard())return;
        g->refreshStyles();
        if(!g->stylesPanel_->editRuleAt(c.path,c.index))return;
        g->stylesDock_->setFloating(true);g->stylesDock_->show();g->stylesDock_->raise();g->stylesDock_->activateWindow();
    });
}
void MainWindow::updateTextStyles(const QVariantMap &info){
    if(!textStyleBar_)return;
    textStyleBar_->setVisible(!info.value("tag").toString().isEmpty());
    textStyleInfo_->setText(info.value("tag").toString().toUpper()+(info.value("inlineTag").toString().isEmpty()?QString():(" · "+info.value("inlineTag").toString().toUpper())));textStyleInfo_->setToolTip(tr("CSS абзаца: %1\nCSS текста: %2").arg(info.value("blockStyle").toString(),info.value("inlineStyle").toString()));
    for(auto pair:{qMakePair(blockStyleClass_,QString("blockClass")),qMakePair(inlineStyleClass_,QString("inlineClass"))}){
        auto *box=pair.first;if(box->hasFocus()||box->lineEdit()->hasFocus()||box->view()->isVisible())continue;
        QSignalBlocker b(box);box->setCurrentText(info.value(pair.second).toString());
    }
}
void MainWindow::applyStyle(const QString &path,const QString &before,const QString &after){
    if(!session_||busy_||sourceEditing_||rendererLost_)return;
    capture([this,path,before,after](bool ok){
        if(!ok)return;
        try{
            if(BookTools::decodeText(resourceBytes(path))!=before)throw std::runtime_error("CSS changed in another panel; reopen this rule");
            const auto data=BookTools::encodeText(after,false);
            if(before!=after){drafts_[path]=data;handler_->setDraft(path,data);unsaved_=true;}
            pendingSourceElement_=visualSourceTarget_;if(!pendingSourceElement_.isEmpty())pendingSourceElement_["select"]=false;
            refreshStyles();resetSearch();loadResource(currentItem_);
            statusBar()->showMessage(tr("Стиль применён. Сохраните EPUB."),5000);
        }catch(const std::exception &e){showError(QString::fromUtf8(e.what()));}
    });
}
void MainWindow::showAbout(){
    QDialog d(this);d.setWindowTitle(tr("О программе BookForge EPUB"));d.setMinimumWidth(420);auto *layout=new QVBoxLayout(&d);
    auto *logo=new QLabel(&d);logo->setPixmap(QApplication::windowIcon().pixmap(72,72));logo->setAlignment(Qt::AlignCenter);layout->addWidget(logo);
    auto *title=new QLabel(tr("BookForge EPUB %1").arg(BOOKFORGE_VERSION),&d);QFont f=title->font();f.setPointSize(20);f.setBold(true);title->setFont(f);title->setAlignment(Qt::AlignCenter);layout->addWidget(title);
    auto *info=new QLabel(tr("Свободный визуальный редактор электронных книг EPUB.\nПроект: Александр (aleks31031992) и участники BookForge.\nЛицензия GNU GPL v3.0.\nQt %1 • %2 бит").arg(qVersion()).arg(sizeof(void*)*8),&d);info->setWordWrap(true);info->setAlignment(Qt::AlignCenter);layout->addWidget(info);
    auto *website=new QPushButton(tr("Репозиторий GitHub"),&d);auto *updates=new QPushButton(tr("Проверить обновления"),&d);auto *close=new QPushButton(tr("Закрыть"),&d);
    layout->addWidget(website);layout->addWidget(updates);layout->addWidget(close);
    auto *autoUpdate=new QCheckBox(tr("Проверять автоматически при запуске (раз в сутки)"),&d);autoUpdate->setChecked(QSettings().value("updates/automatic",true).toBool());layout->addWidget(autoUpdate);
    connect(autoUpdate,&QCheckBox::toggled,&d,[](bool enabled){QSettings().setValue("updates/automatic",enabled);});
    connect(website,&QPushButton::clicked,&d,[]{QDesktopServices::openUrl(QUrl(repository));});connect(updates,&QPushButton::clicked,&d,[this]{checkUpdates(true);});connect(close,&QPushButton::clicked,&d,&QDialog::accept);d.exec();
}
void MainWindow::checkUpdates(bool manual){
    if(updateReply_){updateManual_=updateManual_||manual;if(manual)statusBar()->showMessage(tr("Проверка обновлений уже выполняется…"),4000);return;}
    if(!updateNetwork_)updateNetwork_=new QNetworkAccessManager(this);
    QNetworkRequest request(QUrl("https://api.github.com/repos/aleks31031992/BookForge-EPUB/releases/latest"));
    request.setHeader(QNetworkRequest::UserAgentHeader,QString("BookForge-EPUB/%1").arg(BOOKFORGE_VERSION));
    request.setRawHeader("Accept","application/vnd.github+json");request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(15000);updateManual_=manual;updateReply_=updateNetwork_->get(request);
    auto *reply=updateReply_;connect(reply,&QNetworkReply::downloadProgress,this,[reply](qint64 received,qint64 total){if(received>1024*1024||total>1024*1024)reply->abort();});
    connect(reply,&QNetworkReply::finished,this,[this,reply]{
        const bool manual=updateManual_;updateReply_=nullptr;QSettings().setValue("updates/lastCheck",QDateTime::currentDateTimeUtc());
        const auto code=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();const auto bytes=reply->readAll();const auto error=reply->error();reply->deleteLater();
        if(code==404){if(manual)QMessageBox::information(this,tr("Обновления"),tr("На GitHub пока нет опубликованного стабильного релиза. Текущая версия: %1.").arg(BOOKFORGE_VERSION));return;}
        if(error!=QNetworkReply::NoError||code!=200){if(manual)QMessageBox::warning(this,tr("Обновления"),tr("Не удалось связаться с GitHub. Проверьте подключение и повторите попытку."));return;}
        const auto obj=QJsonDocument::fromJson(bytes).object();const auto tag=obj.value("tag_name").toString();
        const auto match=QRegularExpression(R"(^v?([0-9]+\.[0-9]+\.[0-9]+)$)").match(tag);
        if(!match.hasMatch()||obj.value("draft").toBool()||obj.value("prerelease").toBool()){if(manual)QMessageBox::information(this,tr("Обновления"),tr("Не найден стабильный релиз с номером версии."));return;}
        const auto current=QVersionNumber::fromString(QString::fromLatin1(BOOKFORGE_VERSION)),latest=QVersionNumber::fromString(match.captured(1));
        if(QVersionNumber::compare(latest,current)>0){
            const auto expected=QString("BookForge-EPUB-%1-Setup-x64.exe").arg(latest.toString());
            for(const auto &value:obj.value("assets").toArray()){
                const auto a=value.toObject();if(a.value("name").toString()!=expected)continue;
                const QUrl url(a.value("browser_download_url").toString());const auto digest=a.value("digest").toString();
                const auto size=a.value("size").toInteger();
                const auto prefix=QString("/aleks31031992/BookForge-EPUB/releases/download/");
                if(url.scheme()!="https"||url.host()!="github.com"||!url.path().startsWith(prefix)||!url.path().endsWith("/"+expected)||
                   !QRegularExpression("^sha256:[0-9a-fA-F]{64}$").match(digest).hasMatch()||size<=0)continue;
                if(QMessageBox::question(this,tr("Доступно обновление"),tr("BookForge EPUB %1 (установлена %2). Скачать и установить прямо из редактора?").arg(latest.toString(),current.toString()))==QMessageBox::Yes)
                    downloadUpdate(url,QByteArray::fromHex(digest.mid(7).toLatin1()),size);
                return;
            }
            if(QMessageBox::question(this,tr("Доступно обновление"),tr("Для версии %1 не найден установщик с контрольной суммой. Открыть официальный релиз GitHub?").arg(latest.toString()))==QMessageBox::Yes)QDesktopServices::openUrl(QUrl(releasePage));
        }else if(manual)QMessageBox::information(this,tr("Обновления"),tr("Установлена актуальная версия %1.").arg(current.toString()));
    });
}
void MainWindow::resetSearch(){
    searchHits_.clear();searchIndex_=-1;searchKey_.clear();hasPendingSearch_=false;
    if(searchResults_)searchResults_->clear();
    if(searchStatus_)searchStatus_->setText(tr("Найдите текст или исходный код. Regex: $1, \\1, ${name}, \\n, \\t."));
}
void MainWindow::showSearch(bool replace){
    if(!session_||busy_)return;
    const bool fromCode=sourceEditing_||(sourceDock_->isVisible()&&source_->hasFocus())||(!ready_&&!sourcePath_.isEmpty());
    if(fromCode){const auto selected=source_->textCursor().selectedText();if(!selected.isEmpty())searchPattern_->setText(selected);}
    else if(ready_){const auto selected=page_->selectedText();if(!selected.isEmpty())searchPattern_->setText(selected);}
    searchDialog_->show();searchDialog_->raise();searchDialog_->activateWindow();searchTabs_->setCurrentIndex(replace?1:0);
    if(fromCode)searchMode_->setCurrentIndex(1);
    else searchMode_->setCurrentIndex(0);
    if(sourceEditing_)searchScope_->setCurrentIndex(0);
    (replace&&!searchPattern_->text().isEmpty()?searchReplacement_:searchPattern_)->setFocus();
}
void MainWindow::runSearch(int operation){
    if(!session_||busy_||rendererLost_)return;
    searchDialog_->show();
    if(sourceEditing_&&(searchMode_->currentIndex()!=1||searchScope_->currentIndex()!=0)){
        searchStatus_->setText(tr("Сначала примените или отмените правку кода. В редактируемом коде доступен поиск по текущему файлу."));return;
    }
    if(sourceEditing_)scanSearch(operation);
    else capture([this,operation](bool ok){if(ok)scanSearch(operation);});
}
void MainWindow::scanSearch(int operation){
    const bool code=searchMode_->currentData().toBool(),all=searchScope_->currentIndex()==1;
    const bool regex=searchRegex_->isChecked(),replace=operation==2||operation==3;
    auto decode=[this](const QString &input){if(!searchExtended_->isChecked())return input;QString out;for(int i=0;i<input.size();++i){const auto c=input[i];if(c=='\\'&&i+1<input.size()){const auto n=input[i+1];if(n=='n'||n=='r'||n=='t'||n=='\\'){out+=n=='n'?QChar('\n'):n=='r'?QChar('\r'):n=='t'?QChar('\t'):QChar('\\');++i;continue;}}out+=c;}return out;};
    const QString pattern=decode(searchPattern_->text()),replacement=decode(searchReplacement_->text());
    const QString path=code?sourcePath_:active_;
    const QString key=QStringList{pattern,replacement,QString::number(code),QString::number(all),QString::number(regex),QString::number(searchCase_->isChecked()),QString::number(searchWords_->isChecked()),all?QString():path}.join(QChar(0x1f));
    SearchHit previous;const bool had=key==searchKey_&&searchIndex_>=0&&searchIndex_<searchHits_.size();if(had)previous=searchHits_[searchIndex_];
    try{
        const auto re=BookTools::expression(pattern,regex,searchCase_->isChecked(),searchWords_->isChecked());
        QList<SearchHit> hits;QSet<QString> seen;int skipped=0;
        // Respect spine order, then include other editable manifest files once.
        QList<EpubResource> resources;for(const auto &id:book_.readingOrder)for(const auto &r:book_.resources)if(r.id==id){resources.append(r);break;}
        for(const auto &r:book_.resources)resources.append(r);
        for(const auto &r:resources){
            if(r.archivePath.isEmpty()||seen.contains(r.archivePath)||(!all&&r.archivePath!=path))continue;
            if(code?!r.sourceEditable():!r.editable())continue;
            seen.insert(r.archivePath);
            QStringList segments;
            try{if(sourceEditing_)segments={source_->toPlainText()};else if(code)segments={sourceText(BookTools::decodeText(resourceBytes(r.archivePath)))};else segments=BookTools::visualSegments(resourceBytes(r.archivePath));}
            catch(...){++skipped;continue;}
            for(const auto &m:BookTools::find(segments,re,replacement,regex,20000-int(hits.size())))hits.append({r.archivePath,m,code});
        }
        searchHits_=hits;searchKey_=key;searchIndex_=-1;
        {QSignalBlocker b(searchResults_);searchResults_->clear();for(const auto &h:hits){auto *item=new QListWidgetItem(QFileInfo(h.entry).fileName()+"  •  "+h.match.excerpt,searchResults_);item->setToolTip(h.entry+"\n"+h.match.matched);}}
        const QString summary=tr("Найдено: %1").arg(hits.size())+(skipped?tr(" • Пропущено недоступных файлов: %1").arg(skipped):QString());
        searchStatus_->setText(summary);
        if(hits.isEmpty())return;
        int index=-1;if(had)for(int i=0;i<hits.size();++i)if(hits[i].entry==previous.entry&&sameMatch(hits[i].match,previous.match)){index=i;break;}
        if(!replace){
            if(operation==0){if(index>=0){searchIndex_=index;searchResults_->setCurrentRow(index);}return;}
            const int count=int(hits.size());if(index>=0&&!searchWrap_->isChecked()&&(index+operation<0||index+operation>=count)){searchIndex_=index;searchResults_->setCurrentRow(index);searchStatus_->setText(tr("Достигнута граница области поиска."));return;}
            index=index<0?(operation<0?count-1:0):(index+operation+count)%count;chooseSearchHit(index);return;
        }
        if(operation==2&&index<0){chooseSearchHit(0);searchStatus_->setText(summary+tr(" • Выбрано первое совпадение. Нажмите «Заменить» ещё раз."));return;}
        const QList<SearchHit> selected=operation==3?hits:QList<SearchHit>{hits[index]};
        QMap<QString,QList<BookTools::Match>> edits;for(const auto &h:selected)edits[h.entry].append(h.match);
        if(operation==3&&QMessageBox::question(this,tr("Заменить все"),
            tr("Заменить %1 совпадений в %2 файлах?\nИзменения останутся в черновике книги до сохранения.").arg(selected.size()).arg(edits.size()))!=QMessageBox::Yes)return;
        if(sourceEditing_){
            const auto before=source_->toPlainText();const auto after=BookTools::replaceSource(before,edits.first());
            QTextCursor cursor(source_->document());cursor.beginEditBlock();cursor.select(QTextCursor::Document);cursor.insertText(after);cursor.endEditBlock();source_->setTextCursor(cursor);
            resetSearch();sourceTimer_->start();searchStatus_->setText(tr("Заменено: %1 • XHTML проверяется автоматически.").arg(selected.size()));return;
        }
        if(stylesPanel_&&!stylesPanel_->confirmDiscard())return;
        // Validate every replacement before touching the session. All-or-nothing.
        QHash<QString,QByteArray> staged;QStringList invalid;
        for(auto it=edits.cbegin();it!=edits.cend();++it){
            const auto old=resourceBytes(it.key());QByteArray next;
            if(code){const bool xhtml=std::any_of(book_.resources.cbegin(),book_.resources.cend(),[&](const EpubResource &r){return r.archivePath==it.key()&&r.editable();});
                next=BookTools::encodeText(BookTools::replaceSource(sourceText(BookTools::decodeText(old)),it.value()),xhtml);
                if(xhtml)try{EpubArchive::validateXhtml(next);}catch(...){invalid.append(it.key());}
            }else next=BookTools::replaceVisual(old,it.value());
            staged.insert(it.key(),next);
        }
        if(!invalid.isEmpty()&&QMessageBox::question(this,tr("Промежуточная замена"),tr("%1 XHTML временно будут некорректны. Оставить код в черновиках для следующей замены? EPUB не сохранится, пока все теги не исправлены.").arg(invalid.size()))!=QMessageBox::Yes)return;
        for(auto it=staged.cbegin();it!=staged.cend();++it){drafts_[it.key()]=it.value();if(!invalid.contains(it.key()))handler_->setDraft(it.key(),it.value());}
        unsaved_=true;resetSearch();refreshStyles();loadResource(currentItem_);searchStatus_->setText(invalid.isEmpty()?tr("Заменено: %1 в %2 файлах • Сохраните EPUB.").arg(selected.size()).arg(edits.size()):tr("Заменено: %1 • %2 XHTML требуют следующей замены. EPUB пока не сохранится.").arg(selected.size()).arg(invalid.size()));
    }catch(const std::exception &e){resetSearch();searchStatus_->setText(tr("Поиск / замена: %1").arg(QString::fromUtf8(e.what())));}
}
void MainWindow::chooseSearchHit(int index){
    if(busy_||index<0||index>=searchHits_.size())return;
    searchIndex_=index;searchResults_->setCurrentRow(index);searchResults_->scrollToItem(searchResults_->currentItem());
    pendingSearch_=searchHits_[index];hasPendingSearch_=true;
    searchStatus_->setText(tr("Совпадение %1 из %2 • %3").arg(index+1).arg(searchHits_.size()).arg(pendingSearch_.entry));
    if((pendingSearch_.code?sourcePath_:active_)==pendingSearch_.entry){applySearchSelection();return;}
    if(sourceEditing_){hasPendingSearch_=false;return;}
    auto *target=itemForEntry(pendingSearch_.entry);if(!target){hasPendingSearch_=false;return;}
    capture([this,target](bool ok){if(!ok){hasPendingSearch_=false;return;}QSignalBlocker b(tree_);tree_->setCurrentItem(target);tree_->scrollToItem(target);loadResource(target);});
}
void MainWindow::applySearchSelection(){
    if(!hasPendingSearch_)return;const auto h=pendingSearch_;
    if(h.code){
        if(sourcePath_!=h.entry)return;
        const auto text=source_->toPlainText();const auto &m=h.match;
        if(text.mid(m.offset,m.length)!=m.matched){hasPendingSearch_=false;searchStatus_->setText(tr("Результат устарел. Повторите поиск."));return;}
        sourceDock_->show();sourceDock_->raise();QTextCursor cursor(source_->document());cursor.setPosition(m.offset);cursor.setPosition(m.offset+m.length,QTextCursor::KeepAnchor);source_->setTextCursor(cursor);source_->ensureCursorVisible();lastSourceTarget_=visualSourceTarget_;source_->setFocus();hasPendingSearch_=false;
    }else{
        if(!ready_||h.entry!=active_)return;hasPendingSearch_=false;
        const auto &m=h.match;const auto args=QJsonDocument(QJsonArray{m.segment,m.offset,m.length,m.matched}).toJson(QJsonDocument::Compact);
        view_->setFocus(Qt::OtherFocusReason);
        const auto token=generation_;page_->runJavaScript("BookForge.selectSearch(..."+QString::fromUtf8(args)+")",world,[guard=QPointer<MainWindow>(this),token](const QVariant &v){
            if(!guard||guard->generation_!=token)return;if(!v.toBool())guard->searchStatus_->setText(guard->tr("Результат устарел. Повторите поиск."));
        });
    }
}
