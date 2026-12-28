#include "bridge.hpp"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>
#include <atomic>
#include <cmath>
#include <memory>
#include <quickjs.h>
#include <zlib.h>
#ifdef Q_OS_ANDROID
#include "websession.hpp"
#include <QCoreApplication>
#include <QJniObject>
#include <QUuid>
#endif

namespace {
QByteArray resource(const QString &name) {
    QFile f(":/embedded/"+name);
    if(!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
QByteArray randomData(int size) {
    QByteArray bytes(size,Qt::Uninitialized);
    auto *random=QRandomGenerator::system();
    for(int i=0;i<size;i+=4) {
        const quint32 value=random->generate();
        memcpy(bytes.data()+i,&value,qMin(4,size-i));
    }
    return bytes;
}
QByteArray pack(const Obj &v) {return QJsonDocument(v).toJson(QJsonDocument::Compact);}
QByteArray encoded(const QByteArray &s) {
    return s.toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals);
}
QByteArray codec(const QByteArray &input,bool compress,int maxSize) {
    if(maxSize<1 || maxSize>8*1024*1024) return {};
    QByteArray output(maxSize,Qt::Uninitialized);
    z_stream z{};
    z.next_in=reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    z.avail_in=input.size();
    z.next_out=reinterpret_cast<Bytef *>(output.data());
    z.avail_out=maxSize;
    if((compress?deflateInit(&z,Z_DEFAULT_COMPRESSION):inflateInit2(&z,15+32))!=Z_OK) return {};
    const int status=compress?deflate(&z,Z_FINISH):inflate(&z,Z_FINISH);
    if(compress) deflateEnd(&z);
    else inflateEnd(&z);
    if(status!=Z_STREAM_END) return {};
    output.resize(z.total_out);
    return output;
}
QByteArray qrImage(const QByteArray &data) {
    const int n=static_cast<int>(std::sqrt(data.size()));
    if(n<21 || n>177 || n*n!=data.size()) return {};
    QImage qr(n+8,n+8,QImage::Format_Grayscale8);
    qr.fill(Qt::white);
    for(int y=0;y<n;++y) for(int x=0;x<n;++x) if(data.at(n*y+x)) qr.scanLine(y+4)[x+4]=0;
    QBuffer b;
    b.open(QIODevice::WriteOnly);
    qr.scaledToWidth((n+8)*5,Qt::FastTransformation).save(&b,"PNG");
    return b.data().toBase64();
}
bool trustedHost(const QString &provider,const QString &host) {
    static const QHash<QString,QStringList> domains={
        {"kg",{"kugou.com","qq.com"}},{"kugou",{"kugou.com","qq.com"}},
        {"wy",{"music.163.com"}},{"tx",{"qq.com"}},{"bd",{"kuwo.cn"}},
        {"kw",{"kuwo.cn"}},{"mg",{"migu.cn","migu.com"}},
        {"bili",{"bilibili.com"}},{"spotify",{"accounts.spotify.com","api.spotify.com"}}};
    for(const auto &d:domains.value(provider)) if(host==d || host.endsWith("."+d)) return true;
    return false;
}
JSValue string(JSContext *ctx,const QByteArray &s) {
    return JS_NewStringLen(ctx,s.constData(),s.size());
}
QByteArray readString(JSContext *ctx,JSValueConst value,int maxBytes=16*1024*1024) {
    if(!JS_IsString(value)) return {};
    size_t length=0;
    const auto *data=JS_ToCStringLen(ctx,&length,value);
    if(!data) return {};
    const QByteArray result=length<=static_cast<size_t>(maxBytes)?QByteArray(data,length):QByteArray();
    JS_FreeCString(ctx,data);
    return result;
}
struct Realm {
    JSRuntime *runtime=nullptr;
    JSContext *context=nullptr;
    Realm()=default;
    Realm(const Realm &)=delete;
    ~Realm() {clear();}
    void clear() {
        if(context) JS_FreeContext(context);
        if(runtime) JS_FreeRuntime(runtime);
        context=nullptr;
        runtime=nullptr;
    }
    bool init(void *owner,int mb,JSInterruptHandler *stop) {
        runtime=JS_NewRuntime();
        if(!runtime) return false;
        JS_SetMemoryLimit(runtime,mb*1024*1024);
        JS_SetMaxStackSize(runtime,768*1024);
        JS_SetInterruptHandler(runtime,stop,owner);
        context=JS_NewContext(runtime);
        if(!context) return false;
        JS_SetContextOpaque(context,owner);
        return true;
    }
    void expose(const char *name,JSCFunction *function,int arguments) {
        auto global=JS_GetGlobalObject(context);
        JS_SetPropertyStr(context,global,name,JS_NewCFunction(context,function,name,arguments));
        JS_FreeValue(context,global);
    }
    bool eval(const QByteArray &code,bool *flag=nullptr) {
        auto result=JS_Eval(context,code.constData(),code.size(),"qingyin.js",JS_EVAL_TYPE_GLOBAL);
        const bool ok=!JS_IsException(result);
        if(flag) *flag=ok && JS_ToBool(context,result);
        JS_FreeValue(context,result);
        return ok;
    }
    bool pump() {
        JSContext *ctx=nullptr;
        for(int i=0;i<8192;++i) {
            const int rc=JS_ExecutePendingJob(runtime,&ctx);
            if(rc<=0) return rc==0;
        }
        return false;
    }
};
}

class RequestJob final:public QThread {
    Q_OBJECT
    Obj query;
    QDeadlineTimer deadline,slice;
    Realm script;
    QJsonArray events;
    int messages=0;
    bool answered=false;
    std::atomic_bool canceled{false};
    bool interrupted() const {return canceled || deadline.hasExpired();}
    static int interrupt(JSContext *,void *owner) {
        return static_cast<RequestJob *>(owner)->interrupted();
    }
    static int interruptScript(JSContext *rt,void *owner) {
        return interrupt(rt,owner) || static_cast<RequestJob *>(owner)->slice.hasExpired();
    }
    static RequestJob *self(JSContext *ctx) {return static_cast<RequestJob *>(JS_GetContextOpaque(ctx));}
    // These are the only two functions present in an LX source's separate
    // runtime. No session, application object, host network or files exist there.
    static JSValue post(JSContext *ctx,JSValueConst,int argc,JSValueConst *args) {
        auto &queue=self(ctx)->events;
        if(argc!=1 || queue.size()>=32) return JS_UNDEFINED;
        const auto bytes=readString(ctx,args[0],524288);
        const auto v=QJsonDocument::fromJson(bytes).object();
        if(!v.isEmpty()) queue.append(v);
        return JS_UNDEFINED;
    }
    static JSValue convert(JSContext *ctx,JSValueConst,int argc,JSValueConst *args) {
        if(argc!=3) return JS_UNDEFINED;
        const auto op=readString(ctx,args[0],32),s=readString(ctx,args[1],524288),enc=readString(ctx,args[2],32).toLower();
        if(s.isNull()) return JS_UNDEFINED;
        if(op=="md5") return string(ctx,QCryptographicHash::hash(s,QCryptographicHash::Md5).toHex());
        if(op=="random") {
            bool ok=false;const auto n=s.toInt(&ok);
            if(!ok || n<0 || n>4096) return JS_UNDEFINED;
            return string(ctx,randomData(n).toBase64());
        }
        if(op=="inflate" || op=="deflate") {
            const auto v=codec(QByteArray::fromBase64(s),op=="deflate",120*1024);
            if(v.isNull()) return JS_UNDEFINED;
            return string(ctx,v.toBase64());
        }
        if(op=="decode") {
            QByteArray raw;
            if(enc=="base64") raw=QByteArray::fromBase64(s);
            else if(enc=="hex") raw=QByteArray::fromHex(s);
            else if(enc=="latin1" || enc=="binary") raw=QString::fromUtf8(s).toLatin1();
            else if(enc=="utf8" || enc=="utf-8") raw=s;
            else return JS_UNDEFINED;
            QJsonArray values;
            for(unsigned char v:raw) values.append(v);
            return string(ctx,QJsonDocument(values).toJson(QJsonDocument::Compact));
        }
        if(op=="encode") {
            QByteArray raw;
            const auto data=QJsonDocument::fromJson(s).array();
            for(const auto &n:data) raw.append(static_cast<char>(n.toInt()));
            if(enc=="base64") raw=raw.toBase64();
            else if(enc=="hex") raw=raw.toHex();
            else if(enc=="binary" || enc=="latin1") raw=QString::fromLatin1(raw).toUtf8();
            else if(enc!="utf8" && enc!="utf-8") return JS_UNDEFINED;
            return string(ctx,raw);
        }
        return JS_UNDEFINED;
    }
    QByteArray runSource(const QByteArray &code) {
        if(++messages>66 || !query["op"].toString().startsWith("lx-")) return {};
        slice=QDeadlineTimer(messages<=2?1500:1000);
        if(!script.context) {
            if(!script.init(this,32,interruptScript)) return {};
            script.expose("__post",post,1);
            script.expose("__convert",convert,3);
        }
        events={};
        if(!script.eval(code) || !script.pump()) return {};
        return QJsonDocument(events).toJson(QJsonDocument::Compact);
    }
    void waitLoop(QEventLoop &loop,int timeout) {
        if(interrupted()) return;
        QTimer tick;
        const QDeadlineTimer limit(timeout);
        connect(&tick,&QTimer::timeout,&loop,[&]{if(interrupted() || limit.hasExpired()) loop.quit();});
        tick.start(60);
        loop.exec();
    }
    QByteArray dns(const QString &host) {
        QJsonArray ips;
        QEventLoop loop;
        const auto id=QHostInfo::lookupHost(host,&loop,[&](const QHostInfo &info){
            const auto addresses=info.addresses();
            for(const auto &ip:addresses) ips.append(ip.toString());
            loop.quit();
        });
        waitLoop(loop,6000);
        if(ips.isEmpty()) QHostInfo::abortHostLookup(id);
        return QJsonDocument(ips).toJson(QJsonDocument::Compact);
    }
    QByteArray http(const Obj &params) {
        QUrl url(params["url"].toString(),QUrl::StrictMode);
        const auto host=url.host(),pin=params["pinned"].toString();
        const auto method=params["method"].toString().toLatin1();
        static const QSet<QByteArray> verbs={"GET","HEAD","POST","PUT","DELETE","PATCH"};
        if(!url.isValid() || url.scheme()!="https" || host.isEmpty() || !url.userInfo().isEmpty() ||
           url.port(443)!=443 || !verbs.contains(method) || interrupted()) return {};
        const bool shared=query["op"]=="playlist-input";
        if(pin.isEmpty()) {
            if(shared) {
                static const QSet<QString> shortHosts={"163cn.tv","163cn.com","c6.y.qq.com","u6.y.qq.com",
                    "t.kuwo.cn","kuwo.cn","t.kugou.com","t1.kugou.com","b23.tv"};
                if(!shortHosts.contains(host) || method!="GET") return {};
            } else if(!trustedHost(query["provider"].toString(),host)) return {};
        } else {
            if(QHostAddress(pin).isNull()) return {};
            url.setHost(pin);
        }
        const int limit=pin.isEmpty()?8*1024*1024:1024*1024;
        const auto data=QByteArray::fromBase64(params["data"].toString().toLatin1());
        if(data.size()>1024*1024) return {};
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute,false);
        if(!pin.isEmpty()) {
            request.setPeerVerifyName(host);
            request.setRawHeader("Host",QUrl::toAce(host));
        }
        auto ssl=QSslConfiguration::defaultConfiguration();
        if(ssl.caCertificates().isEmpty()) {
            static const auto roots=QSslCertificate::fromData(resource("providers.js.ca"));
            ssl.setCaCertificates(roots);
        }
        ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
        request.setSslConfiguration(ssl);
        const auto headers=params["headers"].toObject();
        static const QRegularExpression headerName("^[A-Za-z0-9_-]{1,128}$");
        static const QSet<QString> reserved={"host","connection","content-length","transfer-encoding",
            "upgrade","expect","te","trailer","accept-encoding"};
        for(auto it=headers.begin();it!=headers.end();++it) {
            const auto key=it.key().toLower();
            if(reserved.contains(key) || key.startsWith("proxy-") || !headerName.match(key).hasMatch()) continue;
            const auto value=it.value().toString().toUtf8();
            if(value.size()>32768 || value.contains('\n') || value.contains('\r') || value.contains('\0')) return {};
            request.setRawHeader(key.toLatin1(),value);
        }
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        auto *reply=network.sendCustomRequest(request,method,data);
        reply->setReadBufferSize(128*1024);
        QEventLoop loop;
        QByteArray bytes;
        connect(reply,&QNetworkReply::readyRead,&loop,[&]{
            bytes+=reply->readAll();
            if(bytes.size()>limit) reply->abort();
        });
        connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        if(!reply->isFinished()) waitLoop(loop,qBound(500,params["timeout"].toInt(12500),18000));
        if(!reply->isFinished() || interrupted() || bytes.size()>limit) {reply->abort();return {};}
        const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(status<100 || (status<400 && reply->error()!=QNetworkReply::NoError)) return {};
        bytes+=reply->readAll();
        if(bytes.size()>limit) return {};
        QJsonArray cookies;Obj response;
        for(const auto &pair:reply->rawHeaderPairs()) {
            const auto name=QString::fromLatin1(pair.first.toLower());
            if(name=="set-cookie") {
                if(pin.isEmpty() && !shared)
                    for(const auto &s:pair.second.split('\n')) cookies.append(QString::fromLatin1(s));
            } else response[name]=QString::fromLatin1(pair.second);
        }
        return pack({{"status",status},{"body",QString::fromLatin1(bytes.toBase64())},
                     {"headers",response},{"cookies",cookies}});
    }
    QByteArray spotify(const QByteArray &client) {
        if(query["op"]!="spotify-login" || client.size()!=32) return {};
        QTcpServer server;
        if(!server.listen(QHostAddress::LocalHost,0)) return pack({{"error","spotify-bind"}});
        const auto verifier=encoded(randomData(64)),state=encoded(randomData(32));
        const auto challenge=encoded(QCryptographicHash::hash(verifier,QCryptographicHash::Sha256));
        const auto host="127.0.0.1:"+QByteArray::number(server.serverPort());
        const auto redirect="http://"+host+"/callback";
        QUrl url("https://accounts.spotify.com/authorize");
        QUrlQuery args;
        args.addQueryItem("client_id",QString::fromLatin1(client));
        args.addQueryItem("response_type","code");
        args.addQueryItem("redirect_uri",QString::fromLatin1(redirect));
        args.addQueryItem("state",QString::fromLatin1(state));
        args.addQueryItem("show_dialog","true");
        args.addQueryItem("code_challenge_method","S256");
        args.addQueryItem("code_challenge",QString::fromLatin1(challenge));
        url.setQuery(args);
        emit response({{"event","authorize"},{"url",url.toString(QUrl::FullyEncoded)}});
        const QDeadlineTimer timeout(300000);
        while(!timeout.hasExpired() && !interrupted()) {
            if(!server.hasPendingConnections() && !server.waitForNewConnection(80)) continue;
            std::unique_ptr<QTcpSocket> clientSocket(server.nextPendingConnection());
            if(!clientSocket || clientSocket->peerAddress()!=QHostAddress::LocalHost) continue;
            clientSocket->setReadBufferSize(16384);
            QDeadlineTimer limit(2500);
            QByteArray data;
            while(!data.contains("\r\n\r\n") && data.size()<16384 && !limit.hasExpired() && !interrupted()) {
                if(clientSocket->bytesAvailable() || clientSocket->waitForReadyRead(80)) data+=clientSocket->readAll();
                if(clientSocket->state()!=QTcpSocket::ConnectedState) break;
            }
            const auto head=data.left(qMax(qsizetype(0),data.indexOf("\r\n\r\n")));
            const auto line=head.split('\n').value(0).trimmed().split(' ');
            const auto path=line.value(1);
            const QUrlQuery params(QString::fromUtf8(path.mid(10)));
            const auto value=[&](QString key){return params.allQueryItemValues(key,QUrl::FullyDecoded);};
            const auto codes=value("code"),errors=value("error");
            const auto code=codes.value(0);
            bool valid=data.size()<=16384 && line.size()==3 && line[0]=="GET" && path.startsWith("/callback?") &&
                (head.toLower()+"\r\n").contains("\r\nhost: "+host+"\r\n") &&
                value("state")==QStringList{QString::fromLatin1(state)} && codes.size()+errors.size()==1 &&
                (codes.isEmpty() || QRegularExpression("^[!-~]{1,4096}$").match(code).hasMatch());
            auto answer=QByteArray(valid?"HTTP/1.1 200 OK":"HTTP/1.1 400 Bad Request");
            answer+="\r\nContent-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\n"
                    "Referrer-Policy: no-referrer\r\nConnection: close\r\n\r\n";
            answer+=valid?"已收到授权结果，请返回 K-on。":"请求无效。";
            clientSocket->write(answer);
            clientSocket->waitForBytesWritten(600);
            clientSocket->disconnectFromHost();
            if(!valid) continue;
            if(!errors.isEmpty()) return pack({{"error",errors[0]=="access_denied"?"spotify-denied":"spotify-grant"}});
            return pack({{"code",code},{"redirect",QString::fromLatin1(redirect)},
                         {"verifier",QString::fromLatin1(verifier)}});
        }
        return pack({{"error","spotify-expired"}});
    }
    static JSValue native(JSContext *ctx,JSValueConst,int count,JSValueConst *args) {
        auto *job=self(ctx);
        if(count<2 || job->interrupted()) return JS_ThrowInternalError(ctx,"canceled");
        const auto name=readString(ctx,args[0],40);
        const auto a=readString(ctx,args[1]);
        const auto b=count>2?readString(ctx,args[2]):QByteArray();
        QByteArray result;
        if(name=="message") {
            const auto o=QJsonDocument::fromJson(a).object();
            if(!job->answered && (o.contains("event") || o.contains("ok"))) {
                job->answered=o.contains("ok");
                emit job->response(o);
            }
            return JS_UNDEFINED;
        } else if(name=="wait") {
            const QDeadlineTimer end(qBound(0,a.toInt(),15000));
            while(!end.hasExpired() && !job->interrupted()) msleep(qBound(1LL,end.remainingTime(),40LL));
            return JS_UNDEFINED;
        } else if(name=="http") result=job->http(QJsonDocument::fromJson(a).object());
        else if(name=="lookup") result=job->dns(QString::fromUtf8(a));
        else if(name=="qr") result=qrImage(QByteArray::fromBase64(a));
        else if(name=="lx") result=job->runSource(a);
        else if(name=="spotify") result=job->spotify(a);
        else if(name=="random") result=randomData(qBound(0,a.toInt(),65536)).toBase64();
        else if(name=="hash") {
            const auto method=a=="sha256"?QCryptographicHash::Sha256:a=="sha1"?QCryptographicHash::Sha1:QCryptographicHash::Md5;
            result=QCryptographicHash::hash(QByteArray::fromBase64(b),method).toBase64();
        } else if(name=="inflate" || name=="deflate") result=codec(QByteArray::fromBase64(a),name=="deflate",b.toInt()).toBase64();
        if(result.isNull()) return JS_ThrowInternalError(ctx,"operation failed");
        return string(ctx,result);
    }
#ifdef Q_OS_ANDROID
    Obj webLogin() {
        const Obj fail{{"ok",false},{"code","web-failed"}};
        WebSession login(query.value("provider").toString());
        const auto method=query.value("loginMethod").toString();
        if(!login.acceptsMethod(method) || login.siteOnly() ||
           !QNativeInterface::QAndroidApplication::isActivityContext()) return fail;
        const auto context=QNativeInterface::QAndroidApplication::context();
        const auto id=QJniObject::fromString(QUuid::createUuid().toString(QUuid::Id128));
        const auto url=QJniObject::fromString(login.entry().toString());
        const auto script=QJniObject::fromString(login.panelScript(method));
        constexpr auto klass="org/qingyin/player/PlatformLogin";
        if(!QJniObject::callStaticMethod<jboolean>(klass,"launch",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z",
            context.object(),id.object(),url.object(),script.object())) return fail;
        for(;;) {
            const bool stop=interrupted();
            const auto response=QJniObject::callStaticObjectMethod(klass,"receive",
                "(Ljava/lang/String;Z)Ljava/lang/String;",id.object(),static_cast<jboolean>(stop));
            if(stop) return {{"ok",false},{"code","web-expired"}};
            if(!response.isValid()) return fail;
            const auto text=response.toString();
            if(text.isEmpty()) {msleep(120);continue;}
            if(text=="cancelled" || text=="web-expired") return {{"ok",false},{"code",text}};
            if(!text.startsWith("ok:") || text.size()>32771) return fail;
            const auto pairs=text.mid(3).split(';');
            for(const auto &pair:pairs) {
                const auto split=pair.indexOf('=');
                if(split>0) login.update(login.entry().host(),pair.left(split).trimmed(),pair.mid(split+1));
            }
            const auto session=login.session();
            if(session.isEmpty()) return {{"ok",false},{"code","auth-required"}};
            return {{"ok",true},{"session",session}};
        }
    }
#endif
    void execute() {
        static const auto bundle=resource("providers.js");
        Realm provider;
        if(!provider.init(this,96,interrupt) || bundle.isEmpty()) return;
        provider.expose("__native",native,3);
        if(!provider.eval(bundle)) return;
        auto ctx=provider.context;
        const auto bytes=pack(query);
        auto data=JS_ParseJSON(ctx,bytes.constData(),bytes.size(),"request");
        if(JS_IsException(data)) return;
        auto global=JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx,global,"__query",data);
        JS_FreeValue(ctx,global);
        if(!provider.eval("startRequest(__query)")) return;
        while(!interrupted() && provider.pump() && !answered) {
            bool more=false;
            if(!provider.eval("__pump()",&more) || !more) break;
        }
    }
    void run() override {
        const auto op=query["op"].toString();
#ifdef Q_OS_ANDROID
        if(op=="web-login") {
            deadline=QDeadlineTimer(301000);
            const auto result=webLogin();
            if(!canceled) emit response(result);
            return;
        }
#endif
        deadline=QDeadlineTimer(op=="spotify-login"?330000:op=="login"?195000:op=="lx-info"?5000:35000);
        execute();
        script.clear();
        if(!answered && !canceled) emit response({{"ok",false},{"code",deadline.hasExpired()?"timeout":"internal"}});
    }
public:
    explicit RequestJob(const Obj &request,QObject *parent):QThread(parent),query(request) {
        setStackSize(4*1024*1024);
    }
    void cancel(){canceled=true;}
    bool wasCanceled() const {return canceled;}
signals:
    void response(const Obj &data);
};

Bridge::Bridge(QObject *parent):QObject(parent) {
    static const bool initialized=[] {Q_INIT_RESOURCE(embedded_provider);return true;}();
    Q_UNUSED(initialized)
    workerPath=":/embedded/providers.js";
}
Bridge::~Bridge() {
    const auto jobs=findChildren<RequestJob *>(Qt::FindDirectChildrenOnly);
    for(auto *job:jobs) job->cancel();
    // Wait for pending opt-in Keystore operations as well, especially logout.
    for(auto *thread:findChildren<QThread *>(Qt::FindDirectChildrenOnly)) thread->wait();
}
RequestJob *Bridge::request(Obj query,Reply reply) {
    auto *job=new RequestJob(query,this);
    connect(job,&RequestJob::response,this,[job,reply](const Obj &data){
        if(!job->wasCanceled()) reply(data);
    },Qt::QueuedConnection);
    connect(job,&QThread::finished,job,&QObject::deleteLater);
    job->start();
    return job;
}
void Bridge::abort(RequestJob *&job) {
    if(job) job->cancel();
    job=nullptr;
}

#include "embedded.moc"
