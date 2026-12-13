#include "main_window.h"
#include "style_panel.h"
#include "../editor/book_page.h"
#include <QTabBar>
#include <QApplication>
#include <QTreeWidget>
#include <QSignalBlocker>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QImageReader>
#include <QImage>
#include <QMessageBox>
#include <QInputDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QColorDialog>
#include <QComboBox>
#include <QLineEdit>
#include <QToolBar>
#include <QLabel>
#include <QPushButton>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QWebEngineScript>
#include <QTemporaryDir>
#include <QDockWidget>
#include <QStatusBar>
#include <QAction>
#include <QMenu>
#include <QXmlStreamReader>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTextDocument>
#include <QCheckBox>
#include <QRegularExpression>
#include <QProcess>
#include <QSettings>
#include <QVBoxLayout>
#include <QListWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QSet>
#include <QWebEngineView>
#include <stdexcept>

namespace {
constexpr auto world=QWebEngineScript::ApplicationWorld;
QString args(const QVariantList &v){return QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(v)).toJson(QJsonDocument::Compact));}
}
void MainWindow::ensureTab(const QString &entry){
    if(entry.isEmpty())return;
    QSignalBlocker b(fileTabs_);int i=0;
    for(;i<fileTabs_->count();++i)if(fileTabs_->tabData(i).toString()==entry)break;
    if(i==fileTabs_->count()){i=fileTabs_->addTab(QFileInfo(entry).fileName());fileTabs_->setTabData(i,entry);fileTabs_->setTabToolTip(i,entry);}
    fileTabs_->setCurrentIndex(i);fileTabs_->show();
}
void MainWindow::closeTab(int index){
    if(busy_||sourceEditing_||index<0||index>=fileTabs_->count())return;
    const auto entry=fileTabs_->tabData(index).toString();
    auto remove=[this,entry](bool ok){
        if(!ok)return;QSignalBlocker b(fileTabs_);int i=0;for(;i<fileTabs_->count();++i)if(fileTabs_->tabData(i).toString()==entry)break;
        if(i>=fileTabs_->count())return;
        const bool current=i==fileTabs_->currentIndex();fileTabs_->removeTab(i);fileTabs_->setVisible(fileTabs_->count()>0);
        if(current){auto *item=fileTabs_->count()?itemForEntry(fileTabs_->tabData(fileTabs_->currentIndex()).toString()):tree_->topLevelItem(0);
            QSignalBlocker treeBlock(tree_);tree_->setCurrentItem(item);loadResource(item);}
    };
    if(index==fileTabs_->currentIndex())capture(remove);else remove(true);
}
void MainWindow::updateResourceTabs(){
    QSignalBlocker b(fileTabs_);
    for(int i=fileTabs_->count()-1;i>=0;--i){bool found=false;for(const auto &r:book_.resources)if(r.archivePath==fileTabs_->tabData(i).toString()){found=true;break;}if(!found)fileTabs_->removeTab(i);}
    fileTabs_->setVisible(fileTabs_->count()>0);
}
void MainWindow::performStructure(std::function<BookStructure::Edit(const QString &)> operation,std::function<void(const BookStructure::Edit &)> after,bool applyingStyle){
    if(!session_||busy_||sourceEditing_||rendererLost_||(!applyingStyle&&stylesPanel_&&!stylesPanel_->confirmDiscard()))return;
    capture([this,operation=std::move(operation),after=std::move(after)](bool ok){
        if(!ok)return;setBusy(true);
        try{
            auto next=std::make_unique<QTemporaryDir>();if(!next->isValid())throw std::runtime_error("Cannot create temporary EPUB");
            const auto base=next->filePath("base.epub"),dest=next->filePath("source.epub");
            if(drafts_.isEmpty()){if(!QFile::copy(snapshot_,base))throw std::runtime_error("Cannot copy EPUB");}
            else EpubArchive::save(snapshot_,base,drafts_);
            const auto edit=operation(base);
            if(edit.changes.isEmpty()&&edit.additions.isEmpty()&&edit.removals.isEmpty()){setBusy(false);if(after)after(edit);return;}
            EpubArchive::saveStructure(base,dest,edit.changes,edit.additions,edit.removals);
            const auto book=EpubArchive::inspect(dest);QFile::remove(base);
            ++generation_;pollPending_=false;ready_=loading_=false;active_.clear();currentItem_=nullptr;
            session_=std::move(next);snapshot_=dest;book_=book;drafts_.clear();currentDirty_=false;unsaved_=true;
            navigation_.clear();pendingFragment_.clear();pendingHeading_=-1;pendingImage_.clear();pendingBookmark_.clear();
            handler_->setBook(snapshot_,book_);outlineCache_.clear();outlineCacheDraft_.clear();resetSearch();updateResourceTabs();refreshStyles();
            if(after)after(edit);rebuildBookTree(edit.target);
            statusBar()->showMessage(tr("Структура книги изменена. Сохраните EPUB."),6000);
        }catch(const std::exception &e){setBusy(false);showError(QString::fromUtf8(e.what()));}
    });
}
void MainWindow::splitChapter(){
    if(!ready_||busy_||sourceEditing_)return;
    const auto token=generation_;page_->runJavaScript("BookForge.splitLocation()",world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!g||token!=g->generation_||g->busy_)return;auto *self=g.data();const auto m=v.toMap();
        if(!m.value("ok").toBool()){self->showError(m.value("error").toString());return;}
        const auto entry=self->active_,tag=m.value("tag").toString();const auto path=m.value("path").toList();
        if(QMessageBox::question(self,tr("Разделить XHTML"),tr("Начать новый файл с текущего абзаца (или целой таблицы/списка)? Ссылки и порядок чтения будут обновлены."))!=QMessageBox::Yes)return;
        self->performStructure([entry,tag,path](const QString &p){return BookStructure::split(p,entry,path,tag);});
    });
}
void MainWindow::mergeChapter(bool previous){
    if(!ready_||busy_||sourceEditing_)return;
    QStringList order;for(const auto &id:book_.readingOrder)for(const auto &r:book_.resources)if(r.id==id){order.append(r.archivePath);break;}
    const int i=order.indexOf(active_),j=i+(previous?-1:1);if(i<0||j<0||j>=order.size()){statusBar()->showMessage(tr("Нет соседнего файла в этом направлении."),5000);return;}
    const QString first=order[qMin(i,j)],second=order[qMax(i,j)];
    if(QMessageBox::question(this,tr("Объединить XHTML"),tr("Объединить %1 и %2 в один файл? Ссылки будут перенаправлены.").arg(QFileInfo(first).fileName(),QFileInfo(second).fileName()))!=QMessageBox::Yes)return;
    performStructure([first,second](const QString &p){return BookStructure::merge(p,first,second);});
}
QStringList MainWindow::selectedResources() const{
    QSet<QString> seen;QStringList paths;
    for(auto *item:tree_->selectedItems()){
        auto data=item->data(0,Qt::UserRole);if(!data.isValid())continue;
        const auto path=book_.resources.at(data.toInt()).archivePath;
        if(!path.isEmpty()&&!seen.contains(path)){seen.insert(path);paths.append(path);}
    }
    return paths;
}
void MainWindow::renameSelectedResources(){
    if(!session_||busy_||sourceEditing_)return;
    const auto paths=selectedResources();if(paths.isEmpty())return;
    QDialog dlg(this);dlg.setWindowTitle(tr("Переименовать ресурсы"));dlg.resize(700,420);auto *layout=new QVBoxLayout(&dlg);
    auto *hint=new QLabel(tr("Введите уникальные имена с исходными расширениями. Ссылки и манифест будут обновлены вместе."),&dlg);hint->setWordWrap(true);layout->addWidget(hint);
    auto *table=new QTableWidget(paths.size(),2,&dlg);table->setHorizontalHeaderLabels({tr("Текущий путь"),tr("Новое имя")});table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);layout->addWidget(table,1);
    for(int i=0;i<paths.size();++i){auto *old=new QTableWidgetItem(paths[i]);old->setFlags(old->flags()&~Qt::ItemIsEditable);table->setItem(i,0,old);table->setItem(i,1,new QTableWidgetItem(QFileInfo(paths[i]).fileName()));}
    auto *form=new QFormLayout;auto *prefix=new QLineEdit(&dlg);prefix->setPlaceholderText(tr("Например: image-"));form->addRow(tr("Префикс"),prefix);auto *number=new QPushButton(tr("Нумеровать выделенные"),&dlg);form->addRow(number);layout->addLayout(form);
    connect(number,&QPushButton::clicked,&dlg,[table,prefix,paths]{for(int i=0;i<paths.size();++i){const auto ext=QFileInfo(paths[i]).suffix();table->item(i,1)->setText(prefix->text()+QString("%1").arg(i+1,3,10,QChar('0'))+(ext.isEmpty()?QString():"."+ext));}});
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);layout->addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if(dlg.exec()!=QDialog::Accepted)return;
    QHash<QString,QString> names;for(int i=0;i<paths.size();++i)names[paths[i]]=table->item(i,1)->text();
    const auto entry=active_.isEmpty()?sourcePath_:active_;
    performStructure([entry,names](const QString &p){return BookStructure::renameResources(p,entry,names);});
}
void MainWindow::deleteSelectedResources(){
    if(!session_||busy_||sourceEditing_)return;
    const auto paths=selectedResources();if(paths.isEmpty())return;
    if(QMessageBox::question(this,tr("Удаление ресурсов"),tr("Удалить %1 выбранных ресурсов из черновика EPUB? Ссылки в оставшихся файлах будут проверены. Связанные ресурсы не удаляются.").arg(paths.size()),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
    const auto entry=active_.isEmpty()?sourcePath_:active_;
    performStructure([entry,paths](const QString &p){return BookStructure::removeResources(p,entry,paths);});
}
void MainWindow::renameChapter(const QString &entry){
    if(!session_||busy_||sourceEditing_)return;
    bool ok=false;const auto name=QInputDialog::getText(this,tr("Переименовать XHTML"),tr("Новое имя файла"),QLineEdit::Normal,QFileInfo(entry).fileName(),&ok);
    if(ok&&!name.isEmpty())performStructure([entry,name](const QString &p){return BookStructure::renameResource(p,entry,name);});
}
void MainWindow::selectElementProperties(const QString &tag){
    if(!ready_||busy_||sourceEditing_)return;
    auto a=args({tag});const auto token=generation_;
    page_->runJavaScript("BookForge.elementProperties(..."+a+")",world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
        if(g&&g->generation_==token){if(v.toMap().isEmpty())g->showError(g->tr("Установите курсор на нужный элемент."));else g->editElementProperties(v.toMap());}
    });
}
void MainWindow::editElementProperties(const QVariantMap &m){
    const auto tag=m.value("tag").toString(),entry=active_;const auto path=m.value("path").toList();
    if(path.isEmpty()||!ready_||busy_)return;
    QDialog dlg(this);dlg.setWindowTitle(tr("Свойства <%1>").arg(tag));auto *form=new QFormLayout(&dlg);
    auto field=[&](const QString &label,const QString &key){auto *f=new QLineEdit(m.value(key).toString(),&dlg);form->addRow(label,f);return f;};
    auto *id=field(tr("Идентификатор (ID)"),"id"),*klass=field(tr("Класс CSS"),"className"),*title=field(tr("Подсказка"),"title"),*style=field(tr("Стиль CSS"),"style");
    id->setPlaceholderText(tr("Например: table-12"));auto *hint=new QLabel(tr("При переименовании ID ссылки внутри книги обновляются."),&dlg);hint->setWordWrap(true);form->addRow(hint);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if(dlg.exec()!=QDialog::Accepted)return;
    QVariantMap properties{{"id",id->text()},{"className",klass->text()},{"title",title->text()},{"style",style->text()}};
    performStructure([entry,path,tag,properties](const QString &p){return BookStructure::elementProperties(p,entry,path,tag,properties);},[this,path,tag](const BookStructure::Edit &){pendingSourceElement_={{"path",path},{"tag",tag},{"select",false}};});
}
void MainWindow::insertPicture(){
    if(!ready_||busy_||sourceEditing_)return;
    QDialog dlg(this);dlg.setWindowTitle(tr("Вставить изображение"));auto *form=new QFormLayout(&dlg);
    auto *choice=new QComboBox(&dlg);choice->addItem(tr("Импортировать из файла…"),QString());
    for(const auto &r:book_.resources)if(r.mediaType.startsWith("image/")&&!r.archivePath.isEmpty())choice->addItem(r.href,r.archivePath);
    form->addRow(tr("Изображение"),choice);auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if(dlg.exec()!=QDialog::Accepted)return;const auto entry=active_,existing=choice->currentData().toString();
    if(!existing.isEmpty()){command("insertImage",QVariantMap{{"src",BookStructure::relativeUrl(entry,existing)},{"alt",QFileInfo(existing).completeBaseName()}});return;}
    const auto file=QFileDialog::getOpenFileName(this,tr("Импортировать рисунок"),{},tr("Изображения (*.png *.jpg *.jpeg *.gif)"));if(file.isEmpty())return;
    QFile f(file);QImageReader reader(file);const auto format=reader.format();const auto size=reader.size();
    const QString mime=format=="png"?"image/png":format=="jpeg"?"image/jpeg":format=="gif"?"image/gif":QString();
    if(mime.isEmpty()||!size.isValid()||qint64(size.width())*size.height()>64000000||f.size()>64*1024*1024||!f.open(QIODevice::ReadOnly)||reader.read().isNull()){showError(tr("Некорректное или слишком большое изображение PNG, JPEG или GIF."));return;}
    const auto bytes=f.readAll();const auto name=QFileInfo(file).fileName();const auto token=generation_;
    page_->runJavaScript("BookForge.insertionBookmark()",world,[g=QPointer<MainWindow>(this),token,entry,name,bytes,mime](const QVariant &mark){
        if(!g||token!=g->generation_||g->busy_)return;auto *self=g.data();
        self->performStructure([entry,name,bytes,mime](const QString &p){return BookStructure::addImage(p,entry,name,bytes,mime);},[self,mark](const BookStructure::Edit &e){
            self->pendingBookmark_=mark;self->pendingImage_={{"src",BookStructure::relativeUrl(e.target,e.resource)},{"alt",QFileInfo(e.resource).completeBaseName()}};
        });
    });
}
void MainWindow::applyPendingChapterActions(){
    if(!pendingSourceElement_.isEmpty()){const auto a=args({pendingSourceElement_});pendingSourceElement_.clear();page_->runJavaScript("BookForge.selectSourceTarget(..."+a+")",world);}
    if(pendingHeading_>=0){const int i=pendingHeading_;pendingHeading_=-1;page_->runJavaScript(QString("BookForge.jumpHeading(%1)").arg(i),world);}
    if(!pendingImage_.isEmpty()){
        const auto a=args({pendingBookmark_,pendingImage_});pendingImage_.clear();pendingBookmark_.clear();
        page_->runJavaScript("((a)=>{BookForge.restoreInsertionBookmark(a[0]);return BookForge.command('insertImage',a[1]);})("+a+")",world,[g=QPointer<MainWindow>(this)](const QVariant &v){if(g&&!v.toMap().value("ok").toBool())g->showError(v.toMap().value("error").toString());});
    }
}
void MainWindow::globalStyleEditor(){
    const auto entry=active_.isEmpty()?sourcePath_:active_;
    performStructure([entry](const QString &p){return BookStructure::globalStyles(p,entry);},[this](const BookStructure::Edit &e){stylesDock_->setFloating(true);stylesDock_->resize(560,720);stylesDock_->show();stylesDock_->raise();stylesPanel_->selectFile(e.resource);});
}
void MainWindow::buildImageBar(){
    imageBar_=new QToolBar(tr("Свойства изображения"),this);imageBar_->setObjectName("imagePropertiesBar");imageBar_->setMovable(false);addToolBarBreak();addToolBar(imageBar_);
    imageSource_=new QLabel(imageBar_);imageSource_->setMaximumWidth(130);imageBar_->addWidget(imageSource_);
    auto field=[this](const QString &label,int width){imageBar_->addWidget(new QLabel(label,imageBar_));auto *f=new QLineEdit(imageBar_);f->setMaximumWidth(width);f->setToolTip(label);imageBar_->addWidget(f);return f;};
    imageAlt_=field(tr("Альт."),150);imageTitle_=field(tr("Заголовок"),130);imageWidth_=field(tr("Шир."),65);imageHeight_=field(tr("Выс."),65);imageCaption_=field(tr("Подпись"),190);
    auto *apply=new QPushButton(tr("Применить"),imageBar_);imageBar_->addWidget(apply);
    connect(apply,&QPushButton::clicked,this,[this]{command("imageProperties",QVariantMap{{"alt",imageAlt_->text()},{"title",imageTitle_->text()},{"width",imageWidth_->text()},{"height",imageHeight_->text()},{"caption",imageCaption_->text()}});});
    imageBar_->hide();
}
void MainWindow::updateImageBar(const QVariantMap &image){
    if(!imageBar_)return;if(image.isEmpty()){imageState_.clear();imageBar_->hide();return;}
    if(image==imageState_&&imageBar_->isVisible())return;imageState_=image;
    const auto src=image.value("src").toString();imageSource_->setText(QFileInfo(src).fileName().left(23));imageSource_->setToolTip(src);
    imageAlt_->setText(image.value("alt").toString());imageTitle_->setText(image.value("title").toString());imageWidth_->setText(image.value("width").toString());imageHeight_->setText(image.value("height").toString());imageCaption_->setText(image.value("caption").toString());imageBar_->show();
}
void MainWindow::editBorder(){
    if(!ready_||busy_)return;
    QDialog dlg(this);dlg.setWindowTitle(tr("Рамка абзаца"));auto *form=new QFormLayout(&dlg);
    auto *style=new QComboBox(&dlg);style->addItem(tr("Сплошная"),"solid");style->addItem(tr("Пунктирная"),"dashed");style->addItem(tr("Точечная"),"dotted");style->addItem(tr("Двойная"),"double");style->addItem(tr("Без рамки"),"none");form->addRow(tr("Тип рамки"),style);
    auto number=[&](const QString &label,double value){auto *s=new QDoubleSpinBox(&dlg);s->setRange(0,100);s->setDecimals(1);s->setSingleStep(0.5);s->setSuffix(" pt");s->setValue(value);form->addRow(label,s);return s;};
    auto *width=number(tr("Толщина"),1),*radius=number(tr("Скругление"),0),*padding=number(tr("Внутренний отступ"),4);
    QColor color("#808080");auto *colorButton=new QPushButton(color.name(),&dlg);form->addRow(tr("Цвет"),colorButton);connect(colorButton,&QPushButton::clicked,&dlg,[&]{auto c=QColorDialog::getColor(color,&dlg,tr("Цвет рамки"));if(c.isValid()){color=c;colorButton->setText(c.name());}});
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if(dlg.exec()==QDialog::Accepted)command("paragraphBorder",QVariantMap{{"style",style->currentData()},{"width",width->value()},{"radius",radius->value()},{"padding",padding->value()},{"color",color.name()}});
}

void MainWindow::showElementMenu(const QPoint &position){
    if(!ready_||busy_||sourceEditing_)return;const auto token=generation_;
    const double zoom=view_->zoomFactor();const QPoint screen=view_->mapToGlobal(position);
    page_->runJavaScript(QString("BookForge.prepareContext(%1,%2)").arg(position.x()/zoom).arg(position.y()/zoom),world,
        [g=QPointer<MainWindow>(this),token,screen](const QVariant &v){
        if(!g||token!=g->generation_||g->busy_||!g->ready_)return;auto *self=g.data();const auto m=v.toMap();if(m.isEmpty())return;
        QMenu menu(self);const auto tag=m.value("tag").toString();menu.addSection(QString("<%1>").arg(tag));
        menu.addAction(self->tr("Редактировать текущий стиль…"),self,[self,m]{self->editCurrentStyle(m.value("styleTarget").toMap());});
        menu.addAction(self->tr("Преобразовать выделение в абзацы"),self,[self]{self->command("paragraphize");});
        auto from=[self](QMenu *target,const QString &id){if(auto *action=self->actions_.value(id)){auto *copy=target->addAction(action->icon(),action->text());QObject::connect(copy,&QAction::triggered,self,[self,action,id]{if(action->isEnabled())action->trigger();else if(id.startsWith("table:")&&id!="table:cellColor"&&id!="table:cellPadding"&&id!="table:cellBorder")self->command(id);});copy->setEnabled(action->isEnabled()||id.startsWith("table:"));}};
        auto direct=[self](QMenu *target,const QString &label,const QString &command,const QVariant &value=QVariant()){target->addAction(label,self,[self,command,value]{self->command(command,value);});};
        if(m.value("table").toBool()){
            menu.addSection(self->tr("Таблица · ячеек: %1").arg(qMax(1,m.value("cells").toInt())));
            direct(&menu,self->tr("Заголовочные ячейки (th)"),"table:makeHeader");direct(&menu,self->tr("Обычные ячейки (td)"),"table:makeData");
            auto *rows=menu.addMenu(self->tr("Строки и столбцы"));for(const auto &id:QStringList{"table:rowBefore","table:rowAfter","table:rowDelete","table:colBefore","table:colAfter","table:colDelete"})from(rows,id);
            auto *align=menu.addMenu(self->tr("Выравнивание ячеек"));for(const auto &id:QStringList{"table:alignLeft","table:alignCenter","table:alignRight","table:alignTop","table:alignMiddle","table:alignBottom"})from(align,id);
            auto *cells=menu.addMenu(self->tr("Ячейки"));for(const auto &id:QStringList{"table:mergeRight","table:mergeDown","table:split","table:cellColor","table:cellPadding","table:cellBorder"})from(cells,id);
            menu.addAction(self->tr("Ширина таблицы…"),self,&MainWindow::editTableWidth);menu.addAction(self->tr("ID и свойства всей таблицы…"),self,[self]{self->selectElementProperties("table");});
            from(&menu,"table:joinPrevious");from(&menu,"table:joinNext");from(&menu,"table:delete");menu.addSeparator();
        }
        if(m.value("image").toBool()){
            menu.addAction(self->tr("Свойства изображения"),self,[self]{self->pollState();self->imageBar_->show();self->imageAlt_->setFocus();});
            direct(&menu,self->tr("Удалить изображение"),"contextDelete");
        }else if(m.value("rule").toBool())direct(&menu,self->tr("Удалить разделительную линию"),"removeHorizontalRule");
        else{
            auto *format=menu.addMenu(self->tr("Формат текста"));for(const auto &id:QStringList{"bold","italic","underline","strikeThrough","subscript","superscript","foreColor","hiliteColor","removeFormat"})from(format,id);
            auto *type=menu.addMenu(self->tr("Тип абзаца"));direct(type,self->tr("Абзац"),"formatBlock","p");for(int i=1;i<=6;++i)direct(type,self->tr("Заголовок H%1").arg(i),"formatBlock","h"+QString::number(i));direct(type,self->tr("Цитата"),"formatBlock","blockquote");
            auto *alignment=menu.addMenu(self->tr("Выравнивание"));for(const auto &id:QStringList{"justifyLeft","justifyCenter","justifyRight","justifyFull","indent","outdent"})from(alignment,id);
            auto *list=menu.addMenu(self->tr("Список"));from(list,"insertOrderedList");from(list,"insertUnorderedList");from(list,"continueNumbering");from(list,"restartNumbering");from(list,"nestBullets");
            for(const auto &pair:QList<QPair<QString,QString>>{{"disc",self->tr("● Круг")},{"circle",self->tr("○ Пустой круг")},{"square",self->tr("■ Квадрат")},{"triangle",self->tr("▸ Треугольник")},{"diamond",self->tr("◆ Ромб")},{"arrow",self->tr("➜ Стрелка")}})direct(list,pair.second,"listMarker",pair.first);
            from(&menu,"paragraphBorder");from(&menu,"paragraphBackground");
            if(m.value("link").toBool()){
                menu.addAction(self->tr("Изменить адрес ссылки…"),self,[self,m]{bool ok=false;const auto href=QInputDialog::getText(self,self->tr("Ссылка"),self->tr("Адрес"),QLineEdit::Normal,m.value("href").toString(),&ok);if(ok)self->command("contextLink",href);});
                from(&menu,"unlink");
            }
            auto *insert=menu.addMenu(self->tr("Вставить"));from(insert,"insertPicture");from(insert,"insertHorizontalRule");insert->addAction(self->tr("Таблица…"),self,&MainWindow::insertTable);insert->addAction(self->tr("Ссылка…"),self,&MainWindow::createLink);
        }
        if(tag!="body"){
            menu.addSeparator();menu.addAction(self->tr("ID и свойства элемента <%1>…").arg(tag),self,[self,m]{self->editElementProperties(m);});
            if(!m.value("table").toBool()&&!m.value("image").toBool()&&!m.value("rule").toBool())menu.addAction(self->tr("Удалить элемент <%1>…").arg(tag),self,[self]{if(QMessageBox::question(self,self->tr("Удалить элемент"),self->tr("Удалить элемент вместе с содержимым?"))==QMessageBox::Yes)self->command("contextDelete");});
        }
        menu.exec(screen);
    });
}

void MainWindow::rebuildSourceMap(){
    const auto text=source_->toPlainText();
    if(text==sourceMapText_&&!sourceLocations_.isEmpty())return;
    sourceMapText_=text;sourceLocations_.clear();QXmlStreamReader xml(text);
    struct Frame {QVariantList path;int children=0,index=-1;bool inBody=false;};
    QList<Frame> stack;
    while(!xml.atEnd()){
        const auto token=xml.readNext();
        if(token==QXmlStreamReader::StartElement){
            Frame frame;
            if(!stack.isEmpty()){auto &parent=stack.last();const int child=parent.children++;if(parent.inBody){frame.inBody=true;frame.path=parent.path;frame.path.append(child);}}
            if(xml.name()==QStringLiteral("body")&&xml.namespaceUri()==QStringLiteral("http://www.w3.org/1999/xhtml")&&!frame.inBody){frame.inBody=true;frame.path.clear();}
            if(frame.inBody){const int end=int(qBound<qint64>(0,xml.characterOffset(),text.size()));const int start=text.lastIndexOf('<',qMax(0,end-1));frame.index=int(sourceLocations_.size());sourceLocations_.append({frame.path,xml.name().toString(),qMax(0,start),end});}
            stack.append(frame);
        }else if(token==QXmlStreamReader::EndElement&&!stack.isEmpty()){
            const auto frame=stack.takeLast();if(frame.index>=0)sourceLocations_[frame.index].end=int(qBound<qint64>(0,xml.characterOffset(),text.size()));
        }
    }
    if(xml.hasError())sourceLocations_.clear();
}
QVariantMap MainWindow::sourceElementAtCursor(){
    if(sourceType_!="application/xhtml+xml")return {};
    rebuildSourceMap();const int pos=source_->textCursor().selectionStart();const SourceLocation *best=nullptr;
    for(const auto &location:sourceLocations_)if(location.start<=pos&&pos<location.end&&(!best||location.path.size()>best->path.size()))best=&location;
    if(!best)return {};return {{"path",best->path},{"tag",best->tag}};
}
void MainWindow::highlightSourceTarget(){
    if(!syncPositions_||!syncPositions_->isChecked()||!sourceDock_->isVisible()||sourceEditing_||busy_||sourcePending_||source_->hasFocus()||visualSourceTarget_.isEmpty()||visualSourceTarget_==lastSourceTarget_)return;
    rebuildSourceMap();const auto path=visualSourceTarget_.value("path").toList();const auto tag=visualSourceTarget_.value("tag").toString();
    for(const auto &location:sourceLocations_)if(location.path==path&&location.tag==tag&&location.tag!="body"&&location.end>location.start){
        QSignalBlocker b(source_);QTextCursor cursor(source_->document());cursor.setPosition(location.start);cursor.setPosition(location.end,QTextCursor::KeepAnchor);source_->setTextCursor(cursor);source_->centerCursor();lastSourceTarget_=visualSourceTarget_;break;
    }
}
void MainWindow::syncVisualFromSource(){
    if(!syncPositions_||!syncPositions_->isChecked()||!source_->hasFocus()||!ready_||busy_||sourcePending_||sourceType_!="application/xhtml+xml"||(sourceEditing_&&sourceObservedText_!=sourceCommittedText_))return;
    if(QApplication::mouseButtons()&Qt::LeftButton)return;
    auto target=sourceElementAtCursor();target["select"]=source_->textCursor().hasSelection();if(target.isEmpty()||target==lastSourceTarget_)return;
    lastSourceTarget_=target;visualSourceTarget_=target;
    page_->runJavaScript("BookForge.selectSourceTarget(..."+args({target})+")",world);
}

void MainWindow::formatSource(){
    if(!sourceWritable_||busy_||!ready_||sourceType_!="application/xhtml+xml")return;
    const auto before=source_->toPlainText();const auto target=sourceElementAtCursor();const auto token=generation_;
    page_->runJavaScript("BookForge.formatSource(..."+args({before})+")",world,[g=QPointer<MainWindow>(this),token,before,target](const QVariant &v){
        if(!g||token!=g->generation_||g->source_->toPlainText()!=before)return;
        const auto result=v.toMap();if(!result.value("ok").toBool()){g->showError(result.value("error").toString());return;}
        const auto text=result.value("xml").toString();if(text==before)return;
        QTextCursor cursor(g->source_->document());cursor.beginEditBlock();cursor.select(QTextCursor::Document);cursor.insertText(text);cursor.endEditBlock();
        g->sourceMapText_.clear();g->sourceLocations_.clear();g->rebuildSourceMap();
        for(const auto &location:g->sourceLocations_)if(location.path==target.value("path").toList()&&location.tag==target.value("tag").toString()){cursor.setPosition(location.start);break;}
        g->source_->setTextCursor(cursor);g->source_->centerCursor();g->sourceStatus_->setText(g->tr("XHTML отформатирован. Изменения применяются автоматически."));
    });
}

void MainWindow::editTableWidth(){
    if(!ready_||busy_||sourceEditing_)return;const auto token=generation_;
    page_->runJavaScript("BookForge.tableWidth()",world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!g||token!=g->generation_||g->busy_)return;auto *self=g.data();const auto map=v.toMap();if(map.isEmpty())return;
        QDialog dlg(self);dlg.setWindowTitle(self->tr("Ширина таблицы"));auto *form=new QFormLayout(&dlg);
        auto *unit=new QComboBox(&dlg);unit->addItem(self->tr("Процент от страницы"),"%");unit->addItem(self->tr("Пиксели"),"px");unit->addItem(self->tr("Относительно шрифта"),"em");unit->addItem(self->tr("Автоматически"),"auto");
        auto *width=new QDoubleSpinBox(&dlg);width->setDecimals(1);width->setRange(0.1,4096);width->setValue(100);
        auto update=[=]{const auto u=unit->currentData().toString();width->setEnabled(u!="auto");width->setMaximum(u=="%"?100:4096);width->setSuffix(u=="auto"?QString():" "+u);};QObject::connect(unit,&QComboBox::currentIndexChanged,&dlg,[=](int){update();});
        const auto current=map.value("width").toString();const auto match=QRegularExpression(R"(^(\d+(?:\.\d+)?)(%|px|em)?$)").match(current);
        if(match.hasMatch()){const auto u=match.captured(2).isEmpty()?QString("px"):match.captured(2);unit->setCurrentIndex(qMax(0,unit->findData(u)));width->setValue(match.captured(1).toDouble());}else unit->setCurrentIndex(3);update();
        form->addRow(self->tr("Единицы"),unit);form->addRow(self->tr("Ширина"),width);
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dlg);form->addRow(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        if(dlg.exec()==QDialog::Accepted){const auto u=unit->currentData().toString();self->command("table:tableWidth",u=="auto"?u:QString::number(width->value(),'g',8)+u);}
    });
}

void MainWindow::validateBook(){
    if(!session_||busy_||sourceEditing_||rendererLost_)return;
    capture([this](bool ok){
        if(!ok)return;setBusy(true);
        try{
            QTemporaryDir tmp;if(!tmp.isValid())throw std::runtime_error("Cannot create validation snapshot");
            const auto path=tmp.filePath("validate.epub");if(drafts_.isEmpty()){if(!QFile::copy(snapshot_,path))throw std::runtime_error("Cannot copy EPUB");}else EpubArchive::save(snapshot_,path,drafts_);
            const auto issues=BookStructure::validate(path);setBusy(false);
            QDialog dlg(this);dlg.setWindowTitle(tr("Проверка EPUB"));dlg.resize(900,580);auto *layout=new QVBoxLayout(&dlg);int errors=0,warnings=0;for(const auto &i:issues)i.error?++errors:++warnings;
            auto *summary=new QLabel(tr("Встроенная проверка: ошибок %1, предупреждений %2").arg(errors).arg(warnings),&dlg);layout->addWidget(summary);
            auto *info=new QLabel(tr("Проверяются структура контейнера, манифест, порядок чтения, XHTML, ссылки и якоря. Для проверки полного стандарта используйте EPUBCheck."),&dlg);info->setWordWrap(true);layout->addWidget(info);
            auto *list=new QListWidget(&dlg);list->setObjectName("epubValidationIssues");list->setAlternatingRowColors(true);
            for(const auto &i:issues){auto *item=new QListWidgetItem((i.error?tr("Ошибка"):tr("Предупреждение"))+" • "+i.path+" — "+i.message,list);item->setData(Qt::UserRole,i.path);item->setToolTip(i.message);}
            if(issues.isEmpty())new QListWidgetItem(tr("Ошибок встроенной проверки не найдено."),list);
            layout->addWidget(list,2);auto *external=new QPushButton(tr("Запустить EPUBCheck (.jar)…"),&dlg);layout->addWidget(external);
            auto *output=new QPlainTextEdit(&dlg);output->setReadOnly(true);output->setPlaceholderText(tr("Здесь появится отчёт EPUBCheck (требуется Java и установленный EPUBCheck)."));layout->addWidget(output,1);
            auto *process=new QProcess(&dlg);process->setProcessChannelMode(QProcess::MergedChannels);
            connect(process,&QProcess::readyReadStandardOutput,&dlg,[=]{output->appendPlainText(QString::fromUtf8(process->readAllStandardOutput()));});
            connect(process,&QProcess::errorOccurred,&dlg,[=](QProcess::ProcessError){output->appendPlainText(process->errorString());external->setEnabled(true);});
            connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),&dlg,[=](int code,QProcess::ExitStatus){output->appendPlainText(tr("EPUBCheck завершён. Код: %1").arg(code));external->setEnabled(true);});
            connect(external,&QPushButton::clicked,&dlg,[&,process,external,output]{
                const auto jar=QFileDialog::getOpenFileName(&dlg,tr("Выберите epubcheck.jar"),QSettings().value("validation/epubcheckJar").toString(),tr("Java JAR (*.jar)"));if(jar.isEmpty())return;
                QSettings().setValue("validation/epubcheckJar",jar);output->clear();external->setEnabled(false);process->start("java",{"-jar",jar,path});
            });
            QString target;connect(list,&QListWidget::itemDoubleClicked,&dlg,[&](QListWidgetItem *item){const auto p=item->data(Qt::UserRole).toString();if(itemForEntry(p)){target=p;dlg.accept();}});
            auto *close=new QDialogButtonBox(QDialogButtonBox::Close,&dlg);layout->addWidget(close);connect(close,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
            dlg.exec();if(process->state()!=QProcess::NotRunning){process->kill();process->waitForFinished(3000);}if(!target.isEmpty())navigateTo(target,{});
        }catch(const std::exception &e){setBusy(false);showError(QString::fromUtf8(e.what()));}
    });
}
