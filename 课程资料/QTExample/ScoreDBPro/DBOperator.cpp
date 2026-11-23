#include "DBOperator.h"

DBOperator::DBOperator()
{   openFlag = false; }

void DBOperator::DBOpen()
{   if(!openFlag)
    {   dbcon = QSqlDatabase::addDatabase("QODBC");    // ODBC 驱动
        dbcon.setHostName("127.0.0.1");                // MySQL 服务器ip地址，本机
        dbcon.setPort(3306);                           // 端口号，默认
        dbcon.setDatabaseName("StudentScoreODBC");     // ODBC 数据源名称
        bool ok = dbcon.open();
        if(!ok)
            qDebug() << "Error,  StudentScoreDB 数据库文件打开失败！";
        else
        {   qDebug() << "Sucess, StudentScoreDB 数据库文件打开成功！";
            openFlag = true;
        }
    }
}

/*
void DBOperator::DBOpen()
{   QString dsn;
    if(!openFlag)
    {   dbcon = QSqlDatabase::addDatabase("QODBC");
        dsn = QString("DRIVER={Microsoft Access Driver (*.mdb, *.accdb)};FIL={MS Access};DBQ=c:/qtsrc/ScoreDBPro/StudentScoreDB.mdb");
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
