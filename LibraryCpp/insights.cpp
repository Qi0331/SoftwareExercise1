#include "insights.h"
#include <algorithm>

// Called inside the initialization transaction. IDs remain stable across reruns.
void expandCatalog() {
    QFile catalog(":/catalog.tsv");
    if(!catalog.open(QIODevice::ReadOnly)) throw Failure{"无法读取馆藏目录"};
    query("SELECT id FROM rules WHERE id=1 FOR UPDATE");
    QSet<QString> titles, codes;
    for(auto value:rows("SELECT isbn,title FROM books")) {
        auto row=value.toArray();
        codes.insert(row[0].toString().toUpper());
        titles.insert(row[1].toString().trimmed());
    }
    int added=0;
    while(!catalog.atEnd()) {
        auto fields=QString::fromUtf8(catalog.readLine()).trimmed().split('\t');
        if(fields.size()!=4) throw Failure{"馆藏目录格式错误"};
        if(codes.contains(fields[0]) || titles.contains(fields[2])) continue;
        auto book=query("INSERT INTO books(isbn,category,title,author) VALUES(?,?,?,?)",
                        {fields[0],fields[1],fields[2],fields[3]}).lastInsertId();
        query("INSERT INTO copies(book) VALUES(?),(?)",{book,book});
        ++added;
    }
    QTextStream(stderr)<<"Catalog: "<<added<<" new titles, "<<added*2<<" new copies"<<Qt::endl;
}

void addRecommendations(Object &view) {
    const auto books=view["books"].toArray();
    QHash<int,QString> categories;
    QHash<QString,int> preference;
    QSet<int> excluded;
    for(auto value:books) {
        auto book=value.toArray();
        categories.insert(book[0].toInt(),book[6].toString());
    }
    for(auto value:view["loans"].toArray()) {
        int id=value.toArray()[10].toInt();
        excluded.insert(id);
        ++preference[categories.value(id)];
    }
    for(auto value:view["holds"].toArray()) excluded.insert(value.toArray()[5].toInt());
    QHash<int,int> popularity;
    for(auto value:rows("SELECT c.book,COUNT(*) FROM loans l JOIN copies c ON c.id=l.copy GROUP BY c.book")) {
        auto row=value.toArray();
        popularity.insert(row[0].toInt(),row[1].toInt());
    }
    QList<int> trending;
    for(auto value:books) {
        auto book=value.toArray();
        int id=book[0].toInt();
        if(book[9].toInt() && book[4].toInt()>0 && popularity.value(id)>0)
            trending.append(id);
    }
    std::stable_sort(trending.begin(),trending.end(),[&](int a,int b){
        return popularity.value(a)>popularity.value(b);
    });
    Array hot;
    for(int id:trending.mid(0,10)) hot.append(QJsonValue(Array{id,popularity.value(id)}));
    view["hotBooks"]=hot;

    QList<int> candidates;
    for(auto value:books) {
        auto book=value.toArray();
        int id=book[0].toInt();
        if(book[9].toInt() && book[5].toInt()>0 && !excluded.contains(id)) candidates.append(id);
    }
    auto score=[&](int id) {
        return std::make_pair(preference.value(categories.value(id)),popularity.value(id));
    };
    std::stable_sort(candidates.begin(),candidates.end(),[&](int a,int b){return score(a)>score(b);});
    // Diversify equally relevant titles before filling remaining slots.
    Array picks;
    QSet<QString> shown;
    for(int id:candidates) {
        QString category=categories.value(id);
        if(shown.contains(category) && !preference.value(category)) continue;
        shown.insert(category);
        picks.append(id);
        if(picks.size()==6) break;
    }
    for(int id:candidates) {
        if(picks.size()==6) break;
        if(!picks.contains(id)) picks.append(id);
    }
    QString reason="本馆推荐";
    if(!picks.isEmpty()) {
        QString category=categories.value(picks.first().toInt());
        if(preference.value(category)) reason="根据你借过的「"+category+"」图书推荐";
    }
    view["recommendations"]=picks;
    view["recommendationTitle"]=reason;
}

void addAnalytics(Object &view) {
    const auto today=QDate::fromString(first("SELECT DATE_FORMAT(NOW(),'%Y-%m-%d')").toString(),Qt::ISODate);
    QMap<QString,int> months;
    for(int i=5;i>=0;--i) months.insert(today.addMonths(-i).toString("yyyy-MM"),0);
    QHash<int,QString> categories;
    for(auto value:view["books"].toArray()) {
        auto book=value.toArray();
        categories.insert(book[0].toInt(),book[6].toString());
    }
    QMap<QString,int> counts;
    for(auto value:view["loans"].toArray()) {
        auto loan=value.toArray();
        QString month=loan[4].toString().left(7);
        if(months.contains(month)) ++months[month];
        ++counts[categories.value(loan[10].toInt(),"未分类")];
    }
    Array trend, shares;
    for(auto it=months.cbegin();it!=months.cend();++it) trend.append(QJsonValue(Array{it.key(),it.value()}));
    auto names=counts.keys();
    std::stable_sort(names.begin(),names.end(),[&](const QString &a,const QString &b){return counts.value(a)>counts.value(b);});
    for(const auto &name:names) shares.append(QJsonValue(Array{name,counts.value(name)}));
    view["monthly"]=trend;
    view["categoryLoans"]=shares;
}
