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

int number(const Object &p, QString key, int max=INT_MAX, int min=1) {
    bool ok=false;
    int n=p.value(key).toVariant().toString().toInt(&ok);
    if(!ok || n<min || n>max) throw Failure{"无效数值："+key};
    return n;
}

QByteArray digest(const QString &password,QByteArray salt) {
    return salt.toHex()+QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256,password.toUtf8(),salt,300000,32).toHex();
}

void createUser(const QString &name,const QString &password,const QString &role) {
    query("INSERT INTO users(name,password_hash,role) VALUES(?,?,?)",
          {name,QString::fromLatin1(digest(password,QUuid::createUuid().toRfc4122())),role});
}

void initialize() {
    QFile file(":/schema.sql");
    if(!file.open(QIODevice::ReadOnly)) throw Failure{"无法读取建库脚本"};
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
        auto q=query("SELECT id,password_hash,role FROM users WHERE name=?",{field(p,"name",64)});
        if(!q.next() || digest(field(p,"password",128),QByteArray::fromHex(q.value(1).toByteArray().left(32)))!=q.value(1).toByteArray())
            throw Failure{"账号或密码错误"};
        auto token=QUuid::createUuid().toString(QUuid::Id128);
        bool admin=q.value(2).toString()=="admin";
        auto now=QDateTime::currentSecsSinceEpoch();
        sessions.removeIf([now](auto it){return it.value().until<=now;});
        sessions.insert(token,{q.value(0).toInt(),admin,now+28800});
        return {{"token",token},{"admin",admin}};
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
        out["books"]=rows("SELECT b.id,b.isbn,b.title,b.author,COUNT(c.id),COUNT(CASE WHEN l.id IS NULL AND h.id IS NULL THEN c.id END) FROM books b LEFT JOIN copies c ON c.book=b.id LEFT JOIN loans l ON l.active_copy=c.id LEFT JOIN holds h ON h.copy=c.id GROUP BY b.id ORDER BY b.id");
        QString filter=session.admin?"":" WHERE u.id=?";
        QVariantList args=session.admin?QVariantList{}:QVariantList{user};
        out["loans"]=rows("SELECT l.id,u.name,b.title,c.id,l.borrowed,l.due,l.returned,l.renewals,CASE WHEN returned IS NOT NULL THEN '已归还' WHEN due<NOW() THEN '已逾期' WHEN due<=TIMESTAMPADD(DAY,3,NOW()) THEN '即将到期' ELSE '借阅中' END FROM loans l JOIN copies c ON c.id=l.copy JOIN books b ON b.id=c.book JOIN users u ON u.id=l.reader"+filter+" ORDER BY l.id DESC",args);
        out["holds"]=rows("SELECT h.id,u.name,b.title,h.copy,h.expires FROM holds h JOIN users u ON u.id=h.reader JOIN books b ON b.id=h.book"+filter+" ORDER BY h.id",args);
        if(session.admin) {
            out["users"]=rows("SELECT id,name,role FROM users ORDER BY id");
            out["stats"]=rows("SELECT b.title,b.isbn,COUNT(l.id) FROM books b LEFT JOIN copies c ON c.book=b.id LEFT JOIN loans l ON l.copy=c.id GROUP BY b.id ORDER BY COUNT(l.id) DESC,b.id");
        }
        return out;
    }
    if(session.admin) {
        if(op=="book") query("INSERT INTO books(isbn,title,author) VALUES(?,?,?) ON DUPLICATE KEY UPDATE title=VALUES(title),author=VALUES(author)",{field(p,"isbn",32),field(p,"title",160),field(p,"author",120)});
        else if(op=="copies") {
            int count=number(p,"count",100),book=number(p,"id");
            for(int i=0;i<count;++i) query("INSERT INTO copies(book) VALUES(?)",{book});
        } else if(op=="user") createUser(field(p,"name",64),field(p,"password",128),"reader");
        else if(op=="rules") query("UPDATE rules SET max_books=?,days=?,renew_count=?,renew_days=?,hold_hours=? WHERE id=1",{number(p,"max_books",3650),number(p,"days",3650),number(p,"renew_count",3650,0),number(p,"renew_days",3650),number(p,"hold_hours",3650)});
        else throw Failure{"管理员操作无效"};
    } else {
        int id=number(p,"id");
        if(op=="borrow" || op=="reserve") {
            auto free=first("SELECT id FROM copies WHERE book=? AND id NOT IN (SELECT active_copy FROM loans WHERE active_copy IS NOT NULL) AND id NOT IN (SELECT copy FROM holds WHERE copy IS NOT NULL) ORDER BY id LIMIT 1",{id});
            auto hold=query("SELECT id,copy FROM holds WHERE book=? AND reader=?",{id,user});
            bool reserved=hold.next();
            if(op=="reserve") {
                if(reserved || free.isValid() || !first("SELECT id FROM copies WHERE book=? LIMIT 1",{id}).isValid()) throw Failure{"已有预约、有可借册或尚未入藏"};
                query("INSERT INTO holds(reader,book) VALUES(?,?)",{user,id});
            } else {
                auto copy=reserved && !hold.value(1).isNull()?hold.value(1):free;
                if(!copy.isValid()) throw Failure{"暂无可借馆藏"};
                if(first("SELECT COUNT(*) FROM loans WHERE reader=? AND returned IS NULL",{user}).toInt()>=r[0].toInt()) throw Failure{"已达借阅上限"};
                query("INSERT INTO loans(reader,copy,borrowed,due) VALUES(?,?,NOW(),TIMESTAMPADD(DAY,?,NOW()))",{user,copy,r[1].toInt()});
                if(reserved) query("DELETE FROM holds WHERE id=?",{hold.value(0)});
            }
        } else if(op=="return" || op=="renew") {
            auto q=query("SELECT c.book,l.due>=NOW(),l.renewals FROM loans l JOIN copies c ON c.id=l.copy WHERE l.id=? AND reader=? AND returned IS NULL",{id,user});
            if(!q.next()) throw Failure{"请选择自己的未归还记录"};
            if(op=="return") query("UPDATE loans SET returned=NOW() WHERE id=?",{id});
            else {
                if(!q.value(1).toBool() || q.value(2).toInt()>=r[2].toInt() || first("SELECT id FROM holds WHERE book=? AND reader<>? LIMIT 1",{q.value(0),user}).isValid()) throw Failure{"已逾期、有人预约或续借次数已用完"};
                query("UPDATE loans SET due=TIMESTAMPADD(DAY,?,due),renewals=renewals+1 WHERE id=?",{r[3].toInt(),id});
            }
        } else if(op=="cancel") {
            if(query("DELETE FROM holds WHERE id=? AND reader=?",{id,user}).numRowsAffected()!=1) throw Failure{"预约不存在"};
        } else throw Failure{"读者操作无效"};
    }
    allocate();
    return {};
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    bool init=app.arguments().contains("--init");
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
    qInfo()<<"LibraryServer ready: 127.0.0.1:8765";
    return app.exec();
}
