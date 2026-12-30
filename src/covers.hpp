#pragma once
#include "bridge.hpp"
#include <QCache>
#include <QDeadlineTimer>
#include <QPixmap>
#include <QUrl>
#include <QSet>

class QNetworkAccessManager;
class Covers final : public QObject {
    Q_OBJECT
public:
    explicit Covers(QObject *parent):QObject(parent){}
    QPixmap image(const Obj &item,bool priority=false);
    void embedded(const Obj &item,const QImage &photo);
    static QUrl address(const Obj &item);
signals:
    void changed();
private:
    QCache<QString,QPixmap> cache{40};
    QCache<QString,QDeadlineTimer> failed{128};
    QSet<QString> pending;
    QNetworkAccessManager *network=nullptr;
    int active=0;
    void finish(const QString &key,const QImage &photo);
};
