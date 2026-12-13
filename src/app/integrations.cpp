#include "main_window.h"
#include "../editor/book_page.h"
#include <vector>

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QComboBox>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QSet>
#include <QMap>
#include <QUrl>
#include <QStringConverter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QStatusBar>
#include <QDir>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QPointer>
#include <QTemporaryFile>
#include <QTimer>
#include <QWebEngineView>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineDownloadRequest>
#include <QWebEnginePermission>
#include <hunspell/hunspell.h>
#include <algorithm>
#include <memory>
#include <stdexcept>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
struct Dictionary {
    Hunhandle *handle=nullptr;
    QByteArray encoding;
    ~Dictionary(){if(handle)Hunspell_destroy(handle);}
    Dictionary()=default;
    Dictionary(const Dictionary&)=delete;
    Dictionary& operator=(const Dictionary&)=delete;
    QByteArray encode(const QString &word) const {
        if(auto codec=QStringConverter::encodingForName(encoding.constData())){QStringEncoder encoder(*codec);QByteArray bytes=encoder.encode(word);if(!encoder.hasError())return bytes;}
#ifdef Q_OS_WIN
        const auto name=encoding.toUpper();int cp=0;
        if(name=="KOI8-R")cp=20866;else if(name=="KOI8-U")cp=21866;else if(name.startsWith("WINDOWS-"))cp=name.mid(8).toInt();else if(name.startsWith("CP"))cp=name.mid(2).toInt();else if(name.startsWith("ISO8859-"))cp=28590+name.mid(8).toInt();else if(name.startsWith("ISO-8859-"))cp=28590+name.mid(9).toInt();
        if(cp>0){BOOL replaced=FALSE;int n=WideCharToMultiByte(cp,0,reinterpret_cast<LPCWCH>(word.utf16()),int(word.size()),nullptr,0,nullptr,&replaced);if(n>0&&!replaced){QByteArray out(n,0);WideCharToMultiByte(cp,0,reinterpret_cast<LPCWCH>(word.utf16()),int(word.size()),out.data(),n,nullptr,&replaced);if(!replaced)return out;}}
#endif
        return {};
    }
    QString decode(const QByteArray &bytes) const {
        if(auto codec=QStringConverter::encodingForName(encoding.constData())){QStringDecoder decoder(*codec);return decoder.decode(bytes);}
#ifdef Q_OS_WIN
        const auto name=encoding.toUpper();int cp=0;
        if(name=="KOI8-R")cp=20866;else if(name=="KOI8-U")cp=21866;else if(name.startsWith("WINDOWS-"))cp=name.mid(8).toInt();else if(name.startsWith("CP"))cp=name.mid(2).toInt();else if(name.startsWith("ISO8859-"))cp=28590+name.mid(8).toInt();else if(name.startsWith("ISO-8859-"))cp=28590+name.mid(9).toInt();
        if(cp>0){int n=MultiByteToWideChar(cp,0,bytes.constData(),int(bytes.size()),nullptr,0);if(n>0){QString out(n,QChar(0));MultiByteToWideChar(cp,0,bytes.constData(),int(bytes.size()),reinterpret_cast<LPWSTR>(out.data()),n);return out;}}
#endif
        return {};
    }
};
struct Occurrence {QString path; BookTools::Match match;};
class KindlePage final : public QWebEnginePage {
public:
    KindlePage(QWebEngineProfile *profile,QObject *parent,QString file):QWebEnginePage(profile,parent),file_(std::move(file)){}
protected:
    QStringList chooseFiles(FileSelectionMode mode,const QStringList &oldFiles,const QStringList &acceptedMimeTypes) override {
        // User has explicitly clicked the file input on Amazon's upload page.
        const auto u=url();
        if(u.scheme()=="https"&&u.host()=="www.amazon.com"&&u.path().startsWith("/sendtokindle")&&(mode==FileSelectOpen||mode==FileSelectOpenMultiple))
            return {file_};
        Q_UNUSED(oldFiles);Q_UNUSED(acceptedMimeTypes);return {};
    }
private:
    QString file_;
};
QStringList readWords(const QString &path){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>32*1024*1024)throw std::runtime_error("Не удалось прочитать словарь / список слов.");
    const auto data=f.readAll();QStringDecoder decoder(QStringConverter::encodingForData(data).value_or(QStringConverter::Utf8));QString text=decoder.decode(data);
    if(decoder.hasError())throw std::runtime_error("Список слов должен быть в UTF-8 или UTF-16. Экспортируйте словарь в текст.");
    QStringList out;for(auto line:text.split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts)){line=line.trimmed();if(!line.isEmpty()&&!line.startsWith('#')&&!line.contains(QRegularExpression("\\s")))out.append(line.toCaseFolded());}return out;
}
}
void MainWindow::spellCheck(){
    if(!session_||busy_||sourceEditing_)return;
    capture([this](bool ok){
        if(!ok)return;
        QSettings settings;QStringList dictionaries=settings.value("spelling/dictionaries").toStringList();
        auto customList=settings.value("spelling/custom").toStringList();QSet<QString> custom(customList.begin(),customList.end()),ignored;
        std::vector<std::unique_ptr<Dictionary>> engines;
        QHash<QString,bool> known;QMap<QString,QList<Occurrence>> problems;
        QDialog dlg(this);dlg.setWindowTitle(tr("Проверка орфографии"));dlg.resize(780,600);auto *layout=new QVBoxLayout(&dlg);
        auto *dictionaryLabel=new QLabel(&dlg);dictionaryLabel->setWordWrap(true);layout->addWidget(dictionaryLabel);
        auto *db=new QHBoxLayout;auto *addDict=new QPushButton(tr("Подключить Hunspell (.aff/.dic)"),&dlg),*addWords=new QPushButton(tr("Импорт списка слов…"),&dlg),*clearDict=new QPushButton(tr("Отключить словари"),&dlg);db->addWidget(addDict);db->addWidget(addWords);db->addWidget(clearDict);layout->addLayout(db);
        auto *form=new QFormLayout;auto *scope=new QComboBox(&dlg);scope->addItems({tr("Текущий XHTML"),tr("Вся книга")});form->addRow(tr("Область"),scope);layout->addLayout(form);
        auto *scan=new QPushButton(tr("Проверить"),&dlg);layout->addWidget(scan);
        auto *status=new QLabel(tr("Подключите словари нужных языков."),&dlg);status->setWordWrap(true);layout->addWidget(status);
        auto *errors=new QListWidget(&dlg);layout->addWidget(errors,1);auto *context=new QLabel(&dlg);context->setWordWrap(true);context->setTextFormat(Qt::PlainText);layout->addWidget(context);
        auto *replacement=new QComboBox(&dlg);replacement->setEditable(true);form=new QFormLayout;form->addRow(tr("Вариант замены"),replacement);layout->addLayout(form);
        auto *row=new QHBoxLayout;auto *one=new QPushButton(tr("Заменить одно"),&dlg),*all=new QPushButton(tr("Заменить все"),&dlg),*ignore=new QPushButton(tr("Пропустить"),&dlg),*learn=new QPushButton(tr("В мой словарь"),&dlg);
        for(auto *b:{one,all,ignore,learn})row->addWidget(b);layout->addLayout(row);
        auto *close=new QDialogButtonBox(QDialogButtonBox::Close,&dlg);layout->addWidget(close);connect(close,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        auto load=[&]{
            engines.clear();known.clear();QStringList names,failed;
            for(const auto &aff:dictionaries){const auto dic=QFileInfo(aff).dir().filePath(QFileInfo(aff).completeBaseName()+".dic");
                if(!QFileInfo::exists(aff)||!QFileInfo::exists(dic)){failed.append(aff);continue;}
                auto d=std::make_unique<Dictionary>();d->handle=Hunspell_create(QFile::encodeName(aff).constData(),QFile::encodeName(dic).constData());
                if(!d->handle){failed.append(aff);continue;}
                d->encoding=Hunspell_get_dic_encoding(d->handle);if(d->encode("test").isEmpty()){failed.append(aff);continue;}
                names.append(QFileInfo(aff).completeBaseName());engines.push_back(std::move(d));
            }
            dictionaryLabel->setText(tr("Словари: %1 • пользовательских слов: %2").arg(names.join(", ").isEmpty()?tr("не подключены"):names.join(", ")).arg(custom.size()));
            if(!failed.isEmpty())status->setText(tr("Не удалось загрузить: %1").arg(failed.join(", ")));
        };
        auto selected=[&]()->QString{return errors->currentItem()?errors->currentItem()->data(Qt::UserRole).toString():QString();};
        auto display=[&]{
            errors->clear();
            for(auto it=problems.cbegin();it!=problems.cend();++it){auto *item=new QListWidgetItem(it.key()+tr("  • %1").arg(it.value().size()),errors);item->setData(Qt::UserRole,it.key());}
            status->setText(tr("Неизвестных слов: %1. Проверьте медицинские термины перед заменой.").arg(problems.size()));if(errors->count())errors->setCurrentRow(0);else{context->clear();replacement->clear();}
        };
        auto scanBook=[&]{
            if(engines.empty()){status->setText(tr("Сначала подключите хотя бы один словарь Hunspell."));return;}
            QApplication::setOverrideCursor(Qt::WaitCursor);problems.clear();
            const QRegularExpression wordRx(R"([\p{L}\p{M}]+(?:[-’'][\p{L}\p{M}]+)*)",QRegularExpression::UseUnicodePropertiesOption);
            int skipped=0;
            for(const auto &r:book_.resources)if(r.editable()&&(scope->currentIndex()==1||r.archivePath==active_)){
                try{
                    const auto segments=BookTools::visualSegments(resourceBytes(r.archivePath));
                    for(int seg=0;seg<segments.size();++seg){const auto &text=segments[seg];auto it=wordRx.globalMatch(text);
                        while(it.hasNext()){auto m=it.next();const auto w=m.captured(),fold=w.toCaseFolded();
                            if(w.size()<2||custom.contains(fold)||ignored.contains(fold))continue;
                            if(!known.contains(w)){bool accepted=false;for(const auto &d:engines){auto bytes=d->encode(w);if(!bytes.isEmpty()&&Hunspell_spell(d->handle,bytes.constData())){accepted=true;break;}}known[w]=accepted;}
                            if(!known.value(w)){const int offset=m.capturedStart();problems[w].append({r.archivePath,{seg,offset,int(m.capturedLength()),w,text.mid(qMax(0,offset-50),int(w.size())+100),{}}});}
                        }
                    }
                }catch(...){++skipped;}
            }
            QApplication::restoreOverrideCursor();display();if(skipped)status->setText(status->text()+tr(" Пропущено некорректных файлов: %1.").arg(skipped));
        };
        connect(errors,&QListWidget::currentRowChanged,&dlg,[&](int){
            const auto w=selected();replacement->clear();context->clear();if(w.isEmpty()||!problems.contains(w))return;
            const auto occ=problems.value(w).first();context->setText(QFileInfo(occ.path).fileName()+" • "+occ.match.excerpt);
            QStringList suggestions;for(const auto &d:engines){const auto bytes=d->encode(w);if(bytes.isEmpty())continue;char **list=nullptr;const int n=Hunspell_suggest(d->handle,&list,bytes.constData());
                for(int i=0;i<n;++i){const auto suggestion=d->decode(list[i]);if(!suggestion.isEmpty())suggestions.append(suggestion);}if(list)Hunspell_free_list(d->handle,&list,n);
            }
            suggestions.removeDuplicates();replacement->addItems(suggestions);if(suggestions.isEmpty())replacement->setEditText(w);
        });
        connect(addDict,&QPushButton::clicked,&dlg,[&]{auto path=QFileDialog::getOpenFileName(&dlg,tr("Правила Hunspell (рядом нужен одноимённый .dic)"),{},tr("Hunspell (*.aff)"));if(path.isEmpty())return;if(!dictionaries.contains(path))dictionaries.append(path);settings.setValue("spelling/dictionaries",dictionaries);load();});
        connect(addWords,&QPushButton::clicked,&dlg,[&]{const auto path=QFileDialog::getOpenFileName(&dlg,tr("Импорт словаря Word / собственного списка"),{},tr("Текстовые словари (*.dic *.txt);;Все файлы (*)"));if(path.isEmpty())return;try{for(const auto &w:readWords(path))custom.insert(w);settings.setValue("spelling/custom",QStringList(custom.values()));load();}catch(const std::exception &e){QMessageBox::warning(&dlg,tr("Словарь"),QString::fromUtf8(e.what()));}});
        connect(clearDict,&QPushButton::clicked,&dlg,[&]{dictionaries.clear();settings.setValue("spelling/dictionaries",dictionaries);load();problems.clear();display();});
        connect(scan,&QPushButton::clicked,&dlg,scanBook);
        connect(ignore,&QPushButton::clicked,&dlg,[&]{const auto w=selected();if(w.isEmpty())return;ignored.insert(w.toCaseFolded());problems.remove(w);display();});
        connect(learn,&QPushButton::clicked,&dlg,[&]{const auto w=selected();if(w.isEmpty())return;custom.insert(w.toCaseFolded());settings.setValue("spelling/custom",QStringList(custom.values()));problems.remove(w);display();});
        bool changed=false;
        auto replace=[&](bool every){
            const auto w=selected(),value=replacement->currentText();if(w.isEmpty()||value.isEmpty()||value==w)return;
            auto occurrences=problems.value(w);if(!every)occurrences=occurrences.mid(0,1);
            QHash<QString,QList<BookTools::Match>> grouped;for(auto occ:occurrences){occ.match.replacement=value;grouped[occ.path].append(occ.match);}
            QHash<QString,QByteArray> staged;try{for(auto it=grouped.cbegin();it!=grouped.cend();++it)staged[it.key()]=BookTools::replaceVisual(resourceBytes(it.key()),it.value());}
            catch(const std::exception &e){QMessageBox::warning(&dlg,tr("Орфография"),QString::fromUtf8(e.what()));return;}
            for(auto it=staged.cbegin();it!=staged.cend();++it){drafts_[it.key()]=it.value();handler_->setDraft(it.key(),it.value());}
            changed=true;unsaved_=true;scanBook();
        };
        connect(one,&QPushButton::clicked,&dlg,[&]{replace(false);});connect(all,&QPushButton::clicked,&dlg,[&]{replace(true);});
        if(active_.isEmpty())scope->setCurrentIndex(1);
        load();dlg.exec();if(changed){resetSearch();loadResource(currentItem_);}
    });
}
void MainWindow::sendToKindle(){
    if(!session_||busy_||sourceEditing_)return;
    // Export a verified version, not the original or an uncommitted editor buffer.
    saveBook(false,[this](bool saved){
        if(!saved)return;const auto path=savePath_;
        if(QFileInfo(path).size()>200LL*1024*1024){showError(tr("Amazon Send to Kindle принимает файлы до 200 МБ."));return;}
        QDialog dlg(this);dlg.setWindowTitle(tr("Send to Kindle — Amazon"));dlg.resize(1020,760);
        auto *layout=new QVBoxLayout(&dlg);
        auto *hint=new QLabel(tr("Войдите на официальном сайте Amazon, нажмите выбор файла и подтвердите отправку. Книга сохранена: %1").arg(QFileInfo(path).fileName()),&dlg);hint->setWordWrap(true);layout->addWidget(hint);
        auto *row=new QHBoxLayout;auto *copy=new QPushButton(tr("Копировать путь EPUB"),&dlg),*browser=new QPushButton(tr("Открыть в браузере"),&dlg);row->addWidget(copy);row->addWidget(browser);layout->addLayout(row);
        connect(copy,&QPushButton::clicked,&dlg,[path]{QApplication::clipboard()->setText(QDir::toNativeSeparators(path));});
        connect(browser,&QPushButton::clicked,&dlg,[path]{QApplication::clipboard()->setText(QDir::toNativeSeparators(path));QDesktopServices::openUrl(QUrl("https://www.amazon.com/sendtokindle"));});
        // Dedicated persistent profile: never share cookies, scripts or the
        // bookforge scheme handler with a remote website.
        QWebEngineProfile amazon("BookForgeKindle",&dlg);
        auto *web=new QWebEngineView(&dlg);auto *amazonPage=new KindlePage(&amazon,web,path);web->setPage(amazonPage);
        amazonPage->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls,false);
        amazonPage->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls,false);
        amazonPage->settings()->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows,false);
        connect(&amazon,&QWebEngineProfile::downloadRequested,&dlg,[](QWebEngineDownloadRequest *request){request->cancel();});
        connect(amazonPage,&QWebEnginePage::permissionRequested,&dlg,[](QWebEnginePermission permission){permission.deny();});
        auto *address=new QLabel(&dlg);address->setTextFormat(Qt::PlainText);address->setWordWrap(true);layout->addWidget(address);
        connect(amazonPage,&QWebEnginePage::urlChanged,&dlg,[address](const QUrl &u){address->setText(u.scheme()+"://"+u.host()+u.path());});
        layout->addWidget(web,1);web->load(QUrl("https://www.amazon.com/sendtokindle"));
        dlg.exec();delete web;
    });
}
void MainWindow::downloadUpdate(const QUrl &url,const QByteArray &digest,qint64 size){
#ifndef Q_OS_WIN
    Q_UNUSED(url);Q_UNUSED(digest);Q_UNUSED(size);showError(tr("Встроенное обновление доступно для Windows x64."));return;
#else
    if(updateDownloading_||busy_||sourceEditing_||digest.size()!=32||size<=0||size>1024LL*1024*1024)return;
    const auto folder=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/updates";
    if(!QDir().mkpath(folder)){showError(tr("Не удалось создать папку обновлений."));return;}
    auto *file=new QTemporaryFile(folder+"/BookForge-XXXXXX.exe",this);
    if(!file->open()){delete file;showError(tr("Не удалось открыть файл обновления."));return;}
    auto hash=std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    auto *progress=new QProgressDialog(tr("Скачивание проверенного установщика…"),tr("Отмена"),0,100,this);progress->setWindowTitle(tr("Обновление BookForge"));progress->setAutoClose(false);progress->setAutoReset(false);progress->show();
    updateDownloading_=true;
    QNetworkRequest req(url);req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);req.setTransferTimeout(60000);
    req.setHeader(QNetworkRequest::UserAgentHeader,QString("BookForge-EPUB/%1").arg(BOOKFORGE_VERSION));auto *reply=updateNetwork_->get(req);
    auto written=std::make_shared<qint64>(0);
    auto consume=[reply,file,hash,written,size](){const auto data=reply->readAll();*written+=data.size();if(*written>size||file->write(data)!=data.size()){reply->abort();return;}hash->addData(data);};
    connect(reply,&QNetworkReply::readyRead,this,consume);
    connect(reply,&QNetworkReply::downloadProgress,this,[progress,size](qint64 bytes,qint64){progress->setValue(int(qMin<qint64>(100,bytes*100/size)));});
    connect(progress,&QProgressDialog::canceled,reply,&QNetworkReply::abort);
    connect(reply,&QNetworkReply::finished,this,[this,reply,file,hash,written,size,digest,progress,consume]{
        if(reply->error()==QNetworkReply::NoError)consume();const bool ok=reply->error()==QNetworkReply::NoError&&*written==size&&hash->result()==digest&&file->flush();
        reply->deleteLater();progress->hide();progress->deleteLater();updateDownloading_=false;
        if(!ok){file->deleteLater();statusBar()->showMessage(tr("Загрузка отменена или контрольная сумма не совпала."),8000);return;}
        const auto path=file->fileName();file->close();
        if(QMessageBox::question(this,tr("Установка обновления"),tr("Контрольная сумма SHA-256 совпала. Закрыть редактор и установить обновление? Несохранённые изменения можно сохранить."))!=QMessageBox::Yes){file->deleteLater();return;}
        if(busy_||sourceEditing_){file->deleteLater();showError(tr("Завершите редактирование кода перед обновлением."));return;}
        confirmLeave([this,file,path]{
            if(!QProcess::startDetached(path,QStringList{"/CLOSEAPPLICATIONS","/NORESTARTAPPLICATIONS"})){file->deleteLater();showError(tr("Не удалось запустить установщик."));return;}
            file->setAutoRemove(false);file->deleteLater();closing_=true;QTimer::singleShot(0,this,&QWidget::close);
        });
    });
#endif
}
