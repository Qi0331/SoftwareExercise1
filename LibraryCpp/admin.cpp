#include "theme.h"
#include "ports.h"
#include <QtWidgets>
#include <QtNetwork>

using Object=QJsonObject;
struct Failure{QString message;};

static Object request(Object data) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost,libraryPort());
    if(!socket.waitForConnected(3000)) throw Failure{"连接失败，请先启动 LibraryServer。"};
    socket.write(QJsonDocument(data).toJson(QJsonDocument::Compact)+"\n");
    socket.flush();
    QByteArray reply;
    QElapsedTimer timer;
    timer.start();
    while(!reply.endsWith('\n')) {
        reply+=socket.readAll();
        if(reply.endsWith('\n')) break;
        int left=5000-int(timer.elapsed());
        if(left<=0 || !socket.waitForReadyRead(left)) throw Failure{"服务端未返回完整结果。"};
    }
    auto json=QJsonDocument::fromJson(reply);
    if(!json.isObject()) throw Failure{"无效响应"};
    auto obj=json.object();
    if(obj.contains("error")) throw Failure{obj["error"].toString()};
    return obj;
}

struct Field {QString key,label,value;QStringList options,values;};

static bool form(QWidget *parent,QString title,QList<Field> fields,Object &out) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(400);
    QFormLayout layout(&dialog);
    layout.setContentsMargins(30,26,30,24);
    layout.setVerticalSpacing(14);
    auto heading=new QLabel(title);
    heading->setObjectName("heading");
    layout.addRow(heading);
    QMap<QString,QLineEdit*> inputs;
    QMap<QString,QPair<QComboBox*,QStringList>> combos;
    for(auto f:fields) {
        if(!f.options.isEmpty()) {
            auto combo=new QComboBox;
            combo->addItems(f.options);
            if(!f.value.isEmpty()) { int i=combo->findText(f.value); if(i>=0) combo->setCurrentIndex(i); }
            combos.insert(f.key,{combo,f.values});
            layout.addRow(f.label,combo);
            continue;
        }
        auto input=new QLineEdit(f.value);
        if(f.key=="password") input->setEchoMode(QLineEdit::Password);
        inputs.insert(f.key,input);
        layout.addRow(f.label,input);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText(out["op"]=="login"?"登录":"确定");
    buttons.button(QDialogButtonBox::Cancel)->setText("取消");
    layout.addRow(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted) return false;
    for(auto it=inputs.begin();it!=inputs.end();++it) out[it.key()]=it.value()->text();
    for(auto it=combos.begin();it!=combos.end();++it) {
        auto combo=it.value().first;
        auto values=it.value().second;
        out[it.key()]=values.isEmpty()?combo->currentText():values.value(combo->currentIndex());
    }
    return true;
}

/* 抽象书形 logo：书页轮廓 + 朱红圆点 */
static QPainterPath sysuBookPath() {
    QPainterPath path;
    path.moveTo(20,11.5);
    path.cubicTo(15.8,8.4,10.6,7.9,6.5,9.4);
    path.lineTo(6.5,28.6);
    path.cubicTo(10.6,27.1,15.8,27.6,20,30.7);
    path.cubicTo(24.2,27.6,29.4,27.1,33.5,28.6);
    path.lineTo(33.5,9.4);
    path.cubicTo(29.4,7.9,24.2,8.4,20,11.5);
    return path;
}

class LogoMark : public QWidget {
    QColor ink,dot;
public:
    explicit LogoMark(const QColor &color=QColor("#ffffff"),QWidget *parent=nullptr)
        :QWidget(parent),ink(color),dot("#ecc477") {
        setStyleSheet("background:transparent;");
        setFixedSize(34,34);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(0,0);
        p.scale(width()/40.0,height()/40.0);
        QPen pen(ink,2.4);
        pen.setJoinStyle(Qt::RoundJoin);
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(sysuBookPath());
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QPointF(20,31.5),2.9,2.9);
    }
};

class Admin : public QMainWindow {
    QString token;
    Object snapshot;
    QListWidget *nav=new QListWidget;
    QStackedWidget *stack=new QStackedWidget;
    QMap<QString,QTableWidget*> tables;
    QMap<QString,QLabel*> kpiValues;
    QMap<QString,QList<QPushButton*>> selections;

    QGridLayout *months=new QGridLayout;
    QGridLayout *categories=new QGridLayout;

    QWidget *chartPanel(QString title,QGridLayout *grid) {
        auto panel=new QFrame;
        panel->setObjectName("kpi");
        auto box=new QVBoxLayout(panel);
        auto heading=new QLabel(title);
        heading->setObjectName("heading");
        box->addWidget(heading);
        auto scroll=new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setMinimumHeight(190);
        auto content=new QWidget;
        content->setLayout(grid);
        grid->setColumnStretch(1,1);
        grid->setAlignment(Qt::AlignTop);
        grid->setVerticalSpacing(9);
        scroll->setWidget(content);
        box->addWidget(scroll);
        return panel;
    }

    void drawBars(QGridLayout *grid,const QJsonArray &rows,bool share) {
        while(auto item=grid->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        int total=0,maximum=0;
        for(auto value:rows) {
            int count=value.toArray()[1].toInt();
            total+=count;
            maximum=qMax(maximum,count);
        }
        if(rows.isEmpty()) grid->addWidget(new QLabel("暂无借阅记录"),0,0);
        for(int i=0;i<rows.size();++i) {
            auto row=rows[i].toArray();
            auto name=new QLabel;
            name->setTextFormat(Qt::PlainText);
            name->setText(name->fontMetrics().elidedText(row[0].toString(),Qt::ElideRight,105));
            name->setToolTip(row[0].toString());
            int count=row[1].toInt();
            auto bar=new QProgressBar;
            bar->setRange(0,qMax(1,share?total:maximum));
            bar->setValue(count);
            bar->setTextVisible(false);
            bar->setFixedHeight(10);
            QString text=QString("%1 次").arg(count);
            if(share && total) text+=QString("  ·  %1%").arg(100.0*count/total,0,'f',1);
            grid->addWidget(name,i,0);
            grid->addWidget(bar,i,1);
            grid->addWidget(new QLabel(text),i,2,Qt::AlignRight);
        }
    }

    QGridLayout *popular=new QGridLayout;

    void showPopularBooks(const QJsonArray &stats) {
        while(auto item=popular->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        int maximum=stats.isEmpty()?0:stats.first().toArray()[2].toInt();
        if(maximum==0) {
            popular->addWidget(new QLabel("暂无借阅记录"),0,0,1,3);
            return;
        }
        for(int i=0;i<qMin(5,int(stats.size()));++i) {
            auto book=stats[i].toArray();
            int count=book[2].toInt();
            if(count==0) break;
            auto title=new QLabel;
            title->setTextFormat(Qt::PlainText);
            title->setText(QString("%1    %2").arg(i+1).arg(title->fontMetrics().elidedText(book[0].toString(),Qt::ElideRight,220)));
            title->setToolTip(book[0].toString()+" · "+book[1].toString());
            auto bar=new QProgressBar;
            bar->setRange(0,maximum);
            bar->setValue(count);
            bar->setTextVisible(false);
            bar->setFixedHeight(12);
            popular->addWidget(title,i,0);
            popular->addWidget(bar,i,1);
            popular->addWidget(new QLabel(QString("%1 次").arg(count)),i,2,Qt::AlignRight);
        }
    }

    void refresh() {
        snapshot=request({{"op","view"},{"token",token}});
        render();
        statusBar()->showMessage("已更新");
    }

    void render() {
        auto books=snapshot["books"].toArray();
        auto loans=snapshot["loans"].toArray();
        auto holds=snapshot["holds"].toArray();
        auto users=snapshot["users"].toArray();
        auto types=snapshot["types"].toArray();

        int onLoan=0, overdue=0, copies=0;
        for(const auto &v:books) { auto b=v.toArray(); copies+=b[4].toInt(); }
        for(const auto &v:loans) {
            auto l=v.toArray();
            if(l[6].isNull()) { ++onLoan; if(l[8].toString()=="已逾期") ++overdue; }
        }
        int readerCount=0;
        for(const auto &v:users) if(v.toArray()[2].toString()=="reader") ++readerCount;

        if(kpiValues.contains("books")) kpiValues["books"]->setText(QString::number(books.size()));
        if(kpiValues.contains("copies")) kpiValues["copies"]->setText(QString::number(copies));
        if(kpiValues.contains("loans")) kpiValues["loans"]->setText(QString::number(onLoan));
        if(kpiValues.contains("overdue")) kpiValues["overdue"]->setText(QString::number(overdue));
        if(kpiValues.contains("readers")) kpiValues["readers"]->setText(QString::number(readerCount));

        auto fill=[&](QTableWidget *table,const QJsonArray &rows,QVector<int> map,std::function<void(int,const QJsonArray&)> decorate){
            if(!table) return;
            QSignalBlocker block(table);
            table->setCurrentCell(-1,-1);
            table->setRowCount(0);
            for(const auto &v:rows) {
                auto row=v.toArray();
                int i=table->rowCount();
                table->insertRow(i);
                for(int j=0;j<table->columnCount();++j) {
                    int src=j<map.size()?map[j]:j;
                    QString text=(src>=0 && src<row.size() && !row[src].isNull())?row[src].toVariant().toString():"—";
                    table->setItem(i,j,new QTableWidgetItem(text));
                }
                if(decorate) decorate(i,row);
            }
        };

        for(const auto &buttons:selections) for(auto button:buttons) button->setEnabled(false);
        drawBars(months,snapshot["monthly"].toArray(),false);
        drawBars(categories,snapshot["categoryLoans"].toArray(),true);
        showPopularBooks(snapshot["stats"].toArray());
        fill(tables.value("stats"),snapshot["stats"].toArray(),{0,1,2},{});
        if(tables.contains("books")) {
            fill(tables["books"],books,{0,2,3,6,7,8,-1},[this](int i,const QJsonArray &row){
                auto t=tables["books"];
                if(row[6].toString().isEmpty()) t->item(i,3)->setText("未分类");
                if(row[7].toString().isEmpty()) t->item(i,4)->setText("—");
                if(row[8].toInt()==0) t->item(i,5)->setText("—");
                else t->item(i,5)->setText(QString::number(row[8].toInt()));
                t->item(i,6)->setText(QString("%1 / %2").arg(row[5].toInt()).arg(row[4].toInt()));
                t->item(i,6)->setTextAlignment(Qt::AlignCenter);
            });
        }
        if(tables.contains("loans")) {
            fill(tables["loans"],loans,{0,1,2,3,4,5,8},[this](int i,const QJsonArray &row){
                auto t=tables["loans"];
                QString status=row[8].toString();
                if(status=="已逾期") t->item(i,6)->setForeground(QColor("#b84131"));
            });
        }
        if(tables.contains("users")) {
            fill(tables["users"],users,{0,1,2,5},[this](int i,const QJsonArray &row){
                Q_UNUSED(row)
                Q_UNUSED(i)
            });
        }
        if(tables.contains("types")) {
            fill(tables["types"],types,{0,1,2,3,4,5},[this](int i,const QJsonArray &row){
                Q_UNUSED(row)
                auto t=tables["types"];
                for(int c=2;c<=5;++c) t->item(i,c)->setTextAlignment(Qt::AlignCenter);
            });
        }
    }

    void act(QString op,QString key) {
        Object data{{"op",op},{"token",token}};
        QList<Field> fields;
        auto currentRow=[&]() -> QJsonArray {
            auto table=tables[key];
            if(!table || table->currentRow()<0) throw Failure{"请先选择一条记录"};
            QJsonArray row;
            for(int j=0;j<table->columnCount();++j) row.append(table->item(table->currentRow(),j)->text());
            return row;
        };
        if(op=="book") {
            fields={{"isbn","ISBN（相同则更新）",{}},{"title","书名",{}},{"author","作者",{}},
                    {"category","分类（如 计算机）","未分类"},{"publisher","出版社",{}},{"pub_year","出版年份（如 2023）",{}}};
        } else if(op=="user") {
            QStringList names,ids;
            for(const auto &v:snapshot["types"].toArray()) { auto t=v.toArray(); names<<t[1].toString(); ids<<QString::number(t[0].toInt()); }
            fields={{"name","读者账号",{}},{"password","初始密码",{}},{"type_id","读者类别",names.value(0),names,ids}};
        } else if(op=="types") {
            auto row=currentRow();
            data["id"]=row[0].toString().toInt();
            fields={{"max_books","借阅上限（册）",row[2].toString()},
                    {"loan_days","借期（天）",row[3].toString()},
                    {"renew_count","续借次数",row[4].toString()},
                    {"renew_days","续借延长（天）",row[5].toString()}};
        } else {
            auto row=currentRow();
            data["id"]=row[0].toString().toInt();
            if(op=="copies") fields={{"count","新增册数（1–100）","1"}};
        }
        if(!fields.isEmpty() && !form(this,"填写信息",fields,data)) return;
        request(data);
        refresh();
        QString message="操作成功";
        if(op=="book") message="书目已保存";
        else if(op=="user") message="读者已创建";
        else if(op=="types") message="读者类别已更新";
        else if(op=="copies") message="已增加馆藏册";
        else if(op=="bookoff") message="书目已注销";
        else if(op=="bookon") message="书目已恢复";
        else if(op=="useroff") message="读者已注销";
        else if(op=="useron") message="读者已恢复";
        else if(op=="return") message="已归还";
        statusBar()->showMessage(message,8000);
    }

    QTableWidget *makeTable(QString key,QStringList columns,QStringList hidden) {
        auto table=new QTableWidget(0,columns.size());
        tables[key]=table;
        table->setHorizontalHeaderLabels(columns);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setAlternatingRowColors(true);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true);
        table->setShowGrid(false);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(46);
        for(auto h:hidden) table->hideColumn(h.toInt());
        return table;
    }

    QWidget *tablePage(QString key,QString title,QStringList columns,QStringList hidden,QList<QPair<QString,QString>> ops) {
        auto page=new QWidget;
        auto layout=new QVBoxLayout(page);
        layout->setContentsMargins(0,0,0,0);
        layout->setSpacing(14);

        auto head=new QHBoxLayout;
        auto heading=new QLabel(title);
        heading->setObjectName("heading");
        head->addWidget(heading);
        head->addStretch();
        for(auto op:ops) {
            auto button=new QPushButton(op.second);
            if(op.first.startsWith("sel:")) {
                auto realOp=op.first.mid(4);
                selections[key].append(button);
                connect(button,&QPushButton::clicked,this,[this,realOp,key]{
                    try { act(realOp,key); } catch(const Failure &e){ QMessageBox::warning(this,"操作提示",e.message); }
                });
            } else {
                connect(button,&QPushButton::clicked,this,[this,op,key]{
                    try { act(op.first,key); } catch(const Failure &e){ QMessageBox::warning(this,"操作提示",e.message); }
                });
            }
            head->addWidget(button);
        }
        layout->addLayout(head);

        if(key=="stats") {
            auto charts=new QHBoxLayout;
            charts->addWidget(chartPanel("近六个月借阅趋势",months),1);
            charts->addWidget(chartPanel("累计借阅分类占比",categories),1);
            layout->addLayout(charts);
        }
        auto table=makeTable(key,columns,hidden);
        layout->addWidget(table,1);
        connect(table,&QTableWidget::itemSelectionChanged,this,[this,key,table]{
            bool empty=table->currentRow()<0;
            for(auto b:selections[key]) b->setEnabled(!empty);
        });
        for(auto b:selections[key]) b->setEnabled(false);
        return page;
    }

    QWidget *overviewPage() {
        auto page=new QWidget;
        auto layout=new QVBoxLayout(page);
        layout->setContentsMargins(0,0,0,0);
        layout->setSpacing(16);

        auto heading=new QLabel("概览");
        heading->setObjectName("heading");
        layout->addWidget(heading);

        auto grid=new QGridLayout;
        grid->setSpacing(14);
        const QList<QPair<QString,QPair<QString,QString>>> cards={
            {"books",{"书目总数","种"}},
            {"copies",{"馆藏册数","册"}},
            {"loans",{"在借册数","册"}},
            {"overdue",{"逾期未还","册"}},
            {"readers",{"注册读者","人"}}
        };
        int col=0;
        for(const auto &c:cards) {
            auto card=new QFrame;
            card->setObjectName("kpi");
            auto box=new QVBoxLayout(card);
            box->setContentsMargins(20,18,20,16);
            box->setSpacing(4);
            auto value=new QLabel("0");
            value->setObjectName("kpiValue");
            kpiValues[c.first]=value;
            box->addWidget(value);
            auto label=new QLabel(QString("%1 · %2").arg(c.second.first,c.second.second));
            label->setObjectName("kpiLabel");
            box->addWidget(label);
            grid->addWidget(card,0,col++);
        }
        layout->addLayout(grid);

        auto panel=new QFrame;
        panel->setObjectName("kpi");
        auto chart=new QVBoxLayout(panel);
        chart->setContentsMargins(24,18,24,24);
        auto header=new QHBoxLayout;
        auto title=new QLabel("热门借阅 · 前五名");
        title->setObjectName("heading");
        header->addWidget(title);
        header->addStretch();
        auto more=new QPushButton("完整排行  →");
        connect(more,&QPushButton::clicked,this,[this]{ nav->setCurrentRow(5); });
        header->addWidget(more);
        chart->addLayout(header);
        popular->setColumnStretch(1,1);
        popular->setHorizontalSpacing(20);
        popular->setVerticalSpacing(19);
        chart->addSpacing(12);
        chart->addLayout(popular);
        layout->addWidget(panel);
        layout->addStretch();
        return page;
    }

public:
    Admin(Object login,QString name):token(login["token"].toString()) {
        setWindowTitle("中大图书馆 · 管理端");
        auto screen=QGuiApplication::primaryScreen();
        auto area=screen?screen->availableGeometry():QRect(0,0,1440,900);
        resize(qMin(1440,int(area.width()*0.9)),qMin(940,int(area.height()*0.9)));
        setMinimumSize(qMin(1040,area.width()),qMin(640,area.height()));

        auto central=new QWidget;
        setCentralWidget(central);
        auto layout=new QVBoxLayout(central);
        layout->setContentsMargins(0,0,0,0);
        layout->setSpacing(0);

        auto appbar=new QFrame;
        appbar->setObjectName("appbar");
        appbar->setFixedHeight(76);
        auto bar=new QHBoxLayout(appbar);
        bar->setContentsMargins(30,0,30,0);
        bar->setSpacing(13);
        bar->addWidget(new LogoMark(QColor("#ffffff")));
        auto masthead=new QLabel("中大图书馆");
        masthead->setObjectName("masthead");
        bar->addWidget(masthead);
        auto sub=new QLabel("馆员工作台");
        sub->setObjectName("appbarSub");
        bar->addWidget(sub);
        bar->addStretch();
        auto who=new QLabel(name);
        who->setObjectName("appbarSub");
        bar->addWidget(who);
        auto refreshButton=new QPushButton("刷新数据");
        refreshButton->setObjectName("ghost");
        bar->addWidget(refreshButton);
        connect(refreshButton,&QPushButton::clicked,this,[this]{
            try { refresh(); } catch(const Failure &e){ QMessageBox::warning(this,"刷新失败",e.message); }
        });
        layout->addWidget(appbar);

        auto body=new QHBoxLayout;
        body->setContentsMargins(0,0,0,0);
        body->setSpacing(0);
        nav->setObjectName("navigation");
        nav->setFixedWidth(176);
        body->addWidget(nav);
        auto content=new QWidget;
        content->setObjectName("content");
        auto contentLayout=new QVBoxLayout(content);
        contentLayout->setContentsMargins(26,22,26,18);
        contentLayout->setSpacing(0);
        contentLayout->addWidget(stack);
        body->addWidget(content,1);
        layout->addLayout(body,1);

        stack->addWidget(overviewPage());

        QStringList bookCols{"ID","书名","作者","分类","出版社","年份","在架/总册"};
        stack->addWidget(tablePage("books","图书管理",bookCols,{"0"},
            {{"book","登记 / 更新书目"},{"sel:copies","新增馆藏册"},{"sel:bookoff","注销书目"},{"sel:bookon","恢复书目"}}));

        QStringList loanCols{"借阅号","读者","书名","馆藏号","借出日期","应还日期","状态"};
        stack->addWidget(tablePage("loans","借还管理",loanCols,{"0","3"},
            {{"sel:return","办理归还"}}));

        QStringList userCols{"编号","登录名","角色","读者类别"};
        stack->addWidget(tablePage("users","读者管理",userCols,{"0","2"},
            {{"user","新建读者"},{"sel:useroff","注销读者"},{"sel:useron","恢复读者"}}));

        QStringList typeCols{"编号","读者类别","借阅上限","借期（天）","续借次数","续借天数"};
        stack->addWidget(tablePage("types","读者类别",typeCols,{"0"},
            {{"sel:types","修改类别"}}));

        stack->addWidget(tablePage("stats","借阅分析与累计排行",
            {"书名","ISBN","累计借阅次数"},{},{}));
        QStringList pages{"概览","图书管理","借还管理","读者管理","读者类别","借阅分析与排行"};
        for(const auto &p:pages) nav->addItem(p);
        connect(nav,&QListWidget::currentRowChanged,stack,&QStackedWidget::setCurrentIndex);
        nav->setCurrentRow(0);

        refresh();
    }
};

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setStyle("Fusion");
    app.setStyleSheet(libraryTheme + R"(

        QProgressBar {background:#e6f0eb;border:none;border-radius:6px;}
        QProgressBar::chunk {background:#23846b;border-radius:6px;}
        QFrame#kpi {background:#ffffff;border:1px solid #d9e5df;border-radius:14px;}
        QLabel#kpiValue {font:bold 24pt 'SimSun','宋体';color:#116953;}
        QLabel#kpiLabel {color:#526f66;font-size:9pt;}

        QPushButton {background:#116953;color:white;border:0;border-radius:8px;padding:8px 20px;}
        QPushButton:hover {background:#23866c;}
        QPushButton:disabled {background:#e2ddd3;color:#a9a49a;}

        QLineEdit {background:white;border:1px solid #d9e5df;border-radius:8px;padding:9px 12px;color:#333333;}
        QLineEdit:focus {border:1px solid #116953;}
        QComboBox {background:white;border:1px solid #d9e5df;border-radius:8px;padding:6px 12px;color:#333333;}
        QComboBox QAbstractItemView {background:white;border:1px solid #d9e5df;selection-background-color:#f6e7e4;selection-color:#333333;}

        QScrollArea {background:#f4f7f5;border:0;}
        QDialog {background:#f4f7f5;}
        QMessageBox {background:#f4f7f5;}
    )");
    for(;;) {
        Object login{{"op","login"}};
        if(!form(nullptr,"中大图书馆 · 管理端登录",{{"name","馆员账号",{}},{"password","密码",{}}},login)) return 0;
        try {
            auto session=request(login);
            if(!session["admin"].toBool()) {
                QMessageBox::information(nullptr,"权限不足","读者账号请使用 LibraryClient 登录。");
                continue;
            }
            Admin window(session,login["name"].toString());
            window.show();
            return app.exec();
        } catch(const Failure &e){ QMessageBox::warning(nullptr,"登录提示",e.message); }
    }
}
