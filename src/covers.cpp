#include "covers.hpp"
#include <QBuffer>
#include <QDir>
#include <QImageReader>
#include <QRegularExpression>
#include <QTimer>
#ifndef QINGYIN_LOCAL_ONLY
#include <QNetworkAccessManager>
#include <QNetworkReply>
#ifdef QINGYIN_EMBEDDED
#include <QSslCertificate>
#include <QSslConfiguration>
#endif
#endif

namespace {
constexpr int limit=2*1024*1024;
QImage decode(QByteArray bytes) {
    if(bytes.isEmpty() || bytes.size()>limit) return {};
    QBuffer input(&bytes);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input);
    const auto type=reader.format();
    if(type!="jpeg" && type!="png" && type!="webp") return {};
    const auto size=reader.size();
    if(size.isEmpty() || size.width()>4096 || size.height()>4096 ||
       qint64(size.width())*size.height()>10000000) return {};
    reader.setAutoTransform(true);
    if(size.width()>512 || size.height()>512) reader.setScaledSize(size.scaled(512,512,Qt::KeepAspectRatio));
    return reader.read();
}
QImage sidecar(const QString &path) {
    const QFileInfo audio(path);
    const auto dir=audio.absoluteDir();
    for(const auto &base:QStringList{audio.completeBaseName(),"cover","folder","front"})
        for(const auto *ext:{".jpg",".png",".jpeg",".JPG",".PNG"}) {
            const QFileInfo info(dir.filePath(base+ext));
            if(!info.isFile() || info.isSymLink() || info.size()>limit) continue;
            QFile file(info.filePath());
            if(!file.open(QIODevice::ReadOnly)) continue;
            const auto photo=decode(file.read(limit+1));
            if(!photo.isNull()) return photo;
        }
    return {};
}
QString localKey(const Obj &item) {return "local/"+item["id"].toString();}
}

QUrl Covers::address(const Obj &item) {
#ifdef QINGYIN_LOCAL_ONLY
    Q_UNUSED(item);
    return {};
#else
    const auto provider=item["provider"].toString();
    const auto raw=item["cover"].toString();
    if(raw.isEmpty() || raw.size()>512) return {};
    const QUrl url(raw,QUrl::StrictMode);
    if(!url.isValid() || url.scheme()!="https" || url.hasQuery() || url.hasFragment() ||
       url.port()!=-1 || url.authority().contains('@')) return {};
    static const QRegularExpression file(R"(^/[A-Za-z0-9_./~=-]+\.(jpg|jpeg|png|webp)$)",QRegularExpression::CaseInsensitiveOption);
    if(!file.match(url.path()).hasMatch() || url.path().contains("..")) return {};
    const auto host=url.host();
    static const QRegularExpression netease(R"(^p[0-9]+\.music\.126\.net$)");
    static const QRegularExpression bili(R"(^i[0-9]+\.hdslb\.com$)");
    if(((provider=="kg" || provider=="kugou") && host=="imge.kugou.com") ||
       (provider=="tx" && host=="y.gtimg.cn") ||
       (provider=="wy" && netease.match(host).hasMatch()) ||
       (provider=="bili" && bili.match(host).hasMatch()) ||
       ((provider=="kw" || provider=="bd") && (host=="img1.kuwo.cn" || host=="img2.kuwo.cn" || host=="img3.kuwo.cn" || host=="img4.kuwo.cn")) ||
       (provider=="mg" && (host=="cdnmusic.migu.cn" || host=="d.musicapp.migu.cn"))) return url;
    return {};
#endif
}

void Covers::finish(const QString &key,const QImage &photo) {
    pending.remove(key);
    QPixmap art;
    if(!photo.isNull()) {
        const int n=qMin(photo.width(),photo.height());
        auto square=photo.copy((photo.width()-n)/2,(photo.height()-n)/2,n,n);
        if(n>256) square=square.scaledToWidth(256,Qt::SmoothTransformation);
        art=QPixmap::fromImage(square);
    }
    if(!art.isNull()) cache.insert(key,new QPixmap(art));
    else {
        // A timeout while switching networks must not hide the cover forever.
        failed.insert(key,new QDeadlineTimer(30000));
    }
    emit changed();
}

void Covers::embedded(const Obj &item,const QImage &photo) {
    if(item["provider"]=="local" && !photo.isNull()) finish(localKey(item),photo);
}

QPixmap Covers::image(const Obj &item,bool priority) {
    if(item.isEmpty()) return {};
    const bool local=item["provider"]=="local";
    const auto url=local?QUrl():address(item);
    if(!local && url.isEmpty()) return {};
    const auto key=local?localKey(item):url.toString();
    if(auto *art=cache.object(key)) return *art;
    if(auto *until=failed.object(key);until && !until->hasExpired()) return {};
    if(pending.contains(key) || (!priority && pending.size()>=3)) return {};
    if(local) {
        const auto path=item["id"].toString();
        if(item["document"].toBool() || !QDir::isAbsolutePath(path)) return {};
        pending.insert(key);
        QTimer::singleShot(0,this,[this,key,path]{
            if(pending.contains(key)) finish(key,sidecar(path));
        });
        return {};
    }
#ifndef QINGYIN_LOCAL_ONLY
    if(active>=4) return {};
    pending.insert(key);
    ++active;
    if(!network) network=new QNetworkAccessManager(this);
    QNetworkRequest req(url);
    req.setTransferTimeout(8000);
#ifdef QINGYIN_EMBEDDED
    auto ssl=QSslConfiguration::defaultConfiguration();
    if(ssl.caCertificates().isEmpty()) {
        static const auto roots=QSslCertificate::fromPath(":/embedded/providers.js.ca");
        ssl.setCaCertificates(roots);
    }
    req.setSslConfiguration(ssl);
#endif
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    auto *reply=network->get(req);
    reply->setReadBufferSize(limit+1);
    connect(reply,&QNetworkReply::readyRead,reply,[reply]{
        if(reply->bytesAvailable()>limit) reply->abort();
    });
    connect(reply,&QNetworkReply::finished,this,[this,key,reply]{
        --active;
        reply->deleteLater();
        const bool ok=reply->error()==QNetworkReply::NoError &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200;
        finish(key,ok?decode(reply->read(limit+1)):QImage{});
    });
#endif
    return {};
}
