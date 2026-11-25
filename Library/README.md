# 校园图书馆运行与联调

客户端使用 Python 和 PyQt6，服务端通过本机 HTTP 接收 JSON，使用 PyMySQL 访问 MySQL 8。准备 Python 3.10 或以上及运行中的 MySQL 8。以下命令在本目录的 PowerShell 执行。

```powershell
py -m venv .venv
.\.venv\Scripts\python -m pip install -r requirements.txt
$env:DB_USER = 'root'
$env:DB_PASSWORD = [System.Net.NetworkCredential]::new('', (Read-Host 'MySQL 密码' -AsSecureString)).Password
.\.venv\Scripts\python service.py --init
.\.venv\Scripts\python service.py
```

初始化创建 campus_library 数据库，需要建库建表权限。初次运行输出 admin、reader1、reader2、reader3 的随机密码，请保存。再次初始化会保留已有账号和数据。DB_HOST 和 DB_PORT 默认 127.0.0.1 和 3306。运行服务时可改用仅有该库读写权限的 MySQL 账号。

在本目录另开 PowerShell，执行下列命令。重复打开即可同时演示两种角色。

```powershell
.\.venv\Scripts\python client.py
```

管理员在馆藏检索页登记书目，选择书目后新增馆藏册。相同 ISBN 可更新书名与作者。在账号管理页创建读者、修改借阅规则。读者按书名、作者或 ISBN 搜索，选中行后借书或预约，在对应页归还、续借和取消预约。其他窗口点击「刷新数据」获取最新状态。预约到期在下一次业务访问时处理。到期前三天显示提醒。

## 接口与数据

所有接口使用 POST，参数为 JSON 对象。登录之后请求头 Authorization 传入登录返回的 token。成功返回 JSON，失败返回含 error 的对象。令牌有效八小时，重启服务后重新登录。

| 路径 | 参数 | 权限及用途 |
|---|---|---|
| /login | name,password | 返回角色与 token |
| /view | 空对象 | 馆藏、本人借阅和预约；管理员可查全部记录、账号和排行 |
| /book | isbn,title,author | 管理员登记或更新书目 |
| /copies | id,count | 管理员按书目号增加馆藏册 |
| /user | name,password | 管理员创建读者 |
| /rules | max_books,days,renew_count,renew_days,hold_hours | 管理员设置规则 |
| /borrow、/reserve | id | 读者按书目号借阅或预约 |
| /renew、/return | id | 读者按借阅号续借或归还 |
| /cancel | id | 读者按预约号取消预约 |

schema.sql 列出全部表和约束。books 表示书目，copies 表示实体册，loans 保留借阅历史，holds 的自增编号确定排队顺序。服务端先锁定规则行，再分配副本、检查资格并提交整个事务，适用于本机课程演示规模。loans.active_copy 唯一约束防止同册出现两条未归还记录。

## 验收

在独立测试库实例启动本服务，设置 LIBRARY_ADMIN_PASSWORD 为该实例的管理员应用账号密码，执行 `.\.venv\Scripts\python smoke.py`。该脚本会新增测试账号、书目和借阅记录。测试使用默认规则。手工演示可使用初始书目的两册，分别借出后用第三个账号预约，再归还一册观察保留状态。管理员可在借阅排行核对次数。
