#include <QtCore>
#include <QtNetwork>
#include <QtSql>
#include <QPasswordDigestor>
#include <stdexcept>

using Object = QJsonObject;
using Array = QJsonArray;
struct Failure { QString message; };

QSqlQuery query(const QString &sql, const QVariantList &args = {}) {
    QSqlQuery q;
    if (!q.prepare(sql)) throw Failure{q.lastError().text()};
    for (const auto &value : args) q.addBindValue(value);
    if (!q.exec()) throw Failure{q.lastError().text()};
    return q;
}

QVariant first(const QString &sql, const QVariantList &args = {}) {
    auto q = query(sql,args);
    return q.next() ? q.value(0) : QVariant{};
}

Array rows(const QString &sql, const QVariantList &args = {}) {
    auto q = query(sql,args);
    Array result;
    while (q.next()) {
        Array row;
        for (int i=0; i<q.record().count(); ++i) {
            auto v=q.value(i);
            if (v.isNull()) row.append(QJsonValue::Null);
            else if (v.typeId()==QMetaType::QDateTime) row.append(v.toDateTime().toString("yyyy-MM-dd HH:mm"));
            else row.append(QJsonValue::fromVariant(v));
        }
        result.append(row);
    }
    return result;
}

QString field(const Object &p, QString key, int max) {
    auto s=p.value(key).toString().trimmed();
    if(s.isEmpty() || s.size()>max) throw Failure{"请检查字段："+key};
    return s;
}

QString optional(const Object &p, QString key, int max, QString fallback = {}) {
    auto s=p.value(key).toString().trimmed();
    return s.isEmpty() || s.size()>max ? fallback : s;
}

int number(const Object &p, QString key, int max=INT_MAX, int min=1) {
    bool ok=false;
    int n=p.value(key).toVariant().toString().toInt(&ok);
    if(!ok || n<min || n>max) throw Failure{"无效数值："+key};
    return n;
}

QByteArray digest(const QString &password,QByteArray salt) {
    return salt.toHex()+QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256,password.toUtf8(),salt,300000,32).toHex();
}

void createUser(const QString &name,const QString &password,const QString &role,int typeId=1) {
    query("INSERT INTO users(name,password_hash,role,type_id) VALUES(?,?,?,?)",
          {name,QString::fromLatin1(digest(password,QUuid::createUuid().toRfc4122())),role,typeId});
}

void initialize() {
    QFile file(":/schema.sql");
    if(!file.open(QIODevice::ReadOnly)) {
        file.setFileName("schema.sql");
        if(!file.open(QIODevice::ReadOnly)) throw Failure{"找不到建库脚本：请把 schema.sql 放在程序同目录"};
    }
    for(auto sql:QString::fromUtf8(file.readAll()).split(';',Qt::SkipEmptyParts))
        if(!sql.trimmed().isEmpty()) {
            QSqlQuery q;
            if(!q.exec(sql.trimmed())) throw Failure{q.lastError().text()};
        }
    auto db=QSqlDatabase::database();
    if(!db.transaction()) throw Failure{db.lastError().text()};
    QStringList accounts;
    for(const auto &name:QStringList{"admin","reader1","reader2","reader3"}) {
        if(first("SELECT id FROM users WHERE name=?",{name}).isValid()) continue;
        auto pass=QUuid::createUuid().toString(QUuid::Id128).left(16);
        createUser(name,pass,name=="admin"?"admin":"reader");
        accounts << name+"  "+pass;
    }
    if(!first("SELECT id FROM books WHERE isbn='DEMO-001'").isValid()) {
        query("INSERT INTO books(isbn,title,author) VALUES('DEMO-001','数据库系统导论','课程演示')");
        auto book=first("SELECT id FROM books WHERE isbn='DEMO-001'");
        query("INSERT INTO copies(book) VALUES(?),(?)",{book,book});
    }
    if(!db.commit()) throw Failure{db.lastError().text()};
    QTextStream(stdout) << accounts.join('\n') << Qt::endl;
}

void allocate() {
    query("DELETE FROM holds WHERE expires<=NOW()");
    auto queue=rows("SELECT id,book FROM holds WHERE copy IS NULL ORDER BY id");
    for(const auto &v:queue) {
        auto h=v.toArray();
        auto copy=first("SELECT id FROM copies WHERE book=? AND id NOT IN (SELECT active_copy FROM loans WHERE active_copy IS NOT NULL) AND id NOT IN (SELECT copy FROM holds WHERE copy IS NOT NULL) ORDER BY id LIMIT 1",{h[1].toInt()});
        if(copy.isValid()) query("UPDATE holds SET copy=?,expires=TIMESTAMPADD(HOUR,(SELECT hold_hours FROM rules WHERE id=1),NOW()) WHERE id=?",{copy,h[0].toInt()});
    }
}

struct Session {int reader; bool admin; qint64 until;};
QHash<QString,Session> sessions;

Object execute(const Object &p) {
    auto op=p["op"].toString();
    if(op=="login") {
        auto q=query("SELECT id,password_hash,role,name FROM users WHERE name=?",{field(p,"name",64)});
        if(!q.next() || digest(field(p,"password",128),QByteArray::fromHex(q.value(1).toByteArray().left(32)))!=q.value(1).toByteArray())
            throw Failure{"账号或密码错误"};
        auto token=QUuid::createUuid().toString(QUuid::Id128);
        bool admin=q.value(2).toString()=="admin";
        auto now=QDateTime::currentSecsSinceEpoch();
        sessions.removeIf([now](auto it){return it.value().until<=now;});
        sessions.insert(token,{q.value(0).toInt(),admin,now+28800});
        return {{"token",token},{"admin",admin},{"name",q.value(3).toString()},{"id",q.value(0).toInt()}};
    }
    auto session=sessions.value(p["token"].toString(),{0,false,0});
    if(session.until<=QDateTime::currentSecsSinceEpoch()) throw Failure{"请重新登录"};
    int user=session.reader;
    auto rules=rows("SELECT max_books,days,renew_count,renew_days,hold_hours FROM rules WHERE id=1 FOR UPDATE");
    if(rules.isEmpty()) throw Failure{"请先初始化数据库"};
    auto r=rules.first().toArray();
    allocate();
    if(op=="view") {
        Object out{{"rules",r}};
        out["books"]=rows("SELECT b.id,b.isbn,b.title,b.author,COUNT(c.id),COUNT(CASE WHEN l.id IS NULL AND h.id IS NULL THEN c.id END),b.category,b.publisher,b.pub_year,b.active FROM books b LEFT JOIN copies c ON c.book=b.id LEFT JOIN loans l ON l.active_copy=c.id LEFT JOIN holds h ON h.copy=c.id GROUP BY b.id ORDER BY b.id");
        QString filter=session.admin?"":" WHERE u.id=?";
        QVariantList args=session.admin?QVariantList{}:QVariantList{user};
        out["loans"]=rows("SELECT l.id,u.name,b.title,c.id,DATE_FORMAT(l.borrowed,'%Y-%m-%d %H:%i'),DATE_FORMAT(l.due,'%Y-%m-%d %H:%i'),DATE_FORMAT(l.returned,'%Y-%m-%d %H:%i'),l.renewals,CASE WHEN returned IS NOT NULL THEN '已归还' WHEN due<NOW() THEN '已逾期' WHEN due<=TIMESTAMPADD(DAY,3,NOW()) THEN '即将到期' ELSE '借阅中' END,l.fine,b.id FROM loans l JOIN copies c ON c.id=l.copy JOIN books b ON b.id=c.book JOIN users u ON u.id=l.reader"+filter+" ORDER BY l.id DESC",args);
        out["holds"]=rows("SELECT h.id,u.name,b.title,h.copy,DATE_FORMAT(h.expires,'%Y-%m-%d %H:%i'),b.id FROM holds h JOIN users u ON u.id=h.reader JOIN books b ON b.id=h.book"+filter+" ORDER BY h.id",args);
        out["copies"]=rows("SELECT c.id,c.book,CASE WHEN l.id IS NOT NULL THEN 'borrowed' WHEN h.id IS NOT NULL THEN 'held' ELSE 'available' END FROM copies c LEFT JOIN loans l ON l.active_copy=c.id LEFT JOIN holds h ON h.copy=c.id ORDER BY c.id");
        out["me"]=rows("SELECT u.name,rt.name,rt.max_books,rt.loan_days,rt.renew_count,rt.renew_days,rt.fine_per_day FROM users u JOIN reader_types rt ON rt.id=u.type_id WHERE u.id=?",{user});
        if(session.admin) {
            out["users"]=rows("SELECT u.id,u.name,u.role,u.type_id,u.active,(SELECT rt.name FROM reader_types rt WHERE rt.id=u.type_id) FROM users u ORDER BY u.id");
            out["types"]=rows("SELECT id,name,max_books,loan_days,renew_count,renew_days,fine_per_day FROM reader_types ORDER BY id");
            out["stats"]=rows("SELECT b.title,b.isbn,COUNT(l.id) FROM books b LEFT JOIN copies c ON c.book=b.id LEFT JOIN loans l ON l.copy=c.id GROUP BY b.id ORDER BY COUNT(l.id) DESC,b.id");
        }
        return out;
    }
    if(op=="return") {
        QString sql="UPDATE loans l JOIN users u ON u.id=l.reader JOIN reader_types rt ON rt.id=u.type_id "
                    "SET l.returned=NOW(),l.fine=GREATEST(DATEDIFF(NOW(),l.due),0)*rt.fine_per_day "
                    "WHERE l.id=? AND l.returned IS NULL";
        QVariantList args{number(p,"id")};
        if(!session.admin) {
            sql+=" AND l.reader=?";
            args.append(user);
        }
        if(query(sql,args).numRowsAffected()!=1) throw Failure{"找不到可归还的借阅记录"};
    } else if(session.admin) {
        if(op=="book") {
            query("INSERT INTO books(isbn,title,author,category,publisher,pub_year) VALUES(?,?,?,?,?,?) "
                  "ON DUPLICATE KEY UPDATE title=VALUES(title),author=VALUES(author),category=VALUES(category),publisher=VALUES(publisher),pub_year=VALUES(pub_year)",
                  {field(p,"isbn",32),field(p,"title",160),field(p,"author",120),
                   optional(p,"category",32,"未分类"),optional(p,"publisher",80,""),
                   p.value("pub_year").toVariant().toInt()});
        } else if(op=="bookoff" || op=="bookon") {
            int book=number(p,"id");
            if(op=="bookoff" && first("SELECT COUNT(*) FROM loans l JOIN copies c ON c.id=l.copy WHERE c.book=? AND l.returned IS NULL",{book}).toInt()>0)
                throw Failure{"该书还有未归还的借阅，不能注销"};
            query("UPDATE books SET active=? WHERE id=?",{op=="bookon"?1:0,book});
        } else if(op=="useroff" || op=="useron") {
            int uid=number(p,"id");
            if(op=="useroff" && first("SELECT COUNT(*) FROM loans WHERE reader=? AND returned IS NULL",{uid}).toInt()>0)
                throw Failure{"该读者还有未归还的图书，不能注销"};
            query("UPDATE users SET active=? WHERE id=? AND role='reader'",{op=="useron"?1:0,uid});
        } else if(op=="types") {
            query("UPDATE reader_types SET max_books=?,loan_days=?,renew_count=?,renew_days=?,fine_per_day=COALESCE(?,fine_per_day) WHERE id=?",
                  {number(p,"max_books",3650),number(p,"loan_days",3650),number(p,"renew_count",3650,0),
                   number(p,"renew_days",3650),p.value("fine_per_day").toVariant(),number(p,"id")});
        } else if(op=="copies") {
            int count=number(p,"count",100),book=number(p,"id");
            for(int i=0;i<count;++i) query("INSERT INTO copies(book) VALUES(?)",{book});
        } else if(op=="user") {
            int typeId=p.value("type_id").toVariant().toInt();
            createUser(field(p,"name",64),field(p,"password",128),"reader",typeId>0?typeId:1);
        }
        else if(op=="rules") query("UPDATE rules SET max_books=?,days=?,renew_count=?,renew_days=?,hold_hours=? WHERE id=1",{number(p,"max_books",3650),number(p,"days",3650),number(p,"renew_count",3650,0),number(p,"renew_days",3650),number(p,"hold_hours",3650)});
        else throw Failure{"管理员操作无效"};
    } else {
        int id=number(p,"id");
        auto type=rows("SELECT rt.max_books,rt.loan_days,rt.renew_count,rt.renew_days,rt.fine_per_day FROM users u JOIN reader_types rt ON rt.id=u.type_id WHERE u.id=?",{user});
        auto t=type.isEmpty()?Array{}:type.first().toArray();
        int maxBooks = t.isEmpty()?r[0].toInt():t[0].toInt();
        int loanDays = t.isEmpty()?r[1].toInt():t[1].toInt();
        int renewCount = t.isEmpty()?r[2].toInt():t[2].toInt();
        int renewDays = t.isEmpty()?r[3].toInt():t[3].toInt();
        if(op=="borrow" || op=="reserve") {
            auto bookState=first("SELECT active FROM books WHERE id=?",{id});
            if(!bookState.isValid() || bookState.toInt()==0) throw Failure{"该书目不存在或已注销"};
            if(!first("SELECT active FROM users WHERE id=?",{user}).toInt()) throw Failure{"账号已停用"};
            auto free=first("SELECT id FROM copies WHERE book=? AND id NOT IN (SELECT active_copy FROM loans WHERE active_copy IS NOT NULL) AND id NOT IN (SELECT copy FROM holds WHERE copy IS NOT NULL) ORDER BY id LIMIT 1",{id});
            auto hold=query("SELECT id,copy FROM holds WHERE book=? AND reader=?",{id,user});
            bool reserved=hold.next();
            if(op=="reserve") {
                if(reserved || free.isValid() || !first("SELECT id FROM copies WHERE book=? LIMIT 1",{id}).isValid()) throw Failure{"已有预约、有可借册或尚未入藏"};
                query("INSERT INTO holds(reader,book) VALUES(?,?)",{user,id});
            } else {
                auto copy=reserved && !hold.value(1).isNull()?hold.value(1):free;
                if(!copy.isValid()) throw Failure{"暂无可借馆藏"};
                if(first("SELECT COUNT(*) FROM loans WHERE reader=? AND returned IS NULL",{user}).toInt()>=maxBooks) throw Failure{QString("已达借阅上限（%1 册）").arg(maxBooks)};
                query("INSERT INTO loans(reader,copy,borrowed,due) VALUES(?,?,NOW(),TIMESTAMPADD(DAY,?,NOW()))",{user,copy,loanDays});
                if(reserved) query("DELETE FROM holds WHERE id=?",{hold.value(0)});
            }
        } else if(op=="renew") {
            auto q=query("SELECT c.book,l.due>=NOW(),l.renewals FROM loans l JOIN copies c ON c.id=l.copy WHERE l.id=? AND reader=? AND returned IS NULL",{id,user});
            if(!q.next()) throw Failure{"请选择自己的未归还记录"};
            if(!q.value(1).toBool() || q.value(2).toInt()>=renewCount || first("SELECT id FROM holds WHERE book=? AND reader<>? LIMIT 1",{q.value(0),user}).isValid()) throw Failure{"已逾期、有人预约或续借次数已用完"};
            query("UPDATE loans SET due=TIMESTAMPADD(DAY,?,due),renewals=renewals+1 WHERE id=?",{renewDays,id});
        } else if(op=="cancel") {
            if(query("DELETE FROM holds WHERE id=? AND reader=?",{id,user}).numRowsAffected()!=1) throw Failure{"预约不存在"};
        } else throw Failure{"读者操作无效"};
    }
    allocate();
    return {};
}

bool columnExists(const QString &table, const QString &column) {
    return first("SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME=? AND COLUMN_NAME=?",
                 {table, column}).toInt() > 0;
}

/* 让旧库自动长出新表与新列，升级时不必手工执行 SQL */
void ensureSchema() {
    query("CREATE TABLE IF NOT EXISTS reader_types ("
          "id INT AUTO_INCREMENT PRIMARY KEY,"
          "name VARCHAR(32) NOT NULL UNIQUE,"
          "max_books INT NOT NULL,"
          "loan_days INT NOT NULL,"
          "renew_count INT NOT NULL,"
          "renew_days INT NOT NULL,"
          "fine_per_day DECIMAL(6,2) NOT NULL DEFAULT 0.20"
          ") ENGINE=InnoDB");
    query("INSERT IGNORE INTO reader_types(id,name,max_books,loan_days,renew_count,renew_days,fine_per_day) VALUES"
          "(1,'本科生',5,30,1,15,0.20),(2,'研究生',10,60,2,30,0.10),(3,'教职工',20,90,3,30,0.05)");
    if (!columnExists("users", "type_id"))    query("ALTER TABLE users ADD COLUMN type_id INT NOT NULL DEFAULT 1");
    if (!columnExists("users", "active"))     query("ALTER TABLE users ADD COLUMN active TINYINT NOT NULL DEFAULT 1");
    if (!columnExists("books", "category"))   query("ALTER TABLE books ADD COLUMN category VARCHAR(32) NOT NULL DEFAULT '未分类'");
    if (!columnExists("books", "publisher"))  query("ALTER TABLE books ADD COLUMN publisher VARCHAR(80) NOT NULL DEFAULT ''");
    if (!columnExists("books", "pub_year"))   query("ALTER TABLE books ADD COLUMN pub_year INT NOT NULL DEFAULT 0");
    if (!columnExists("books", "active"))     query("ALTER TABLE books ADD COLUMN active TINYINT NOT NULL DEFAULT 1");
    if (!columnExists("loans", "fine"))       query("ALTER TABLE loans ADD COLUMN fine DECIMAL(6,2) NOT NULL DEFAULT 0");
}

void seedDemo(bool reset) {
    struct Row { const char *isbn; const char *title; const char *author; const char *category; const char *publisher; int year; int copies; };
    static const Row demo[] = {
        {"978-7-04-059125-5","数据库系统概论","王珊, 萨师煊","计算机","高等教育出版社",2023,4},
        {"978-7-115-54792-1","C++ Primer 中文版","Stanley B. Lippman 等","计算机","人民邮电出版社",2022,3},
        {"978-7-111-63237-6","深入理解计算机系统","Randal E. Bryant","计算机","机械工业出版社",2022,2},
        {"978-7-111-54678-3","算法导论","Thomas H. Cormen 等","计算机","机械工业出版社",2020,3},
        {"978-7-121-37456-7","计算机网络","谢希仁","计算机","电子工业出版社",2021,3},
        {"978-7-111-52369-6","操作系统概念","Abraham Silberschatz","计算机","机械工业出版社",2019,2},
        {"978-7-5442-9756-1","百年孤独","加西亚·马尔克斯","文学","南海出版公司",2019,3},
        {"978-7-5063-9534-6","活着","余华","文学","作家出版社",2020,4},
        {"978-7-02-000220-7","围城","钱钟书","文学","人民文学出版社",2018,2},
        {"978-7-5302-1668-0","平凡的世界","路遥","文学","北京十月文艺出版社",2021,3},
        {"978-7-229-03098-2","三体","刘慈欣","文学","重庆出版社",2020,4},
        {"978-7-5086-7688-2","人类简史：从动物到上帝","尤瓦尔·赫拉利","历史","中信出版社",2020,3},
        {"978-7-101-05203-9","万历十五年","黄仁宇","历史","中华书局",2019,2},
        {"978-7-108-06375-7","中国历代政治得失","钱穆","历史","生活·读书·新知三联书店",2018,2},
        {"978-7-208-16501-5","乡土中国","费孝通","社科","上海人民出版社",2020,2},
        {"978-7-300-26555-9","社会学概论新修","郑杭生","社科","中国人民大学出版社",2019,2},
        {"978-7-208-17133-6","置身事内：中国政府与经济发展","兰小欢","社科","上海人民出版社",2021,3},
        {"978-7-301-25691-2","经济学原理","N. 格里高利·曼昆","经济","北京大学出版社",2020,3},
        {"978-7-100-00646-0","国富论","亚当·斯密","经济","商务印书馆",2019,2},
        {"978-7-5494-1873-1","艺术的故事","E. H. 贡布里希","艺术","广西美术出版社",2019,2}
    };
    if(reset) {
        query("DELETE FROM holds");
        query("DELETE FROM loans");
        query("DELETE FROM copies");
        query("DELETE FROM books");
        qInfo()<<"existing catalogue cleared";
    }
    for (const auto &row : demo) {
        query("INSERT INTO books(isbn,title,author,category,publisher,pub_year) VALUES(?,?,?,?,?,?) "
              "ON DUPLICATE KEY UPDATE title=VALUES(title),author=VALUES(author),category=VALUES(category),publisher=VALUES(publisher),pub_year=VALUES(pub_year)",
              {row.isbn,row.title,row.author,row.category,row.publisher,row.year});
        auto id=first("SELECT id FROM books WHERE isbn=?",{row.isbn});
        int have=first("SELECT COUNT(*) FROM copies WHERE book=?",{id}).toInt();
        for(int i=have;i<row.copies;++i) query("INSERT INTO copies(book) VALUES(?)",{id});
    }
    qInfo()<<"seed done: %d books"<<int(sizeof(demo)/sizeof(demo[0]));
}

void httpRespond(QTcpSocket *socket, int code, const QByteArray &payload) {
    const char *reason = code==200?"OK":code==204?"No Content":code==404?"Not Found":"Bad Request";
    QByteArray head;
    head += "HTTP/1.1 " + QByteArray::number(code) + " " + reason + "\r\n";
    head += "Content-Type: application/json; charset=utf-8\r\n";
    head += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
    head += "Access-Control-Allow-Origin: *\r\n";
    head += "Access-Control-Allow-Methods: POST, GET, OPTIONS\r\n";
    head += "Access-Control-Allow-Headers: Content-Type\r\n";
    head += "Cache-Control: no-store\r\n";
    head += "Connection: close\r\n\r\n";
    socket->write(head);
    if(code!=204) socket->write(payload);
    socket->disconnectFromHost();
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    bool init=app.arguments().contains("--init");
    bool seed=app.arguments().contains("--seed");
    bool reseed=app.arguments().contains("--reseed");
    auto driver=qEnvironmentVariable("LIB_DB_DRIVER","QMYSQL");
    auto db=QSqlDatabase::addDatabase(driver);
    db.setHostName(qEnvironmentVariable("DB_HOST","127.0.0.1"));
    db.setPort(qEnvironmentVariableIntValue("DB_PORT")?qEnvironmentVariableIntValue("DB_PORT"):3306);
    db.setUserName(qEnvironmentVariable("DB_USER","root"));
    db.setPassword(qEnvironmentVariable("DB_PASSWORD"));
    if(driver=="QODBC") db.setDatabaseName(qEnvironmentVariable("LIB_ODBC_DSN"));
    else if(!init) db.setDatabaseName("campus_library");
    try {
        if(!db.open()) throw Failure{db.lastError().text()+" | Qt drivers: "+QSqlDatabase::drivers().join(", ")};
        if(init) {initialize();return 0;}
        QSqlQuery selectDatabase(db);
        if(!selectDatabase.exec("USE campus_library")) throw Failure{selectDatabase.lastError().text()};
        ensureSchema();
        if(reseed) { seedDemo(true); return 0; }
        if(seed) { seedDemo(false); return 0; }
    } catch(const Failure &e) {qCritical().noquote()<<e.message;return 1;}
    QTcpServer server;
    QObject::connect(&server,&QTcpServer::newConnection,&app,[&]{
        while(server.hasPendingConnections()) {
            auto s=server.nextPendingConnection();
            s->setReadBufferSize(65537);
            QTimer::singleShot(10000,s,[s]{s->disconnectFromHost();});
            QObject::connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
            QObject::connect(s,&QTcpSocket::readyRead,s,[s,&db]{
                if(s->bytesAvailable()>65536){s->abort();return;}
                if(!s->canReadLine()) return;
                Object response;
                try {
                    if(!db.transaction()) throw Failure{db.lastError().text()};
                    response=execute(QJsonDocument::fromJson(s->readLine()).object());
                    if(!db.commit()) throw Failure{db.lastError().text()};
                } catch(const Failure &e){db.rollback();response={{"error",e.message}};}
                s->write(QJsonDocument(response).toJson(QJsonDocument::Compact)+"\n");
                s->disconnectFromHost();
            });
        }
    });
    if(!server.listen(QHostAddress::LocalHost,8765)){qCritical()<<server.errorString();return 1;}

    QTcpServer http;
    QObject::connect(&http,&QTcpServer::newConnection,&app,[&]{
        while(http.hasPendingConnections()) {
            auto s=http.nextPendingConnection();
            s->setReadBufferSize(2*1024*1024);
            QTimer::singleShot(10000,s,[s]{s->disconnectFromHost();});
            QObject::connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
            auto buffer=QSharedPointer<QByteArray>::create();
            QObject::connect(s,&QTcpSocket::readyRead,s,[s,buffer,&db]{
                buffer->append(s->readAll());
                if(buffer->size()>2*1024*1024){s->abort();return;}
                int headEnd=buffer->indexOf("\r\n\r\n");
                if(headEnd<0) return;
                auto lines=buffer->left(headEnd).split('\n');
                auto requestLine=lines.value(0).trimmed().split(' ');
                QString method=QString::fromLatin1(requestLine.value(0)).toUpper();
                QString path=QString::fromLatin1(requestLine.value(1));
                int length=0;
                for(int i=1;i<lines.size();++i) {
                    auto line=lines[i].trimmed();
                    if(line.toLower().startsWith("content-length:"))
                        length=line.mid(15).trimmed().toInt();
                }
                if(buffer->size()<headEnd+4+length) return;
                QByteArray body=buffer->mid(headEnd+4,length);
                buffer->clear();

                if(method=="OPTIONS"){httpRespond(s,204,{});return;}
                if(method=="GET" && path=="/api/health"){httpRespond(s,200,R"({"ok":true})");return;}
                if(method!="POST" || path!="/api"){httpRespond(s,404,R"({"error":"not found"})");return;}

                Object response;
                try {
                    if(!db.transaction()) throw Failure{db.lastError().text()};
                    response=execute(QJsonDocument::fromJson(body).object());
                    if(!db.commit()) throw Failure{db.lastError().text()};
                } catch(const Failure &e) {
                    db.rollback();
                    response={{"error",e.message}};
                } catch(...) {
                    db.rollback();
                    response={{"error","请求处理失败"}};
                }
                httpRespond(s,200,QJsonDocument(response).toJson(QJsonDocument::Compact));
            });
        }
    });
    bool lan=qEnvironmentVariable("LIB_BIND","local")=="any";
    if(!http.listen(lan?QHostAddress::AnyIPv4:QHostAddress::LocalHost,8766)){qCritical()<<"HTTP:"<<http.errorString();return 1;}

    qInfo()<<"LibraryServer ready: 127.0.0.1:8765 | HTTP API:"<<(lan?"0.0.0.0":"127.0.0.1")<<":8766/api";
    return app.exec();
}

