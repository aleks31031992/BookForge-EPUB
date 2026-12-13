#include "main_window.h"
#include "../editor/book_page.h"
#include <QAction>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringDecoder>
#include <QVBoxLayout>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <algorithm>
#include <stdexcept>

namespace {
constexpr auto world=QWebEngineScript::ApplicationWorld;
QString scriptsFolder(){
    return QSettings().value("scripts/folder",QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("Scripts")).toString();
}
QString scriptText(const QByteArray &data){
    const auto enc=QStringConverter::encodingForData(data).value_or(QStringConverter::Utf8);
    QStringDecoder decoder(enc);const QString unicode=decoder.decode(data);
    if(!decoder.hasError()&&!unicode.contains(QChar(0)))return unicode;
    if(enc!=QStringConverter::Utf8||data.contains('\0'))throw std::runtime_error("Invalid script encoding");
    // Older Russian FBE script collections commonly use Windows-1251.
    const QString upper=QString::fromUtf8("ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—\uFFFD™љ›њќћџ"
                                          " ЎўЈ¤Ґ¦§Ё©Є«¬\u00AD®Ї°±Ііґµ¶·ё№є»јЅѕї");
    QString out;out.reserve(data.size());
    for(const unsigned char c:data){
        if(c<128)out+=QChar(ushort(c));else if(c<192)out+=upper.at(c-128);else out+=QChar(ushort(0x0410+c-192));
    }
    if(out.contains(QChar(0xfffd)))throw std::runtime_error("Unsupported script encoding; save as UTF-8");
    return out;
}
QString call(const QString &function,const QString &arg){
    return "BookForge."+function+"(..."+QString::fromUtf8(QJsonDocument(QJsonArray{arg}).toJson(QJsonDocument::Compact))+")";
}
}
void MainWindow::buildScriptsMenu(){
    auto *menu=menuBar()->addMenu(tr("Скрипты"));menu->setObjectName("scriptsMenu");
    auto *builtins=menu->addMenu(tr("Обработка текста"));
    auto *review=builtins->addAction(tr("Исправление разрывов абзацев — пошагово…"),this,&MainWindow::reviewParagraphs);
    review->setObjectName("reviewParagraphsAction");actions_["reviewParagraphs"]=review;
    auto *repair=builtins->addAction(tr("Соединить разрывы выделенных абзацев…"),this,[this]{
        if(!ready_||busy_||sourceEditing_)return;
        if(QMessageBox::question(this,tr("Исправление разрывов"),tr("Соединить соседние выделенные абзацы, если первый не оканчивается знаком конца предложения, а следующий начинается со строчной буквы? Проверьте результат; отмена Ctrl+Z."))==QMessageBox::Yes)command("repairParagraphs");
    });actions_["repairParagraphs"]=repair;
    builtins->addAction(tr("Преобразовать список / переносы в абзацы"),this,[this]{command("paragraphize");});
    menu->addSeparator();
    scriptLibrary_=menu->addMenu(tr("Библиотека скриптов"));scriptLibrary_->setObjectName("scriptLibrary");
    connect(scriptLibrary_,&QMenu::aboutToShow,this,&MainWindow::refreshScriptLibrary);
    menu->addAction(tr("Подключить папку скриптов…"),this,[this]{
        const auto path=QFileDialog::getExistingDirectory(this,tr("Папка Scripts (в том числе коллекция FBE)"),scriptsFolder());
        if(path.isEmpty())return;
        QSettings().setValue("scripts/folder",QDir(path).absolutePath());refreshScriptLibrary();
        statusBar()->showMessage(tr("Папка скриптов подключена: %1").arg(path),5000);
    });
    menu->addAction(tr("Открыть папку скриптов"),this,[this]{
        const auto path=scriptsFolder();if(QDir().mkpath(path))QDesktopServices::openUrl(QUrl::fromLocalFile(path));else showError(tr("Не удалось открыть папку."));
    });
    menu->addAction(tr("Обновить библиотеку"),this,&MainWindow::refreshScriptLibrary);
    auto *run=menu->addAction(tr("Выполнить файл JavaScript…"),this,[this]{
        if(!ready_||busy_||sourceEditing_)return;
        const auto path=QFileDialog::getOpenFileName(this,tr("Выберите доверенный скрипт"),scriptsFolder(),tr("JavaScript (*.js)"));
        if(!path.isEmpty())runScriptFile(path);
    });actions_["runLocalScript"]=run;
}
void MainWindow::refreshScriptLibrary(){
    if(!scriptLibrary_)return;scriptLibrary_->clear();
    int scanned=0,shown=0;constexpr int limit=2500;
    const bool usable=ready_&&!busy_&&!sourceEditing_&&!rendererLost_;
    std::function<void(QMenu*,const QDir&,int)> scan=[&](QMenu *target,const QDir &dir,int depth){
        if(depth>12||scanned>=limit)return;
        for(const auto &entry:dir.entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::DirsFirst|QDir::Name|QDir::IgnoreCase)){
            if(++scanned>limit)break;
            if(entry.isDir()){
                auto *sub=new QMenu(entry.fileName(),target);scan(sub,QDir(entry.absoluteFilePath()),depth+1);
                if(sub->isEmpty())delete sub;else target->addMenu(sub);
            }else if(entry.suffix().compare("js",Qt::CaseInsensitive)==0){
                ++shown;const auto path=entry.absoluteFilePath();
                auto *action=target->addAction(entry.completeBaseName(),this,[this,path]{runScriptFile(path);});
                action->setEnabled(usable);action->setToolTip(path);
            }
        }
    };
    scan(scriptLibrary_,QDir(scriptsFolder()),0);
    if(!shown)scriptLibrary_->addAction(tr("Нет скриптов — подключите папку"))->setEnabled(false);
    if(scanned>=limit)scriptLibrary_->addAction(tr("Достигнут предел сканирования библиотеки"))->setEnabled(false);
}
void MainWindow::runScriptFile(const QString &path){
    if(!ready_||busy_||sourceEditing_||rendererLost_)return;
    QFile file(path);if(!file.open(QIODevice::ReadOnly)||file.size()>1024*1024){showError(tr("Не удалось прочитать скрипт (до 1 МБ)."));return;}
    QString source;try{const auto bytes=file.read(1024*1024+1);if(bytes.size()>1024*1024)throw std::runtime_error("Script exceeds 1 MiB");source=scriptText(bytes);}catch(const std::exception &e){showError(QString::fromUtf8(e.what()));return;}
    const auto name=QFileInfo(path).fileName();
    if(QMessageBox::question(this,tr("Запуск локального скрипта"),tr("Запустить «%1»?\n\nСкрипт может изменять XHTML текущей главы. Используйте только доверенные файлы. API старого FBE поддерживается частично.").arg(name))!=QMessageBox::Yes)return;
    if(!ready_||busy_||sourceEditing_)return;
    const auto token=generation_;
    page_->runJavaScript(call("runScript",source),world,[g=QPointer<MainWindow>(this),token,name](const QVariant &v){
        if(!g||token!=g->generation_)return;
        const auto m=v.toMap();if(!m.value("ok").toBool()){g->showError(g->tr("Скрипт «%1» не завершён: %2").arg(name,m.value("error").toString()));}
        else g->statusBar()->showMessage(m.value("status").toString().isEmpty()?g->tr("Скрипт «%1» завершён. Ctrl+Z — отмена.").arg(name):m.value("status").toString(),7000);
        g->pollState();
    });
}
void MainWindow::reviewParagraphs(){
    if(!ready_||busy_||sourceEditing_||rendererLost_)return;
    const auto token=generation_;
    page_->runJavaScript(call("reviewParagraphs","start"),world,[g=QPointer<MainWindow>(this),token](const QVariant &v){
        if(!g||token!=g->generation_||!g->ready_||g->busy_||g->sourceEditing_)return;
        const auto initial=v.toMap();
        if(!initial.value("ok").toBool()){g->showError(g->tr("Не удалось начать проверку абзацев."));return;}
        if(initial.value("done").toBool()){QMessageBox::information(g.data(),g->tr("Исправление разрывов"),g->tr("Подходящих разрывов не найдено."));return;}
        auto *dlg=new QDialog(g.data());dlg->setAttribute(Qt::WA_DeleteOnClose);dlg->setWindowModality(Qt::WindowModal);dlg->setWindowTitle(g->tr("Исправление разрывов абзацев"));dlg->setObjectName("paragraphReview");dlg->resize(650,420);
        auto *layout=new QVBoxLayout(dlg);auto *label=new QLabel(dlg);label->setWordWrap(true);layout->addWidget(label);
        auto *first=new QPlainTextEdit(dlg),*second=new QPlainTextEdit(dlg);first->setReadOnly(true);second->setReadOnly(true);
        layout->addWidget(new QLabel(g->tr("Первый абзац"),dlg));layout->addWidget(first);
        layout->addWidget(new QLabel(g->tr("Следующий абзац"),dlg));layout->addWidget(second);
        auto *row=new QHBoxLayout;layout->addLayout(row);
        auto *previous=new QPushButton(g->tr("← Назад"),dlg),*next=new QPushButton(g->tr("Пропустить →"),dlg),*join=new QPushButton(g->tr("Соединить"),dlg),*all=new QPushButton(g->tr("Соединить все"),dlg),*stop=new QPushButton(g->tr("Остановить"),dlg);
        const QList<QPushButton*> buttons{previous,next,join,all,stop};for(auto *b:buttons)row->addWidget(b);
        auto display=[label,first,second,previous,next,join,all,stop,g](const QVariantMap &m){
            const int count=m.value("count").toInt();
            if(!m.value("ok").toBool()||m.value("done").toBool()){
                label->setText(m.value("ok").toBool()?g->tr("Проверка завершена. Соединено абзацев: %1.").arg(count):g->tr("Проверка прервана."));
                first->clear();second->clear();for(auto *b:{previous,next,join,all})b->setEnabled(false);stop->setEnabled(true);stop->setText(g->tr("Закрыть"));stop->setProperty("completed",true);return;
            }
            label->setText(g->tr("Кандидат %1 из %2 • исправлено: %3").arg(m.value("index").toInt()).arg(m.value("remaining").toInt()).arg(count));
            first->setPlainText(m.value("first").toString());second->setPlainText(m.value("second").toString());
            previous->setEnabled(m.value("previous").toBool());for(auto *b:{next,join,all,stop})b->setEnabled(true);
        };
        auto send=[g,token,d=QPointer<QDialog>(dlg),buttons,display](const QString &op){
            if(!g||!d||token!=g->generation_)return;
            for(auto *b:buttons)b->setEnabled(false);
            g->page_->runJavaScript(call("reviewParagraphs",op),world,[g,token,d,display](const QVariant &answer){
                if(!g||!d)return;if(token!=g->generation_){d->close();return;}
                display(answer.toMap());g->pollState();
            });
        };
        connect(previous,&QPushButton::clicked,dlg,[send]{send("previous");});
        connect(next,&QPushButton::clicked,dlg,[send]{send("next");});
        connect(join,&QPushButton::clicked,dlg,[send]{send("join");});
        connect(all,&QPushButton::clicked,dlg,[send,g]{if(g&&QMessageBox::question(g.data(),g->tr("Соединить все"),g->tr("Исправить все найденные разрывы? Проверьте изменения после завершения."))==QMessageBox::Yes)send("all");});
        connect(stop,&QPushButton::clicked,dlg,[send,dlg,stop]{if(stop->property("completed").toBool())dlg->accept();else send("stop");});
        connect(dlg,&QDialog::finished,g.data(),[g,token,stop](int){if(g&&token==g->generation_&&!stop->property("completed").toBool())g->page_->runJavaScript(call("reviewParagraphs","stop"),world);});
        display(initial);dlg->show();
    });
}
