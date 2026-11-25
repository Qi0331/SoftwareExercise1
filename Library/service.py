"""Campus library HTTP service. All circulation operations share one transactional lock."""
import argparse
import hashlib
import hmac
import json
import os
import secrets
import threading
import time
from datetime import datetime, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pymysql
from pymysql.cursors import DictCursor


def connect(database=True):
    return pymysql.connect(host=os.getenv("DB_HOST", "127.0.0.1"),
        port=int(os.getenv("DB_PORT", "3306")), user=os.getenv("DB_USER", "root"),
        password=os.environ["DB_PASSWORD"], database="campus_library" if database else None,
        charset="utf8mb4", cursorclass=DictCursor)


def password_hash(password, salt=None):
    salt = salt or secrets.token_bytes(16)
    return salt.hex() + hashlib.pbkdf2_hmac("sha256", password.encode(), salt, 300000).hex()


def initialize():
    with connect(False) as db, db.cursor() as c:
        for statement in Path(__file__).with_name("schema.sql").read_text(encoding="utf-8").split(";"):
            if statement.strip():
                c.execute(statement)
        for name, role in [("admin","admin"), ("reader1","reader"), ("reader2","reader"), ("reader3","reader")]:
            c.execute("SELECT id FROM users WHERE name=%s", (name,))
            if not c.fetchone():
                password = secrets.token_urlsafe(10)
                c.execute("INSERT INTO users(name,password_hash,role) VALUES(%s,%s,%s)",
                          (name,password_hash(password),role))
                print(name, password)
        c.execute("INSERT IGNORE INTO books(isbn,title,author) VALUES('DEMO-001','数据库系统导论','课程演示')")
        if c.rowcount:
            c.executemany("INSERT INTO copies(book) VALUES(%s)", [(c.lastrowid,)]*2)
        db.commit()


def positive(value, maximum=10000, minimum=1):
    try:
        number = int(str(value))
    except (TypeError, ValueError):
        raise ValueError("请输入整数")
    if not minimum <= number <= maximum:
        raise ValueError(f"数值范围为 {minimum} 到 {maximum}")
    return number


def field(data, key, length):
    value = data.get(key)
    if not isinstance(value,str) or not 1 <= len(value.strip()) <= length:
        raise ValueError("字段为空或过长：" + key)
    return value.strip()


def allocate(c, now, hours):
    c.execute("DELETE FROM holds WHERE expires<=%s", (now,))
    c.execute("SELECT id,book FROM holds WHERE copy IS NULL ORDER BY id")
    for hold in c.fetchall():
        c.execute("""SELECT id FROM copies WHERE book=%s
            AND id NOT IN (SELECT copy FROM loans WHERE returned IS NULL)
            AND id NOT IN (SELECT copy FROM holds WHERE copy IS NOT NULL) ORDER BY id LIMIT 1""",(hold["book"],))
        copy = c.fetchone()
        if copy:
            c.execute("UPDATE holds SET copy=%s,expires=%s WHERE id=%s",
                      (copy["id"],now+timedelta(hours=hours),hold["id"]))


def operation(c, action, data, user):
    uid, admin = user["id"], user["role"] == "admin"
    c.execute("SELECT * FROM rules WHERE id=1 FOR UPDATE")
    rules = c.fetchone()
    now = datetime.now().replace(microsecond=0)
    allocate(c, now, rules["hold_hours"])
    if action == "view":
        queries = {
          "books": """SELECT b.id AS 书目号,b.isbn AS ISBN,b.title AS 书名,b.author AS 作者,
          COUNT(p.id) AS 总册数,COUNT(CASE WHEN l.id IS NULL AND h.id IS NULL THEN p.id END) AS 可借
          FROM books b LEFT JOIN copies p ON p.book=b.id LEFT JOIN loans l ON l.active_copy=p.id
          LEFT JOIN holds h ON h.copy=p.id GROUP BY b.id ORDER BY b.id""",
          "loans": """SELECT l.id AS 借阅号,u.name AS 读者,b.title AS 书名,p.id AS 馆藏号,
          l.borrowed AS 借出,l.due AS 到期,l.returned AS 归还,l.renewals AS 续借次数,
          CASE WHEN returned IS NOT NULL THEN '已归还' WHEN due<NOW() THEN '已逾期'
          WHEN due<=DATE_ADD(NOW(),INTERVAL 3 DAY) THEN '即将到期' ELSE '借阅中' END AS 状态
          FROM loans l JOIN users u ON u.id=l.reader JOIN copies p ON p.id=l.copy JOIN books b ON b.id=p.book""",
          "holds": """SELECT h.id AS 预约号,u.name AS 读者,b.title AS 书名,h.copy AS 保留馆藏号,h.expires AS 保留至
          FROM holds h JOIN users u ON u.id=h.reader JOIN books b ON b.id=h.book"""}
        if not admin:
            queries["loans"] += " WHERE l.reader=%s"
            queries["holds"] += " WHERE h.reader=%s"
        else:
            queries.update(users="SELECT id AS 编号,name AS 账号,role AS 角色 FROM users",
              stats="""SELECT b.title AS 书名,b.isbn AS ISBN,COUNT(l.id) AS 借阅量 FROM books b
              LEFT JOIN copies p ON p.book=b.id LEFT JOIN loans l ON l.copy=p.id GROUP BY b.id ORDER BY COUNT(l.id) DESC,b.id""")
        result = {"rules":rules}
        for key, sql in queries.items():
            c.execute(sql,(uid,) if "%s" in sql else ())
            result[key] = c.fetchall()
        return result
    if action in ("book","copies","user","rules"):
        if not admin:
            raise ValueError("需要管理员权限")
        if action == "rules":
            keys = ("max_books","days","renew_count","renew_days","hold_hours")
            values = [positive(data.get(k),3650,0 if k=="renew_count" else 1) for k in keys]
            c.execute("UPDATE rules SET max_books=%s,days=%s,renew_count=%s,renew_days=%s,hold_hours=%s WHERE id=1",values)
        elif action == "user":
            c.execute("INSERT INTO users(name,password_hash,role) VALUES(%s,%s,'reader')",
                      (field(data,"name",64),password_hash(field(data,"password",128))))
        elif action == "book":
            c.execute("""INSERT INTO books(isbn,title,author) VALUES(%s,%s,%s)
                      ON DUPLICATE KEY UPDATE title=VALUES(title),author=VALUES(author)""",
                      (field(data,"isbn",32),field(data,"title",160),field(data,"author",120)))
        else:
            c.executemany("INSERT INTO copies(book) VALUES(%s)",[(positive(data["id"]),)]*positive(data["count"],100))
    elif admin:
        raise ValueError("请使用读者账号办理借阅")
    elif action in ("borrow","reserve"):
        book = positive(data["id"])
        c.execute("SELECT id FROM copies WHERE book=%s AND id NOT IN (SELECT copy FROM loans WHERE returned IS NULL) AND id NOT IN (SELECT copy FROM holds WHERE copy IS NOT NULL) ORDER BY id LIMIT 1",(book,))
        free = c.fetchone()
        c.execute("SELECT id,copy FROM holds WHERE reader=%s AND book=%s",(uid,book))
        hold = c.fetchone()
        if action == "reserve":
            if free or hold:
                raise ValueError("有可借馆藏或已预约")
            c.execute("SELECT id FROM copies WHERE book=%s LIMIT 1",(book,))
            if not c.fetchone():
                raise ValueError("该书尚未入藏")
            c.execute("INSERT INTO holds(reader,book) VALUES(%s,%s)",(uid,book))
        else:
            copy = (hold or {}).get("copy") or (free or {}).get("id")
            if not copy:
                raise ValueError("暂无可借馆藏")
            c.execute("SELECT COUNT(*) AS n FROM loans WHERE reader=%s AND returned IS NULL",(uid,))
            if c.fetchone()["n"] >= rules["max_books"]:
                raise ValueError("已达借阅上限")
            c.execute("INSERT INTO loans(reader,copy,borrowed,due) VALUES(%s,%s,%s,%s)",
                      (uid,copy,now,now+timedelta(days=rules["days"])))
            if hold:
                c.execute("DELETE FROM holds WHERE id=%s",(hold["id"],))
    elif action in ("return","renew"):
        c.execute("""SELECT l.*,p.book FROM loans l JOIN copies p ON p.id=l.copy
                  WHERE l.id=%s AND reader=%s AND returned IS NULL""",(positive(data["id"]),uid))
        loan = c.fetchone()
        if not loan:
            raise ValueError("请选择自己的未归还记录")
        if action=="return":
            c.execute("UPDATE loans SET returned=%s WHERE id=%s",(now,loan["id"]))
        else:
            c.execute("SELECT id FROM holds WHERE book=%s AND reader<>%s LIMIT 1",(loan["book"],uid))
            if c.fetchone() or loan["due"]<now or loan["renewals"]>=rules["renew_count"]:
                raise ValueError("已逾期、有人预约或续借次数已用完")
            c.execute("UPDATE loans SET due=%s,renewals=renewals+1 WHERE id=%s",
                      (loan["due"]+timedelta(days=rules["renew_days"]),loan["id"]))
    elif action=="cancel":
        c.execute("DELETE FROM holds WHERE id=%s AND reader=%s",(positive(data["id"]),uid))
        if not c.rowcount:
            raise ValueError("预约不存在")
    else:
        raise ValueError("未知操作")
    allocate(c,now,rules["hold_hours"])
    return {}


sessions = {}
lock = threading.Lock()


class API(BaseHTTPRequestHandler):
    def do_POST(self):
        status = 200
        try:
            size = positive(self.headers.get("Content-Length"),16384)
            data = json.loads(self.rfile.read(size))
            action = self.path.strip("/")
            if not isinstance(data,dict):
                raise ValueError("请求格式错误")
            with connect() as db, db.cursor() as c:
                if action=="login":
                    c.execute("SELECT * FROM users WHERE name=%s",(field(data,"name",64),))
                    u = c.fetchone()
                    if not u or not hmac.compare_digest(u["password_hash"],password_hash(field(data,"password",128),bytes.fromhex(u["password_hash"][:32]))):
                        raise ValueError("账号或密码错误")
                    token = secrets.token_urlsafe(32)
                    with lock:
                        for expired in [k for k,v in sessions.items() if v[1]<time.time()]:
                            del sessions[expired]
                        sessions[token] = ({"id":u["id"],"role":u["role"]},time.time()+28800)
                    result = {"token":token,"role":u["role"]}
                else:
                    token = self.headers.get("Authorization","")
                    with lock:
                        session = sessions.get(token)
                    if not session or session[1]<time.time():
                        raise ValueError("请重新登录")
                    result = operation(c,action,data,session[0])
                db.commit()
        except (ValueError,KeyError) as e:
            status,result = 400,{"error":str(e)}
        except pymysql.IntegrityError:
            status,result = 409,{"error":"账号重复或关联记录不存在"}
        except pymysql.MySQLError as e:
            print("MySQL error",e.args[0],flush=True)
            status,result = 503,{"error":"数据库暂时不可用，请检查服务端配置"}
        body = json.dumps(result,default=str,ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type","application/json; charset=utf-8")
        self.send_header("Content-Length",str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--init",action="store_true")
    args = parser.parse_args()
    if "DB_PASSWORD" not in os.environ:
        parser.error("请先设置 DB_PASSWORD")
    if args.init:
        initialize()
    else:
        print("服务地址 http://127.0.0.1:8765",flush=True)
        ThreadingHTTPServer(("127.0.0.1",8765),API).serve_forever()
