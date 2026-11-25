"""Run against a running service and a disposable database; creates unique demo records."""
import os
from concurrent.futures import ThreadPoolExecutor
from uuid import uuid4

from client import Library, QApplication, request


def login(name,password):
    return request("login",{"name":name,"password":password})


def run():
    suffix = uuid4().hex[:10]
    admin = login("admin",os.environ["LIBRARY_ADMIN_PASSWORD"])
    def manage(action,**data):
        return request(action,data,admin["token"])
    readers = []
    for i in range(3):
        name = f"test-{suffix}-{i}"
        manage("user",name=name,password=suffix)
        readers.append(login(name,suffix))
    manage("book",isbn=suffix,title="联调测试",author="测试")
    book = next(b["书目号"] for b in manage("view")["books"] if b["ISBN"]==suffix)
    manage("copies",id=book,count=1)
    def act(i,action,**data):
        return request(action,data,readers[i]["token"])
    def borrow(i):
        try:
            act(i,"borrow",id=book)
            return True
        except ValueError as e:
            assert "暂无可借" in str(e)
            return False
    with ThreadPoolExecutor(2) as pool:
        results = list(pool.map(borrow,[0,1]))
    assert sum(results)==1
    winner = results.index(True)
    waiting = 1-winner
    loan = act(winner,"view")["loans"][0]["借阅号"]
    act(winner,"renew",id=loan)
    act(waiting,"reserve",id=book)
    act(2,"reserve",id=book)
    try:
        act(winner,"renew",id=loan)
    except ValueError:
        pass
    else:
        raise AssertionError("续借应失败")
    act(winner,"return",id=loan)
    hold = act(waiting,"view")["holds"][0]
    assert hold["保留馆藏号"] and not borrow(2)
    act(waiting,"cancel",id=hold["预约号"])
    assert borrow(2)
    assert next(r["借阅量"] for r in manage("view")["stats"] if r["ISBN"]==suffix)==2
    app = QApplication([])
    for credentials in (admin,readers[2]):
        window = Library(credentials,"验收测试")
        assert window.tables["books"].rowCount()>0
        window.close()
    print("通过：并发借阅、归还、预约顺延、续借、统计及双角色 Qt 界面")


if __name__=="__main__":
    run()
