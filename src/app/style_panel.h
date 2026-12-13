#pragma once
#include <QWidget>
#include <QMap>
#include <functional>
#include "../epub/book_tools.h"
class QComboBox;
class QCheckBox;
class QLineEdit;
class QTableWidget;
class QLabel;
class QPushButton;
class StylePanel final : public QWidget {
public:
    using Apply=std::function<void(const QString &,const QString &,const QString &)>;
    using ApplyGlobal=std::function<void(const QString &,const QString &,const QList<BookTools::CssProperty>&,bool)>;
    explicit StylePanel(Apply apply,ApplyGlobal global,QWidget *parent=nullptr);
    void selectRule(const QString &selector);
    void selectFile(const QString &path);
    bool editRuleAt(const QString &path,int index);
    void setFiles(const QMap<QString,QString>& files);
    bool pending() const {return dirty_;}
    bool confirmDiscard();
private:
    void loadFile(int index);
    void loadRule(int index);
    void setProperties(const QList<BookTools::CssProperty>& props);
    QList<BookTools::CssProperty> properties() const;
    void addProperty(const QString &name,const QString &value);
    void edited();
    void applyRule(bool remove=false);
    void preview();
    Apply apply_;
    ApplyGlobal global_;
    QCheckBox *wholeBook_;
    QMap<QString,QString> files_;
    QList<BookTools::CssRule> rules_;
    QString path_,css_;
    int fileIndex_=-1,ruleIndex_=-1;
    bool dirty_=false,updating_=false,newRule_=false;
    QComboBox *filesBox_,*rulesBox_,*property_,*value_;
    QLineEdit *selector_;
    QTableWidget *table_;
    QLabel *hint_,*sample_;
    QPushButton *applyButton_,*deleteButton_;
};
