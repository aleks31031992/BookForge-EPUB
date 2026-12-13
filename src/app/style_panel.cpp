#include "style_panel.h"
#include <QComboBox>
#include <QCheckBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QTableWidget>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QColorDialog>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QFont>
#include <QFontDatabase>
#include <QFileInfo>
#include <QPalette>
#include <QRegularExpression>
#include <QAbstractItemView>
#include <exception>

namespace {
const QMap<QString,QString> labels{{"font-family","Семейство шрифтов"},{"font-size","Размер шрифта"},{"font-weight","Насыщенность"},{"font-style","Начертание"},{"text-align","Выравнивание"},{"text-decoration","Оформление текста"},{"line-height","Межстрочный интервал"},{"text-indent","Отступ первой строки"},{"color","Цвет текста"},{"background-color","Цвет фона"},{"margin","Внешний отступ"},{"margin-top","Отступ сверху"},{"margin-bottom","Отступ снизу"},{"margin-left","Отступ слева"},{"margin-right","Отступ справа"},{"padding","Внутренний отступ"},{"border","Рамка"},{"border-color","Цвет рамки"},{"border-width","Толщина рамки"},{"border-style","Тип рамки"},{"border-radius","Скругление рамки"},{"width","Ширина"},{"height","Высота"},{"display","Отображение"},{"vertical-align","Вертикальное выравнивание"},{"letter-spacing","Межбуквенный интервал"},{"word-spacing","Интервал между словами"},{"page-break-before","Разрыв страницы до"},{"break-after","Разрыв после"},{"list-style-type","Маркер списка"}};
QString propKey(const QString &s){for(auto it=labels.cbegin();it!=labels.cend();++it)if(s==it.value()+" ("+it.key()+")")return it.key();return s;}
QString displayProperty(const QString &s){return labels.contains(s)?labels.value(s)+" ("+s+")":s;}
QStringList values(const QString &name){
    if(name=="font-family"){QStringList fonts={"serif","sans-serif","Google Sans","monospace"};fonts.append(QFontDatabase::families());fonts.removeDuplicates();return fonts;}
    if(name=="font-size")return {"0.8em","1em","1.2em","1.5em","2em","12pt","16px"};
    if(name=="font-weight")return {"normal","bold","400","500","600","700"};
    if(name=="font-style")return {"normal","italic","oblique"};
    if(name=="text-align")return {"left","center","right","justify","start","end"};
    if(name=="text-decoration")return {"none","underline","line-through","overline"};
    if(name=="line-height")return {"normal","1","1.2","1.4","1.5","2"};
    if(name=="display")return {"block","inline","inline-block","none","table"};
    if(name=="vertical-align")return {"top","middle","bottom","baseline","sub","super"};
    if(name=="border")return {"none","1px solid #888","1px dashed #888"};
    if(name=="color"||name=="background-color")return {"#000000","#ffffff","#345678","transparent"};
    return {"0","0.5em","1em","1.5em","2em","10px","100%"};
}
}
StylePanel::StylePanel(Apply apply,ApplyGlobal global,QWidget *parent):QWidget(parent),apply_(std::move(apply)),global_(std::move(global)){
    auto *layout=new QVBoxLayout(this);layout->setContentsMargins(8,8,8,8);
    auto *form=new QFormLayout;
    filesBox_=new QComboBox(this);filesBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);filesBox_->setMinimumContentsLength(18);
    rulesBox_=new QComboBox(this);rulesBox_->setObjectName("cssRulesBox");rulesBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);rulesBox_->setMinimumContentsLength(18);
    selector_=new QLineEdit(this);selector_->setObjectName("cssSelector");selector_->setPlaceholderText("p.note, h1, .chapter");
    form->addRow(tr("Таблица CSS"),filesBox_);form->addRow(tr("Правило"),rulesBox_);form->addRow(tr("Селектор"),selector_);layout->addLayout(form);
    auto *ruleButtons=new QHBoxLayout;auto *addRule=new QPushButton(tr("+ Правило"),this);deleteButton_=new QPushButton(tr("Удалить правило"),this);
    auto *named=new QPushButton(tr("+ Свой стиль"),this);ruleButtons->addWidget(named);ruleButtons->addWidget(addRule);ruleButtons->addWidget(deleteButton_);layout->addLayout(ruleButtons);
    table_=new QTableWidget(0,2,this);table_->setObjectName("cssProperties");table_->setHorizontalHeaderLabels({tr("Свойство"),tr("Значение")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);table_->verticalHeader()->hide();table_->setSelectionBehavior(QAbstractItemView::SelectRows);table_->setAlternatingRowColors(true);
    layout->addWidget(table_,1);
    property_=new QComboBox(this);property_->setEditable(true);for(const auto &key:QStringList{"font-family","font-size","font-weight","font-style","text-align","text-decoration","line-height","text-indent","color","background-color","margin","margin-top","margin-bottom","margin-left","margin-right","padding","border","border-color","border-width","border-style","border-radius","width","height","display","vertical-align","letter-spacing","word-spacing","page-break-before","break-after","list-style-type"})property_->addItem(displayProperty(key));
    value_=new QComboBox(this);value_->setEditable(true);value_->setMinimumContentsLength(12);
    auto *picker=new QFormLayout;picker->addRow(tr("Свойство"),property_);picker->addRow(tr("Значение"),value_);layout->addLayout(picker);
    auto fillValues=[this](const QString &p){value_->clear();value_->addItems(values(propKey(p)));};
    connect(property_,&QComboBox::currentTextChanged,this,fillValues);fillValues(property_->currentText());
    auto *propButtons=new QHBoxLayout;auto *set=new QPushButton(tr("Добавить / изменить"),this);auto *color=new QPushButton(tr("Цвет…"),this);auto *remove=new QPushButton(tr("Удалить"),this);
    propButtons->addWidget(set);propButtons->addWidget(color);propButtons->addWidget(remove);layout->addLayout(propButtons);
    hint_=new QLabel(this);hint_->setWordWrap(true);hint_->setTextFormat(Qt::PlainText);layout->addWidget(hint_);
    sample_=new QLabel(tr("Пример текста • BookForge EPUB\nH₂O — заголовки и абзацы"),this);sample_->setMinimumHeight(85);sample_->setWordWrap(true);sample_->setAutoFillBackground(true);sample_->setMargin(10);sample_->setFrameShape(QFrame::StyledPanel);layout->addWidget(sample_);
    wholeBook_=new QCheckBox(tr("Распространить правило на всю книгу"),this);wholeBook_->setChecked(true);layout->addWidget(wholeBook_);
    applyButton_=new QPushButton(tr("Применить правило"),this);applyButton_->setObjectName("applyCssRule");layout->addWidget(applyButton_);
    connect(filesBox_,&QComboBox::activated,this,[this](int i){if(i==fileIndex_)return;if(!confirmDiscard()){QSignalBlocker b(filesBox_);filesBox_->setCurrentIndex(fileIndex_);return;}loadFile(i);});
    connect(rulesBox_,&QComboBox::activated,this,[this](int i){if(i==ruleIndex_&&!newRule_)return;if(!confirmDiscard()){QSignalBlocker b(rulesBox_);rulesBox_->setCurrentIndex(ruleIndex_);return;}loadRule(i);});
    connect(selector_,&QLineEdit::textEdited,this,[this]{edited();});
    connect(table_,&QTableWidget::cellChanged,this,[this]{edited();});
    connect(table_,&QTableWidget::cellClicked,this,[this](int row,int){if(table_->item(row,0)&&table_->item(row,1)){property_->setCurrentText(table_->item(row,0)->text());value_->setCurrentText(table_->item(row,1)->text());}});
    connect(set,&QPushButton::clicked,this,[this]{if(selector_->isEnabled())addProperty(property_->currentText(),value_->currentText());});
    connect(color,&QPushButton::clicked,this,[this]{if(!selector_->isEnabled())return;auto c=QColorDialog::getColor(QColor(value_->currentText()),this,tr("Цвет CSS"));if(c.isValid()){if(!propKey(property_->currentText()).contains("color"))property_->setCurrentText(displayProperty("color"));value_->setCurrentText(c.name());addProperty(property_->currentText(),c.name());}});
    connect(remove,&QPushButton::clicked,this,[this]{if(table_->isEnabled()&&table_->currentRow()>=0){table_->removeRow(table_->currentRow());edited();}});
    connect(addRule,&QPushButton::clicked,this,[this]{if(path_.isEmpty()||!confirmDiscard())return;newRule_=true;ruleIndex_=-1;{QSignalBlocker b(rulesBox_);rulesBox_->setCurrentIndex(-1);}selector_->setEnabled(true);table_->setEnabled(true);selector_->clear();setProperties({});hint_->setText(tr("Новое правило. Укажите селектор и свойства."));deleteButton_->setEnabled(false);edited();selector_->setFocus();});
    connect(named,&QPushButton::clicked,this,[this,addRule]{
        bool ok=false;const auto name=QInputDialog::getText(this,tr("Собственный стиль"),tr("Имя класса (без пробелов), например picture-caption:"),QLineEdit::Normal,{},&ok).trimmed();
        if(!ok)return;if(!QRegularExpression("^[\\p{L}_][\\p{L}\\p{N}_-]*$").match(name).hasMatch()){QMessageBox::warning(this,tr("CSS"),tr("Недопустимое имя класса."));return;}
        addRule->click();if(newRule_){selector_->setText("."+name);edited();}
    });
    connect(deleteButton_,&QPushButton::clicked,this,[this]{if(QMessageBox::question(this,tr("Удаление CSS"),tr("Удалить выбранное правило?"))==QMessageBox::Yes)applyRule(true);});
    connect(applyButton_,&QPushButton::clicked,this,[this]{applyRule();});
}
bool StylePanel::confirmDiscard(){
    if(!dirty_)return true;
    if(QMessageBox::question(this,tr("Неприменённый стиль"),tr("Отменить изменения текущего правила?"))!=QMessageBox::Yes)return false;
    dirty_=false;return true;
}
void StylePanel::setFiles(const QMap<QString,QString>& files){
    const auto oldPath=path_;const auto oldSelector=selector_->text();const int oldIndex=ruleIndex_;files_=files;dirty_=false;
    QSignalBlocker blocker(filesBox_);filesBox_->clear();filesBox_->addItems(files_.keys());
    int i=filesBox_->findText(oldPath);if(i<0&&filesBox_->count())i=0;
    filesBox_->setCurrentIndex(i);loadFile(i);
    const int r=path_==oldPath&&oldIndex>=0&&oldIndex<rules_.size()&&rules_.at(oldIndex).selector==oldSelector?oldIndex:rulesBox_->findText(oldSelector);
    if(r>=0){rulesBox_->setCurrentIndex(r);loadRule(r);}
}
void StylePanel::selectFile(const QString &path){const int i=filesBox_->findText(path);if(i>=0){filesBox_->setCurrentIndex(i);loadFile(i);}}
void StylePanel::selectRule(const QString &selector){const int i=rulesBox_->findText(selector);if(i>=0){rulesBox_->setCurrentIndex(i);loadRule(i);}}
bool StylePanel::editRuleAt(const QString &path,int index){
    const int file=filesBox_->findText(path);
    if(file<0||!confirmDiscard())return false;
    selectFile(path);
    if(index<0||index>=rules_.size()||!rules_[index].editable)return false;
    rulesBox_->setCurrentIndex(index);loadRule(index);
    // Contextual editing modifies the original shared rule in place; do not
    // silently create a separate !important override in the global stylesheet.
    wholeBook_->setChecked(false);
    selector_->setFocus();return true;
}
void StylePanel::loadFile(int index){
    fileIndex_=index;path_=index>=0?filesBox_->itemText(index):QString();css_=files_.value(path_);rules_.clear();
    QSignalBlocker blocker(rulesBox_);rulesBox_->clear();
    try{if(!path_.isEmpty())rules_=BookTools::cssRules(css_);for(const auto &r:rules_)rulesBox_->addItem(r.selector);rulesBox_->setCurrentIndex(rules_.isEmpty()?-1:0);loadRule(rules_.isEmpty()?-1:0);}
    catch(const std::exception &e){loadRule(-1);hint_->setText(QString::fromUtf8(e.what())+tr(" — используйте редактор кода."));}
}
void StylePanel::loadRule(int index){
    updating_=true;ruleIndex_=index;newRule_=false;dirty_=false;
    const bool valid=index>=0&&index<rules_.size(),editable=valid&&rules_[index].editable;
    selector_->setText(valid?rules_[index].selector:QString());selector_->setEnabled(editable);table_->setEnabled(editable);
    setProperties(editable?BookTools::cssProperties(css_.mid(rules_[index].open+1,rules_[index].close-rules_[index].open-1)):QList<BookTools::CssProperty>{});
    deleteButton_->setEnabled(valid);applyButton_->setEnabled(false);
    hint_->setText(path_.isEmpty()?tr("В книге нет CSS-файлов."):!valid?tr("Выберите правило или создайте новое."):editable?tr("Изменяйте свойства и нажмите «Применить». Остальные правила сохраняются."):tr("Сложное правило: редактируйте в коде, чтобы сохранить вложенную структуру."));
    updating_=false;preview();
}
void StylePanel::setProperties(const QList<BookTools::CssProperty>& props){
    QSignalBlocker b(table_);table_->setRowCount(0);
    for(const auto &p:props){int i=table_->rowCount();table_->insertRow(i);table_->setItem(i,0,new QTableWidgetItem(displayProperty(p.name)));table_->setItem(i,1,new QTableWidgetItem(p.value));}
}
QList<BookTools::CssProperty> StylePanel::properties()const{
    QList<BookTools::CssProperty> out;for(int i=0;i<table_->rowCount();++i)if(table_->item(i,0)&&table_->item(i,1))out.append({propKey(table_->item(i,0)->text()),table_->item(i,1)->text()});return out;
}
void StylePanel::addProperty(const QString &display,const QString &value){
    const auto name=propKey(display);
    if(name.trimmed().isEmpty()||value.trimmed().isEmpty())return;
    auto props=properties();int at=-1;for(int i=0;i<props.size();++i)if(props[i].name.compare(name,Qt::CaseInsensitive)==0)at=i;
    if(at<0)props.append({name,value});else props[at].value=value;
    setProperties(props);edited();
}
void StylePanel::edited(){if(updating_)return;dirty_=true;applyButton_->setEnabled(selector_->isEnabled());preview();}
void StylePanel::applyRule(bool remove){
    if(path_.isEmpty())return;
    try{
        if(wholeBook_->isChecked()&&!remove){auto props=properties();BookTools::newCssRule(QString(),selector_->text(),props);global_(path_,selector_->text().trimmed(),props,false);return;}
        if(remove&&QFileInfo(path_).fileName().startsWith("bookforge-global")){global_(path_,selector_->text().trimmed(),{},true);return;}
        QString next;auto props=properties();if(QFileInfo(path_).fileName().startsWith("bookforge-global"))for(auto &p:props)if(!p.value.contains("!important",Qt::CaseInsensitive))p.value+=" !important";
        if(remove){if(ruleIndex_<0)return;next=css_;const auto r=rules_.at(ruleIndex_);next.remove(r.start,r.close-r.start+1);BookTools::cssRules(next);}
        else if(newRule_)next=BookTools::newCssRule(css_,selector_->text(),props);
        else if(ruleIndex_>=0)next=BookTools::rewriteCssRule(css_,rules_.at(ruleIndex_),selector_->text(),props);
        else return;
        apply_(path_,css_,next);
    }catch(const std::exception &e){QMessageBox::warning(this,tr("CSS"),QString::fromUtf8(e.what()));}
}
void StylePanel::preview(){
    auto pal=palette();QFont f=font();Qt::Alignment align=Qt::AlignLeft|Qt::AlignVCenter;
    for(const auto &p:properties()){
        const auto key=p.name.trimmed().toLower();auto v=p.value.trimmed();v.remove(QRegularExpression(R"(\s*!important\s*$)",QRegularExpression::CaseInsensitiveOption));
        if(key=="color"&&QColor(v).isValid())pal.setColor(QPalette::WindowText,QColor(v));
        else if(key=="background-color"&&QColor(v).isValid())pal.setColor(QPalette::Window,QColor(v));
        else if(key=="font-family"){QString family=v.section(',',0,0).trimmed();family.remove('"');family.remove('\'');f.setFamily(family);}
        else if(key=="font-weight")f.setBold(v=="bold"||v.toInt()>=600);
        else if(key=="font-style")f.setItalic(v=="italic"||v=="oblique");
        else if(key=="text-decoration"){f.setUnderline(v.contains("underline"));f.setStrikeOut(v.contains("line-through"));}
        else if(key=="font-size"){auto m=QRegularExpression(R"(^([0-9.]+)(px|pt|em|rem|%)$)").match(v);if(m.hasMatch()){double n=m.captured(1).toDouble();auto unit=m.captured(2);double pt=unit=="px"?n*.75:unit=="pt"?n:unit=="%"?12*n/100:12*n;f.setPointSizeF(qBound(6.0,pt,36.0));}}
        else if(key=="text-align")align=(v=="center"?Qt::AlignHCenter:v=="right"?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter;
    }
    sample_->setFont(f);sample_->setPalette(pal);sample_->setAlignment(align);
}
