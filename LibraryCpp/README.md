# 校园图书馆 · C++ 版

Qt Widgets 客户端与 Qt Network 服务端均使用 C++17。MySQL 8 保存书目、实体册、用户、借阅、预约和规则。客户端只连接本机 8765，数据库连接由服务端负责。

## 第一次安装 MySQL

1. 打开课程资料 QT大作业 / MySQL 中的 mysql-installer-community-8.0.18.0.msi。选择 Server Only，依次 Next、Execute。
2. 保留 TCP/IP 和端口 3306，设置 root 密码并自己保存。保留 Windows Service 和自动启动，执行配置直至完成。
3. 如需查看服务，按 Win+R 输入 services.msc，找到 MySQL80（以安装时设置的名称为准），确认状态为正在运行。

## 在这台电脑上运行

双击项目根目录 Start-Library.cmd，在提示处输入 MySQL 的 root 密码并回车。脚本会先初始化数据库，再启动服务。第一次会打印 admin、reader1、reader2、reader3 及对应的随机登录密码，及时保存。再次运行会保留数据和现有密码。保持服务端窗口打开。

双击「运行程序」目录内的 LibraryClient.exe，以 reader1 登录。从馆藏检索选中《数据库系统导论》，点击借书，然后在借阅记录中归还或续借。再开一个客户端，以 admin 登录可录入书目、增加实体册、新建读者和配置规则。不同窗口点击刷新数据查看对方刚完成的操作。

预约演示可让两个读者分别借走演示书的两册，第三位预约，再归还第一册。刷新预约页会显示为第三位保留的馆藏号与截止时间。超时顺延在下一次业务请求时处理。到期前三天显示提醒。退出时先关闭客户端，再在服务端窗口按 Ctrl+C。

## 第一次查看数据库

在 Windows 开始菜单打开 MySQL 8.0 Command Line Client，输入安装时设置的 root 密码。看到 mysql> 后逐条输入以下命令，每条 SQL 末尾保留分号。

```sql
SHOW DATABASES;
USE campus_library;
SHOW TABLES;
SELECT id, isbn, title, author FROM books;
SELECT id, reader, copy, borrowed, due, returned FROM loans ORDER BY id DESC;
```

books 的一行是一种书，copies 的一行是一本有独立编号的实体书。借书会在 loans 里增加一行，归还后同一行的 returned 由 NULL 变为归还时间。输入 exit 退出命令行，MySQL 服务继续运行。

## 从源码构建

在 Qt Creator 打开 CMakeLists.txt，选择 Qt 6 桌面 C++ Kit，构建 LibraryClient 和 LibraryServer。命令行也可执行 cmake -S . -B build 和 cmake --build build。Windows 使用与 Kit 架构匹配的 Qt 平台插件、QMYSQL 插件及其连接库。已打包的本地运行目录自带这些依赖。

服务端读取 DB_HOST、DB_PORT、DB_USER、DB_PASSWORD（默认地址 127.0.0.1:3306，默认用户 root）。首次用有建库权限的账号运行 LibraryServer --init，之后可使用具有 campus_library 读写权限的账号运行 LibraryServer。也支持通过 LIB_DB_DRIVER=QODBC 与 LIB_ODBC_DSN 指定已配置的 MySQL ODBC 数据源。

客户端入口和页面在 client.cpp；服务端协议、权限检查和事务在 server.cpp；schema.sql 定义六张表和演示规则。协议为一条 TCP 连接发送一行 UTF-8 JSON，返回一行 JSON。登录发 op、name、password，后续请求携带 token。借还流程先锁定规则行再修改库存、预约与借阅，active_copy 唯一约束进一步限制重复借出。

## 常见问题

- Access denied 通常表示 MySQL 用户名或密码不正确。启动脚本中输入安装时设置的 root 密码，客户端登录使用初始化打印的图书馆账号密码。
- Can't connect to server 时检查 MySQL 服务和端口；客户端显示连接失败时检查 LibraryServer 窗口。
- 端口 8765 被占用时先关闭已有的图书馆服务端，旧 Python 版也使用该端口。
- 看不到 campus_library 时先运行一次初始化。GitHub 保存源码，本机「运行程序」目录为已经编译的 Windows 程序。
