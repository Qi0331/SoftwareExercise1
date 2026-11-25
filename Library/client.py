import json
import sys
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from PyQt6.QtCore import Qt
from PyQt6.QtWidgets import (QApplication, QDialog, QDialogButtonBox, QFormLayout,
    QHBoxLayout, QHeaderView, QLabel, QLineEdit, QMainWindow, QMessageBox,
    QPushButton, QSpinBox, QTabWidget, QTableWidget, QTableWidgetItem,
    QVBoxLayout, QWidget, QAbstractItemView)


def request(action, data, token=""):
    req = Request("http://127.0.0.1:8765/"+action,json.dumps(data).encode(),
                  {"Content-Type":"application/json","Authorization":token})
    try:
        with urlopen(req,timeout=5) as response:
            return json.load(response)
    except HTTPError as e:
        raise ValueError(json.load(e)["error"]) from e
    except (URLError,TimeoutError,OSError) as e:
        raise ValueError("连接失败，请确认本机服务端已启动，然后刷新。") from e


def form(parent,title,fields):
    dialog = QDialog(parent)
    dialog.setWindowTitle(title)
    layout = QFormLayout(dialog)
    widgets = {}
    for key,label,value in fields:
        if isinstance(value,int):
            widget = QSpinBox()
            widget.setRange(0 if key=="renew_count" else 1,100 if key=="count" else 3650)
            widget.setValue(value)
        else:
            widget = QLineEdit(value)
            if key=="password":
                widget.setEchoMode(QLineEdit.EchoMode.Password)
        layout.addRow(label,widget)
        widgets[key] = widget
    buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
    buttons.accepted.connect(dialog.accept)
    buttons.rejected.connect(dialog.reject)
    layout.addRow(buttons)
    if dialog.exec():
        return {k:w.value() if isinstance(w,QSpinBox) else w.text() for k,w in widgets.items()}


class Library(QMainWindow):
    def __init__(self,login,name):
        super().__init__()
        self.token = login["token"]
        admin = login["role"]=="admin"
        self.tables = {}
        self.data = {}
        self.setWindowTitle("校园图书馆 · "+name)
        self.resize(1000,620)
        root = QWidget()
        self.setCentralWidget(root)
        layout = QVBoxLayout(root)
        heading = QHBoxLayout()
        layout.addLayout(heading)
        heading.addWidget(QLabel("馆藏管理工作台" if admin else "读者借阅中心"))
        heading.addStretch()
        refresh = QPushButton("刷新数据")
        refresh.clicked.connect(self.refresh)
        heading.addWidget(refresh)
        self.tabs = QTabWidget()
        layout.addWidget(self.tabs)
        definitions = [
            ("books","馆藏检索",[("登记 / 更新书目","book"),("新增馆藏册","copies")] if admin else [("借书","borrow"),("预约","reserve")]),
            ("loans","借阅记录",[] if admin else [("归还","return"),("续借","renew")]),
            ("holds","预约记录",[] if admin else [("取消预约","cancel")])]
        if admin:
            definitions.extend([("users","账号管理",[("新建读者","user"),("借阅规则","rules")]),("stats","借阅排行",[])])
        for key,title,actions in definitions:
            page = QWidget()
            area = QVBoxLayout(page)
            if key=="books":
                self.search = QLineEdit()
                self.search.setPlaceholderText("搜索书名、作者或 ISBN")
                self.search.textChanged.connect(self.render)
                area.addWidget(self.search)
            table = QTableWidget()
            table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
            table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
            table.setSelectionMode(QAbstractItemView.SelectionMode.SingleSelection)
            table.setAlternatingRowColors(True)
            table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
            table.horizontalHeader().setStretchLastSection(True)
            area.addWidget(table)
            self.tables[key] = table
            bar = QHBoxLayout()
            area.addLayout(bar)
            for label,action in actions:
                button = QPushButton(label)
                button.clicked.connect(lambda _,a=action,k=key:self.act(a,k))
                bar.addWidget(button)
            bar.addStretch()
            self.tabs.addTab(page,title)
        self.refresh()

    def refresh(self):
        try:
            self.data = request("view",{},self.token)
            self.render()
            self.statusBar().showMessage("数据已更新")
        except ValueError as e:
            QMessageBox.warning(self,"刷新失败",str(e))

    def render(self):
        for key,table in self.tables.items():
            rows = self.data.get(key,[])
            columns = list(rows[0]) if rows else []
            if key=="books":
                term = self.search.text().strip().casefold()
                rows = [r for r in rows if any(term in str(v).casefold() for v in r.values())]
            table.clear()
            table.setColumnCount(len(columns))
            table.setHorizontalHeaderLabels(columns)
            table.setRowCount(len(rows))
            for i,row in enumerate(rows):
                for j,column in enumerate(columns):
                    table.setItem(i,j,QTableWidgetItem(str(row[column]) if row[column] is not None else "—"))

    def act(self,action,key):
        try:
            data = {}
            if action=="book":
                fields = [("isbn","ISBN（相同则更新）",""),("title","书名",""),("author","作者","")]
            elif action=="user":
                fields = [("name","账号",""),("password","初始密码","")]
            elif action=="rules":
                labels = {"max_books":"借阅上限（册）","days":"借期（天）","renew_count":"续借次数",
                          "renew_days":"续借延长（天）","hold_hours":"预约保留（小时）"}
                if "rules" not in self.data:
                    raise ValueError("请先刷新数据")
                fields = [(k,v,self.data["rules"][k]) for k,v in labels.items()]
            else:
                table = self.tables[key]
                row = table.currentRow()
                if row<0:
                    raise ValueError("请先选择一条记录")
                data["id"] = int(table.item(row,0).text())
                fields = [("count","新增册数",1)] if action=="copies" else []
            if fields:
                values = form(self,"填写信息",fields)
                if values is None:
                    return
                data.update(values)
            request(action,data,self.token)
            self.refresh()
            self.statusBar().showMessage("操作成功")
        except ValueError as e:
            QMessageBox.warning(self,"操作提示",str(e))


if __name__=="__main__":
    app = QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setStyleSheet("QWidget{font:10pt 'Microsoft YaHei UI';} QPushButton{padding:6px 14px;} QLineEdit{padding:6px;} QTabBar::tab{padding:8px 16px;} QHeaderView::section{padding:6px;background:#e5eff0;border:0;} QTableWidget{alternate-background-color:#f2f7f7;}")
    while True:
        credentials = form(None,"校园图书馆 · 登录",[("name","账号",""),("password","密码","")])
        if not credentials:
            sys.exit()
        try:
            login = request("login",credentials)
            break
        except ValueError as e:
            QMessageBox.warning(None,"登录失败",str(e))
    window = Library(login,credentials["name"])
    window.show()
    sys.exit(app.exec())
