#include <QtWidgets>
#include <QtNetwork>

using Object=QJsonObject;
struct Failure {QString message;};

Object request(Object data) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost,8765);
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
        if(left<=0 || !socket.waitForReadyRead(left)) throw Failure{"服务端未返回完整结果，请刷新后确认操作状态。"};
    }
    auto json=QJsonDocument::fromJson(reply);
    if(!json.isObject()) throw Failure{"无效响应"};
    auto obj=json.object();
    if(obj.contains("error")) throw Failure{obj["error"].toString()};
    return obj;
}

struct Field {QString key,label,value;};
bool form(QWidget *parent,QString title,QList<Field> fields,Object &out) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    QFormLayout layout(&dialog);
    QMap<QString,QLineEdit*> inputs;
    for(auto f:fields) {
        auto input=new QLineEdit(f.value);
        if(f.key=="password") input->setEchoMode(QLineEdit::Password);
        inputs.insert(f.key,input);
        layout.addRow(f.label,input);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addRow(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted) return false;
    for(auto it=inputs.begin();it!=inputs.end();++it) out[it.key()]=it.value()->text();
    return true;
}

class Library : public QMainWindow {
    QString token;
    QTabWidget *tabs=new QTabWidget;
    QLineEdit *search=new QLineEdit;
    QMap<QString,QTableWidget*> tables;
    Object snapshot;

    void render() {
        for(auto it=tables.begin();it!=tables.end();++it) {
            auto table=it.value();
            table->setRowCount(0);
            for(auto value:snapshot[it.key()].toArray()) {
                auto row=value.toArray();
                if(it.key()=="books") {
                    QStringList words;
                    for(int j=1;j<=3;++j) words<<row[j].toString();
                    if(!words.join(" ").contains(search->text().trimmed(),Qt::CaseInsensitive)) continue;
                }
                int index=table->rowCount();
                table->insertRow(index);
                for(int j=0;j<row.size();++j)
                    table->setItem(index,j,new QTableWidgetItem(row[j].isNull()?"—":row[j].toVariant().toString()));
            }
        }
    }

    void refresh() {
        snapshot=request({{"op","view"},{"token",token}});
        render();
        statusBar()->showMessage("已更新");
    }

    void act(QString op,QString key) {
        Object data{{"op",op},{"token",token}};
        QList<Field> fields;
        if(op=="book") fields={{"isbn","ISBN（相同则更新）",{}},{"title","书名",{}},{"author","作者",{}}};
        else if(op=="user") fields={{"name","读者账号",{}},{"password","初始密码",{}}};
        else if(op=="rules") {
            QStringList keys={"max_books","days","renew_count","renew_days","hold_hours"};
            QStringList labels={"借阅上限（册）","借期（天）","续借次数","续借延长（天）","预约保留（小时）"};
            for(int i=0;i<keys.size();++i) fields.append({keys[i],labels[i],snapshot["rules"].toArray().at(i).toVariant().toString()});
        } else {
            auto t=tables[key];
            if(t->currentRow()<0) throw Failure{"请先选择一条记录"};
            data["id"]=t->item(t->currentRow(),0)->text().toInt();
            if(op=="copies") fields={{"count","新增册数（1–100）","1"}};
        }
        if(!fields.isEmpty() && !form(this,"填写信息",fields,data)) return;
        request(data);
        refresh();
        statusBar()->showMessage("操作成功");
    }

    void page(QString key,QString title,QStringList columns,QList<QPair<QString,QString>> actions) {
        auto panel=new QWidget;
        auto layout=new QVBoxLayout(panel);
        if(key=="books") {
            search->setPlaceholderText("搜索书名、作者或 ISBN");
            layout->addWidget(search);
            connect(search,&QLineEdit::textChanged,this,[this]{render();});
        }
        auto table=new QTableWidget(0,columns.size());
        tables[key]=table;
        table->setHorizontalHeaderLabels(columns);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setAlternatingRowColors(true);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true);
        layout->addWidget(table);
        auto bar=new QHBoxLayout;
        layout->addLayout(bar);
        for(auto action:actions) {
            auto button=new QPushButton(action.second);
            bar->addWidget(button);
            connect(button,&QPushButton::clicked,this,[this,key,action]{
                try {act(action.first,key);} catch(const Failure &e){QMessageBox::warning(this,"操作提示",e.message);}
            });
        }
        bar->addStretch();
        tabs->addTab(panel,title);
    }
public:
    Library(Object login,QString name):token(login["token"].toString()) {
        bool admin=login["admin"].toBool();
        setWindowTitle("校园图书馆 · "+name);
        resize(1024,640);
        auto central=new QWidget;
        setCentralWidget(central);
        auto layout=new QVBoxLayout(central);
        auto bar=new QHBoxLayout;
        layout->addLayout(bar);
        bar->addWidget(new QLabel(admin?"馆藏管理工作台":"读者借阅中心"));
        bar->addStretch();
        auto button=new QPushButton("刷新数据");
        bar->addWidget(button);
        connect(button,&QPushButton::clicked,this,[this]{
            try {refresh();} catch(const Failure &e){QMessageBox::warning(this,"刷新失败",e.message);}
        });
        layout->addWidget(tabs);
        using Actions=QList<QPair<QString,QString>>;
        page("books","馆藏检索",{"书目号","ISBN","书名","作者","总册数","可借"},
             admin?Actions{{"book","登记 / 更新书目"},{"copies","新增馆藏册"}}:Actions{{"borrow","借书"},{"reserve","预约"}});
        page("loans","借阅记录",{"借阅号","读者","书名","馆藏号","借出","到期","归还","续借次数","状态"},
             admin?Actions{}:Actions{{"return","归还"},{"renew","续借"}});
        page("holds","预约记录",{"预约号","读者","书名","保留馆藏号","保留至"},admin?Actions{}:Actions{{"cancel","取消预约"}});
        if(admin) {
            page("users","账号管理",{"编号","账号","角色"},{{"user","新建读者"},{"rules","借阅规则"}});
            page("stats","借阅排行",{"书名","ISBN","借阅量"},{});
        }
        refresh();
    }
};

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setStyle("Fusion");
    app.setStyleSheet("QWidget{font:10pt 'Microsoft YaHei UI';} QPushButton,QLineEdit{padding:6px;} QTabBar::tab{padding:8px 16px;} QTableWidget{alternate-background-color:#f1f6f7;}");
    for(;;) {
        Object login{{"op","login"}};
        if(!form(nullptr,"校园图书馆 · 登录",{{"name","账号",{}},{"password","密码",{}}},login)) return 0;
        try {
            Library window(request(login),login["name"].toString());
            window.show();
            return app.exec();
        } catch(const Failure &e){QMessageBox::warning(nullptr,"登录提示",e.message);}
    }
}
