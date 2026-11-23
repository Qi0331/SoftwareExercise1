#include "DBOperator.h"

DBOperator::DBOperator()
{   openFlag = false; }

void DBOperator::DBOpen()
{   if(!openFlag)
    {   dbcon = QSqlDatabase::addDatabase("QODBC");
        dbcon.setHostName("127.0.0.1");
        dbcon.setPort(3306);
        dbcon.setDatabaseName("StudentDBProODBC");  // 和 SQLTest 项目同数据库
        bool ok = dbcon.open();
        if(!ok)
            qDebug() << "Error, StudentDBPro 数据库文件打开失败！";
        else
        {   qDebug() << "Sucess, StudentDBPro 数据库文件成功打开！";
            openFlag = true;
        }
    }
}

/*
void DBOperator::DBOpen()
{   QString dsn;
    if(!openFlag)
    {   dbcon = QSqlDatabase::addDatabase("QODBC");
        dsn = QString("DRIVER={Microsoft Access Driver (*.mdb, *.accdb)};FIL={MS Access};DBQ=c:/qtsrc/StudentDBPro/persondb.mdb");
        dbcon.setDatabaseName(dsn);
        bool ok = dbcon.open();
        if(!ok)
            qDebug() << "错误, PersonDB 数据库文件打开失败！";
        openFlag = true;
    }
}
*/

void DBOperator::DBClose()
{   dbcon.close();
}

QSqlQuery DBOperator::DBGetData(QString sqlstr)
{   QSqlQuery query = QSqlQuery(dbcon);
    query.exec(sqlstr);
    return query;
}
