# 图书馆 C++ 工程

Qt 6 桌面工程包含 LibraryServer、LibraryClient（读者）和 LibraryAdmin（馆员）。同级 LibraryWeb 目录包含手机与桌面浏览器页面。服务端使用本机 MySQL 8，Qt 客户端连接 TCP 8765，网页访问 HTTP 8766。

## 运行与开发

下载 [Windows 测试版](https://github.com/Qi0331/SoftwareExercise1/releases/latest)，解压后按[使用说明](使用说明-测试版.md)启动。

在 Qt Creator 打开 CMakeLists.txt，选择支持 Widgets、Network、Sql 的 Qt 6 桌面工具链并构建三个目标。也可以执行：

```sh
cmake -S LibraryCpp -B build
cmake --build build --config Release
```

运行时需要与工具链匹配的 Qt 平台插件、QMYSQL 驱动和客户端连接库。先设置 DB_USER、DB_PASSWORD，首次执行 LibraryServer --init，按需执行 LibraryServer --seed，然后启动 LibraryServer。桌面端打开对应可执行文件。浏览器端由 Serve-Web.cmd 提供页面。手机联网按测试版使用说明配置。
