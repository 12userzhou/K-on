#include "window.hpp"
#include "phone.hpp"
#include "readahead.hpp"
#include <QCryptographicHash>
#include "lyrics.hpp"
#include "spotify.hpp"
#include <QDesktopServices>
#include "websession.hpp"
#ifdef QINGYIN_MPRIS
#include "mpris.hpp"
#endif
#include <QApplication>
#include <QCheckBox>
#include <QDataStream>
#include <QFileInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QNetworkProxy>
#include <QNetworkAccessManager>
#include <algorithm>
#include <QScrollBar>
#include <QTcpSocket>
#include <QTcpServer>
#include <QUrlQuery>
#include <QWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <utility>

namespace {
class AudioReply final:public QNetworkReply {
    QByteArray body;
public:
    AudioReply(QObject *parent,QByteArray bytes,int declared,int status):QNetworkReply(parent),body(bytes) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute,status);
        setHeader(QNetworkRequest::ContentLengthHeader,declared);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0,this,[this] {
            emit readyRead();
            if(!isFinished()) {setFinished(true);emit finished();}
        });
    }
    void abort() override {
        if(isFinished()) return;
        setError(OperationCanceledError,"cancelled");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override {return body.size()+QNetworkReply::bytesAvailable();}
    qint64 readData(char *data,qint64 length) override {
        if(body.isEmpty()) return -1;
        const auto size=qMin<qint64>(body.size(),length);
        std::copy_n(body.constData(),size,data);
        body.remove(0,size);
        return size;
    }
};
class AudioNetwork final:public QNetworkAccessManager {
public:
    QByteArray body;
    int declared=0,status=200;
    bool checked=false;
    QNetworkReply *createRequest(Operation op,const QNetworkRequest &req,QIODevice *) override {
        checked=op==GetOperation && req.url().host()=="203.0.113.2" && req.peerVerifyName()=="audio.example.org" &&
                req.rawHeader("Host")=="audio.example.org" && !req.hasRawHeader("Cookie") &&
                req.attribute(QNetworkRequest::RedirectPolicyAttribute)==QNetworkRequest::ManualRedirectPolicy;
        return new AudioReply(this,body,declared,status);
    }
};
QString testNode() {
#ifdef Q_OS_WIN
    // Unpacked Windows tests should use the same runtime as the player.
    const auto packaged=QCoreApplication::applicationDirPath()+"/node.exe";
    if(QFileInfo(packaged).isFile()) return packaged;
#endif
#ifdef TEST_NODE
    return TEST_NODE;
#else
    return {};
#endif
}
QString makeWav(QString fileName,int seconds=15) {
    QFile file(fileName);
    if(!file.open(QIODevice::WriteOnly)) return {};
    QDataStream s(&file);
    s.setByteOrder(QDataStream::LittleEndian);
    quint32 length=16000*seconds;
    s.writeRawData("RIFF",4);
    s << quint32(36+length);
    s.writeRawData("WAVEfmt ",8);
    s << quint32(16) << quint16(1) << quint16(1) << quint32(8000)
      << quint32(16000) << quint16(2) << quint16(16);
    s.writeRawData("data",4);
    s << length;
    if(file.write(QByteArray(length,0))!=length) return {};
    return fileName;
}
Obj song(int n,QString p="kg") {
    return {{"id",QString::number(n)},{"provider",p},{"title","歌曲 "+QString::number(n)},
        {"seconds",200},{"artist","歌手"},{"album","专辑"}};
}
void screenshot(QWidget &w,QString name) {
    const auto path=qEnvironmentVariable("QINGYIN_SNAPSHOTS");
    if(!path.isEmpty()) {
        QCoreApplication::processEvents();
        QVERIFY(w.grab().save(path+"/"+name+".png"));
    }
}
}

class GuiTests final : public QObject {
    Q_OBJECT
    QString fixture;
    int browserOpens=0;
    QUrl authorization;
    Q_INVOKABLE void captureBrowser(const QUrl &url) {
        if(url.scheme()=="https" && url.host()=="accounts.spotify.com") {
            authorization=url;
            ++browserOpens;
        }
        else browserOpens=-100;
    }
    void simulate(Window &w) {
#if defined(QINGYIN_KEYRING) && !defined(Q_OS_WIN)
        w.bridge.keyringProgram="/bin/true";
#endif
        w.bridge.workerPath=fixture;
        w.bridge.nodeProgram=testNode();
        w.show();
    }
    static QPushButton *button(QDialog *d,const QString &label) {
        const auto buttons=d->findChildren<QPushButton *>();
        for(auto *b:buttons) if(b->text()==label) return b;
        return nullptr;
    }
    void previewTransfer(Window &w,QDialog *d) {
        QVERIFY(d);
        auto *input=d->findChild<QPlainTextEdit *>("importInput");
        auto *target=d->findChild<QComboBox *>("importPlatform");
        auto *start=d->findChild<QPushButton *>("primary");
        auto *rows=d->findChild<QListWidget *>("importPreview");
        QVERIFY(input && target && start && rows);
        w.accounts["wy"]=Obj{{"session",Obj{{"valid",1}}}};
        input->setPlainText("https://music.163.com/playlist?id=730");
        target->setCurrentIndex(target->findData("tx"));
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(),12000);
        QCOMPARE(start->text(),"下一步");
        QCOMPARE(rows->count(),2);
        QCOMPARE(rows->item(0)->checkState(),Qt::Checked);
        QCOMPARE(rows->item(1)->checkState(),Qt::Unchecked);
        QVERIFY(rows->item(1)->text().contains("请核对"));
    }
private slots:
    void initTestCase() {
        fixture=QFINDTESTDATA("fixture.cjs");
        QVERIFY(!fixture.isEmpty());
    }
    void init() {
        QSettings().clear();
        browserOpens=0;
        authorization.clear();
    }
    void syncSchema() {
        const auto data=Phone::encode("lossless",3,2048);
        const auto v=Phone::decode(data);
        QCOMPARE(v.size(),4);
        QCOMPARE(v.value("cacheMiB").toInt(),2048);
        QVERIFY(Phone::decode(Phone::encode("lossless",4,512)).isEmpty());
        QVERIFY(Phone::decode(Phone::encode("high",3,2049)).isEmpty());
        QVERIFY(Phone::decode(Phone::encode("unknown",2,512)).isEmpty());
        QVERIFY(Phone::decode(data+QByteArray(1025,' ')).isEmpty());
        for(auto field:{"auth","session","script","url","device","provider","platform"}) {
            auto modified=v;
            modified[field]="unused";
            QVERIFY(!Phone::valid(modified));
        }
        for(const auto &addr:{"127.0.0.1","0.0.0.0","172.32.0.1","::1","203.0.113.2"})
            QVERIFY(!Phone::local(QHostAddress(addr)));
        for(const auto &addr:{"10.2.3.4","172.31.0.1","192.168.1.1"})
            QVERIFY(Phone::local(QHostAddress(addr)));
    }
    void settingsFile() {
        QTemporaryDir dir;
        Window w;
        w.settings.setValue("activeSource","never-export");
        w.quality="lossless";w.setMode(2);
        w.setCacheLimit(128);
        w.phoneSettings();
        auto *dialog=w.findChild<QDialog *>("syncDialog");
        QVERIFY(dialog);
        const auto path=dir.filePath("settings.json");
        auto choose=[&](const QString &label) {
            auto *action=button(dialog,label);
            QVERIFY(action && action->isEnabled());
            action->click();
            QPointer<QFileDialog> picker=dialog->findChild<QFileDialog *>();
            QVERIFY(picker);
            picker->setDirectory(dir.path());
            auto *name=picker->findChild<QLineEdit *>("fileNameEdit");
            QVERIFY(name);
            name->setText(path);
            QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
            QTRY_VERIFY(!picker);
        };
        choose("导出配置");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),Phone::encode("lossless",2,128));
        file.close();
        w.quality="standard";w.setMode(1);w.setCacheLimit(0);
        choose("导入配置");
        QCOMPARE(w.mode(),1);
        QVERIFY(button(dialog,"取消")->isEnabled());
        button(dialog,"取消")->click();
        QCOMPARE(w.cacheLimit(),0);
        choose("导入配置");
        auto *apply=button(dialog,"确认应用");
        QVERIFY(apply && apply->isEnabled());
        apply->click();
        QCOMPARE(w.mode(),2);
        QCOMPARE(w.quality,"lossless");
        QCOMPARE(w.cacheLimit(),128);
        QCOMPARE(w.settings.value("activeSource").toString(),"never-export");
        dialog->reject();
    }
    void lanConfirmation() {
        if(Phone::interfaces().isEmpty()) QSKIP("No private network interface");
        Window sender,receiver;
        sender.quality="lossless";sender.setMode(3);
        receiver.quality="standard";receiver.setMode(0);
        sender.phoneSettings();receiver.phoneSettings();
        auto *a=sender.findChild<QDialog *>("syncDialog");
        auto *b=receiver.findChild<QDialog *>("syncDialog");
        QVERIFY(a && b);
        auto *local=a->findChild<QComboBox *>();
        auto *ip=b->findChild<QLineEdit *>(QString(),Qt::FindDirectChildrenOnly);
        QVERIFY(local && ip);
        ip->setText(local->currentText());
        auto *share=button(a,"开启共享");
        auto *receive=button(b,"确认接收");
        auto *approve=button(a,"确认发送");
        QVERIFY(share && receive && approve);
        share->click();
        QVERIFY(!approve->isEnabled());
        receive->click();
        QTRY_VERIFY(approve->isEnabled());
        QVERIFY(!button(b,"确认应用"));
        button(a,"取消")->click();
        QTRY_VERIFY(receive->isEnabled());
        QVERIFY(!approve->isEnabled());
        share->click();receive->click();
        QTRY_VERIFY(approve->isEnabled());
        approve->click();
        QTRY_VERIFY(button(b,"确认应用"));
        QCOMPARE(receiver.quality,"standard");
        QCOMPARE(receiver.mode(),0);
        button(b,"确认应用")->click();
        QCOMPARE(receiver.quality,"lossless");
        QCOMPARE(receiver.mode(),3);
        a->reject();b->reject();
    }
    void audioTransfer() {
        QTemporaryDir dir;
        const auto path=dir.filePath("candidate.audio");
        QFile original(makeWav(dir.filePath("silence.wav"),1));
        QVERIFY(original.open(QIODevice::ReadOnly));
        const auto wav=original.readAll();
        auto run=[&](const QByteArray &data,int length,int status,int capacity,bool success) {
            auto network=std::make_unique<AudioNetwork>();
            auto *transport=network.get();
            network->body=data;network->declared=length;network->status=status;
            Phone::Transfer task(this,std::move(network));
            bool finished=false;
            qint64 progress=0;
            task.progress=[&](qint64 received,qint64){progress=received;};
            QString type;
            task.fetch(QUrl("https://audio.example.org/fixture"),path,capacity,[&](QString result){
                type=result;finished=true;
            },"203.0.113.2");
            QTRY_VERIFY(finished);
            QVERIFY(transport->checked);
            if(success) QCOMPARE(progress,data.size());
            QCOMPARE(type,success?QString("wav"):QString());
            QCOMPARE(QFileInfo::exists(path),success);
        };
        run(wav,wav.size(),302,20000,false);
        run(wav,wav.size()+1,200,20000,false);
        run(wav,wav.size(),200,1024,false);
        run(QByteArray(32,'x'),32,200,20000,false);
        run(wav,wav.size(),200,20000,true);
        QFile result(path);
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(),wav);
    }
    void cachePlayback() {
        Window w;
        const QByteArray script="fixture";
        const Obj meta{{"abilities",Obj{{"kg",QJsonArray{"320k"}}}}};
        QVERIFY(w.saveScript(script,meta));
        const auto id=QCryptographicHash::hash(script,QCryptographicHash::Sha256).toHex();
        w.settings.setValue("activeSource",QString::fromLatin1(id));
        auto item=song(1);
        item["viaLx"]=true;
        item["freeSign"]="discard";
        QVERIFY(!w.downloadable(item));
        const auto key="offlineRights/"+QString::fromLatin1(id);
        w.settings.setValue(key,2);
        QVERIFY(!w.downloadable(item));
        QVERIFY(!w.lxRequest(item,script,"lx-download").contains("licensed"));
        w.settings.remove(key);
        auto allowed=meta;
        allowed["downloads"]=QJsonArray{"kg"};
        QVERIFY(w.saveScript(script,allowed));
        QVERIFY(w.downloadable(item));
        QVERIFY(!w.lxRequest(item,script,"lx-download")["item"].toObject().contains("freeSign"));
        w.settings.remove("cacheMiB");
        QCOMPARE(w.cacheLimit(),16);
        w.setCacheLimit(1,true);
        QCOMPARE(w.cacheLimit(),1);
        w.setCacheLimit(0);
        QCOMPARE(w.cacheLimit(),0);
    }
    void boundedPreload() {
        // Keep the decoder side idle until the ring is full. Interrupt the
        // upstream once and check byte-for-byte recovery at the exact offset.
        QTcpServer source;
        source.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(source.listen(QHostAddress::LocalHost));
        QByteArray body(9*Phone::MiB+103,0);
        for(int i=0;i<body.size();++i) body[i]=char((i*47+i/257)%251);
        QList<qint64> starts;
        connect(&source,&QTcpServer::newConnection,&source,[&]{
            auto *s=source.nextPendingConnection();
            connect(s,&QTcpSocket::readyRead,s,[&,s]{
                if(!s->peek(4096).contains("\r\n\r\n")) return;
                const auto req=s->readAll().toLower();
                const auto from=req.mid(req.indexOf("range: bytes=")+13).split('-').first().toLongLong();
                starts.append(from);
                const auto size=QByteArray::number(body.size());
                s->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes "+QByteArray::number(from)+"-"+
                    QByteArray::number(body.size()-1)+"/"+size+"\r\nContent-Length: "+QByteArray::number(body.size()-from)+
                    "\r\nConnection: close\r\n\r\n");
                s->write(body.mid(from,starts.size()==1?231771:-1));
                s->disconnectFromHost();
            });
        });
        ReadAhead buffer(nullptr);
        const auto local=buffer.open(QUrl(QString("http://127.0.0.1:%1/sound").arg(source.serverPort())),Phone::MiB);
        QVERIFY(!local.isEmpty());
        QTcpSocket client;
        client.setProxy(QNetworkProxy::NoProxy);
        client.setReadBufferSize(1024);
        client.connectToHost(QHostAddress::LocalHost,local.port());
        client.write("GET "+local.path().toLatin1()+" HTTP/1.1\r\nRange: bytes=0-\r\n\r\n");
        QTRY_COMPARE_WITH_TIMEOUT(buffer.available(),Phone::MiB,8000);
        QCOMPARE(starts,QList<qint64>({0,231771}));
        client.setReadBufferSize(0);
        QByteArray received=client.readAll();
        connect(&client,&QTcpSocket::readyRead,&client,[&]{received+=client.readAll();});
        QTRY_VERIFY_WITH_TIMEOUT(client.state()==QTcpSocket::UnconnectedState,10000);
        received+=client.readAll();
        QVERIFY(received.startsWith("HTTP/1.1 206"));
        QVERIFY(received.mid(received.indexOf("\r\n\r\n")+4)==body);
        QCOMPARE(buffer.available(),0);
        QCOMPARE(starts.size(),2);
    }
    void startupBuffer() {
        QTemporaryDir dir;
        const auto path=makeWav(dir.filePath("silent.wav"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const auto bytes=f.readAll();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int requests=0;
        connect(&server,&QTcpServer::newConnection,&server,[&]{
            auto *s=server.nextPendingConnection();
            connect(s,&QTcpSocket::readyRead,s,[&,s]{
                if(!s->peek(4096).contains("\r\n\r\n")) return;
                const auto query=s->readAll();
                ++requests;
                const bool range=query.toLower().contains("range: bytes=0-");
                QByteArray h=range?"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-"+QByteArray::number(bytes.size()-1)+"/"+QByteArray::number(bytes.size())+"\r\n":"HTTP/1.1 200 OK\r\n";
                s->write(h+"Accept-Ranges: bytes\r\nContent-Length: "+QByteArray::number(bytes.size())+"\r\nConnection: close\r\n\r\n"+bytes);
                s->disconnectFromHost();
            });
        });
        Window w;
        w.setCacheLimit(2);
        const QUrl source(QString("http://127.0.0.1:%1/audio").arg(server.serverPort()));
        w.startMedia(source);
        QVERIFY(w.ahead);
        QTRY_VERIFY_WITH_TIMEOUT(w.canSeek(),7000);
        if(!QMediaDevices::audioOutputs().isEmpty()) QTRY_VERIFY_WITH_TIMEOUT(w.position()>150,7000);
        QVERIFY(w.ahead);
        QCOMPARE(requests,1);
        w.stop();
        QVERIFY(!w.ahead);
        w.setCacheLimit(0);
        w.startMedia(source);
        QVERIFY(!w.ahead);
        w.stop();
    }
    void startup() {
        Window w;
        QCOMPARE(w.windowTitle(),QStringLiteral("轻音"));
        w.show();
        QTRY_VERIFY(w.isVisible());
        QCOMPARE(w.source,"kg");
        QCOMPARE(w.platforms->count(),9);
        QCOMPARE(w.status(),"Stopped");
        QVERIFY(!w.media && !w.playJob && !w.listJob && w.empty->isVisible());
        QVERIFY(!w.next->isEnabled());
        QVERIFY(!w.more->isVisible());
        QVERIFY(QFileInfo(w.bridge.worker()).isFile());
        screenshot(w,"home");
        for(const auto &id:providerIds()) {
            w.choose(id);
            QCOMPARE(w.platforms->currentData().toString(),id);
            QVERIFY(siteOf(id).startsWith("https://"));
            QCOMPARE(w.emptyAction,id=="bd"?"discover":supportsLogin(id)?"login":"sources");
            QVERIFY(!w.listJob);
        }
        w.resize(650,400);
        QTRY_VERIFY(w.volume->isHidden());
        QVERIFY(w.search->width()>=140);
        screenshot(w,"small");
        w.resize(790,530);
        QTRY_VERIFY(w.volume->isVisible());
    }
    void spotifyAccount() {
        QDesktopServices::setUrlHandler("https",this,"captureBrowser");
        const auto cleanup=qScopeGuard([]{QDesktopServices::unsetUrlHandler("https");});
        SpotifyLogin dialog;
        dialog.bridge.nodeProgram=testNode();
        dialog.bridge.workerPath=fixture;
        dialog.client->clear();
        dialog.show();
        screenshot(dialog,"spotify");
        dialog.action->click();
        QVERIFY(!dialog.job && dialog.status->text().contains("Client ID"));
        for(auto invalid:{'b','d'}) {
            dialog.client->setText(QString(32,invalid));
            dialog.action->click();
            QTRY_VERIFY(!dialog.job && dialog.status->text().contains("地址无效"));
            QCOMPARE(browserOpens,0);
        }
        dialog.client->setText(QString(32,'c'));
        dialog.action->click();
        QTRY_COMPARE(browserOpens,1);
        QVERIFY(dialog.job && !dialog.client->isEnabled());
        dialog.action->click();
        QVERIFY(!dialog.job && !dialog.expiry.isActive() && dialog.client->isEnabled());
        dialog.client->setText(QString(32,'a'));
        dialog.action->click();
        QTRY_VERIFY(!dialog.job && dialog.expiry.isActive());
        QCOMPARE(browserOpens,2);
        QVERIFY(dialog.status->text().contains("模拟账号"));
        QCOMPARE(dialog.expiry.interval(),300000);
        dialog.expiry.start(5);
        QTRY_VERIFY(!dialog.expiry.isActive() && dialog.status->text().contains("过期"));
        dialog.action->click();
        QTRY_VERIFY(dialog.expiry.isActive());
        dialog.action->click();
        QVERIFY(!dialog.expiry.isActive() && !dialog.status->text().contains("模拟账号"));
        dialog.client->setText(QString(32,'c'));
        dialog.action->click();
        QTRY_VERIFY(dialog.launched);
        dialog.close();
        QVERIFY(!dialog.job && !dialog.expiry.isActive() && QSettings().allKeys().isEmpty());
    }
    void spotifyLoopback() {
        // Use the packaged worker. Intercept the browser launch and return
        // denial over loopback, without contacting Spotify or using an account.
        QDesktopServices::setUrlHandler("https",this,"captureBrowser");
        const auto cleanup=qScopeGuard([this]{
            QDesktopServices::unsetUrlHandler("https");
            authorization.clear();
        });
        SpotifyLogin dialog;
        dialog.bridge.nodeProgram=testNode();
        dialog.client->setText(QString(32,'a'));
        dialog.show();
        dialog.action->click();
        QTRY_COMPARE_WITH_TIMEOUT(browserOpens,1,10000);
        QVERIFY(dialog.job && dialog.launched);
        const QUrlQuery params(authorization);
        const QUrl callback(params.queryItemValue("redirect_uri",QUrl::FullyDecoded));
        QVERIFY(callback.scheme()=="http" && callback.host()=="127.0.0.1" &&
                callback.path()=="/callback" && callback.port()>=1024);
        const auto state=params.queryItemValue("state").toLatin1();
        QVERIFY(state.size()==43);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(QHostAddress::LocalHost,quint16(callback.port()));
        QVERIFY(socket.waitForConnected(5000));
        auto request=QByteArray("GET /callback?error=access_denied&state=")+state+
            " HTTP/1.1\r\nHost: 127.0.0.1:"+QByteArray::number(callback.port())+"\r\nConnection: close\r\n\r\n";
        QVERIFY(socket.write(request)==request.size());
        QTRY_VERIFY_WITH_TIMEOUT(socket.canReadLine(),5000);
        QVERIFY(socket.readLine().startsWith("HTTP/1.1 200 "));
        QTRY_VERIFY(!dialog.job && dialog.client->isEnabled());
        QVERIFY(dialog.status->text().contains("已取消 Spotify 授权"));
        QVERIFY(!dialog.expiry.isActive() && QSettings().allKeys().isEmpty());
        // Verify a second attempt can be cancelled and its listener exits.
        dialog.action->click();
        QTRY_COMPARE_WITH_TIMEOUT(browserOpens,2,10000);
        QPointer<QProcess> worker=dialog.job;
        QVERIFY(worker);
        dialog.close();
        QTRY_VERIFY(!worker || worker->state()==QProcess::NotRunning);
        QVERIFY(!dialog.job && QSettings().allKeys().isEmpty());
    }
    void keyboardAndQueue() {
        Window w;
        w.show();
        w.activateWindow();
        QTRY_VERIFY(w.isActiveWindow());
        w.page.op="search";
        w.page.rows={song(1),song(2),song(3)};
        w.render(true);
        w.list->setFocus();
        w.list->setCurrentRow(1);
        QTest::keyClick(w.list,Qt::Key_Plus);
        w.enqueue(1);
        QCOMPARE(w.queue.rows.size(),1);
        w.enqueue(0);
        w.enqueue(2);
        QCOMPARE(w.queue.rows.size(),3);
        // On Windows QWidget may report active before the native window gains focus.
        QTRY_COMPARE(QGuiApplication::focusWindow(),w.windowHandle());
        QTest::keyClick(w.windowHandle(),Qt::Key_L,Qt::ControlModifier);
        QTRY_VERIFY(w.queueView);
        w.selectTrack(1,QMediaPlayer::StoppedState);
        QCOMPARE(w.now()["id"].toString(),"1");
        w.list->setCurrentRow(0);
        QTest::keyClick(w.list,Qt::Key_Delete);
        QCOMPARE(w.track,0);
        QCOMPARE(w.now()["id"].toString(),"1");
        w.changeTrack(-1,Window::Advance::Remote);
        QCOMPARE(w.track,1);
        QCOMPARE(w.status(),"Stopped");
        w.setMode(3);
        w.changeTrack(1,Window::Advance::Remote);
        QCOMPARE(w.track,0);
        QVERIFY(!w.loginJob);
        w.removeFromQueue(0);
        QCOMPARE(w.track,-1);
        w.removeFromQueue(0);
        QVERIFY(w.queue.rows.empty());
        w.goBack();
        QVERIFY(!w.queueView);
        QTest::keyClick(w.windowHandle(),Qt::Key_F,Qt::ControlModifier);
        QTRY_VERIFY(w.search->hasFocus());
        QTest::keyClicks(w.search,"a b");
        QCOMPARE(w.search->text(),"a b");
    }
    void settingsPersistWithoutAccountData() {
        {
            Window w;
            w.show();
            w.choose("tx");
            w.accounts["tx"]={{"name","fixture"},{"session",Obj{{"key","private"}}}};
            w.setMode(2);
            w.resize(800,610);
            w.setVolume(0.43);
            w.mute->click();
            QCOMPARE(w.volumeValue(),0.);
            w.mute->click();
            QCOMPARE(w.volumeValue(),0.43);
            QVERIFY(w.args("tx","audio").contains("auth"));
            QVERIFY(!w.args("tx","login").contains("auth"));
            QVERIFY(!w.args("wy","audio").contains("auth"));
            w.close();
        }
        Window w;
        QCOMPARE(w.source,"tx");
        QCOMPARE(w.size(),QSize(800,610));
        QCOMPARE(w.mode(),2);
        QCOMPARE(w.volumeValue(),0.43);
        QVERIFY(w.accounts.isEmpty());
        QFile ini(w.settings.fileName());
        QVERIFY(ini.open(QIODevice::ReadOnly));
        QVERIFY(!ini.readAll().contains("private"));
        w.setVolume(5.);
        QCOMPARE(w.volumeValue(),1.);
        w.setVolume(-1.);
        QCOMPARE(w.volumeValue(),0.);
    }
    void playlistScrollThenBack() {
        Window w;
        simulate(w);
        w.accounts["kg"]={{"name","example"},{"session",Obj{{"id",1}}}};
        w.home();
        QTRY_COMPARE(w.list->count(),20);
        auto *bar=w.list->verticalScrollBar();
        QTRY_VERIFY(bar->maximum()>110);
        w.list->setCurrentRow(18);
        bar->setValue(bar->maximum());
        const auto firstEnd=bar->value();
        QTRY_COMPARE(w.list->count(),40);
        QCOMPARE(w.list->currentRow(),18);
        QCOMPARE(bar->value(),firstEnd);
        QVERIFY(w.more->isHidden());
        bar->setValue(bar->maximum());
        QTRY_COMPARE(w.list->count(),60);
        QCOMPARE(w.page.next,-1);
        const auto secondEnd=bar->value();
        w.activate(38);
        QTRY_COMPARE(w.list->count(),20);
        QCOMPARE(w.page.op,"tracks");
        screenshot(w,"tracks");
        w.goBack();
        QCOMPARE(w.list->count(),60);
        QCOMPARE(bar->value(),secondEnd);
        QCOMPARE(w.page.op,"library");
        w.queue.rows={song(1),song(2,"bd")};
        w.logout("kg");
        QVERIFY(!w.accounts.contains("kg"));
        QCOMPARE(w.queue.rows.size(),1);
        QVERIFY(w.history.isEmpty());
        QVERIFY(w.page.rows.isEmpty());
    }
    void publicPlaylistFromSearch() {
        Window w;
        simulate(w);
        w.choose("kw");
        const QString link="https://www.kuwo.cn/playlist_detail/429";
        w.search->setText(link);
        QTest::keyClick(w.search,Qt::Key_Return);
        QTRY_COMPARE(w.list->count(),1);
        QVERIFY(w.count->text().contains("歌单"));
        for(int action=0;action<3;++action) {
            w.list->setCurrentRow(0);
            QTest::keyClick(w.list,Qt::Key_Plus);
            QVERIFY(w.queue.rows.isEmpty());
            auto rect=w.list->visualItemRect(w.list->item(0));
            if(action==2) QTest::keyClick(w.list,Qt::Key_Return);
            else QTest::mouseClick(w.list->viewport(),Qt::LeftButton,Qt::NoModifier,
                QPoint(action==0?rect.center().x():rect.right()-20,rect.center().y()));
            QCOMPARE(w.page.op,"tracks");
            QCOMPARE(w.page.title,"公开歌单");
            QTRY_COMPARE(w.list->count(),20);
            auto *bar=w.list->verticalScrollBar();
            bar->setValue(bar->maximum());
            QTRY_COMPARE(w.list->count(),40);
            QVERIFY(!w.more->isVisible());
            w.back->click();
            QCOMPARE(w.page.op,"search");
            QCOMPARE(w.search->text(),link);
            QCOMPARE(w.list->count(),1);
            QVERIFY(!w.loginDialog && !w.listJob && w.accounts.isEmpty());
        }
        w.goBack();
        QCOMPARE(w.page.op,"library");
        QVERIFY(!w.listJob && w.queue.rows.isEmpty());
    }
    void shortPagesRetryAndNavigation() {
        Window w;
        simulate(w);
        w.search->setText("short");
        w.runSearch();
        QTRY_COMPARE(w.page.rows.size(),6);
        QCOMPARE(w.page.next,-1);
        w.search->setText("error");
        w.runSearch();
        QTRY_COMPARE(w.list->count(),20);
        auto *bar=w.list->verticalScrollBar();
        bar->setValue(bar->maximum());
        QTRY_VERIFY(w.failed && w.more->isVisible());
        QCOMPARE(w.list->count(),20);
        QVERIFY(!w.listJob);
        w.page.query="ok";
        w.more->click();
        QTRY_COMPARE(w.list->count(),40);
        QVERIFY(w.more->isHidden());
        w.search->setText("slow");
        w.runSearch();
        w.choose("bd");
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QCOMPARE(w.page.provider,"bd");
        QCOMPARE(w.page.op,"library");
        QCOMPARE(w.list->count(),0);
    }
#ifdef QINGYIN_MPRIS
    void remotePauseWhileLoading() {
        Window w;
        simulate(w);
        QObject parent;
        Transport remote(&parent,&w);
        w.accounts["kg"]={{"session",Obj{{"valid",1}}}};
        Obj first=song(1);
        first["id"]="pending";
        w.queue.provider="kg";
        w.queue.op="search";
        w.queue.query="example";
        w.queue.rows={first,song(2)};
        w.selectTrack(0);
        QVERIFY(w.playJob);
        const auto id=remote.metadata().value("mpris:trackid").value<QDBusObjectPath>();
        remote.Pause();
        QVERIFY(!w.playJob && !w.media);
        QCOMPARE(remote.status(),"Paused");
        remote.Pause();
        QCOMPARE(remote.status(),"Paused");
        remote.Play();
        QTRY_VERIFY(w.playJob && w.playJob->state()==QProcess::Running);
        remote.PlayPause(QDBusMessage());
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QCOMPARE(remote.status(),"Paused");
        QCOMPARE(remote.metadata().value("mpris:trackid").value<QDBusObjectPath>().path(),id.path());
        QVERIFY(!w.media && !w.loginDialog);
        remote.PlayPause(QDBusMessage());
        QVERIFY(w.playJob);
        remote.Stop();
        QCOMPARE(remote.status(),"Stopped");
        QVERIFY(!w.playJob);

        // The backend has stopped at the end of the last loaded row.
        w.queue.next=2;
        w.selectTrack(1,QMediaPlayer::StoppedState);
        w.changeTrack(1,Window::Advance::Automatic);
        QVERIFY(w.moreJob && w.advanceAfterLoad==QMediaPlayer::PlayingState);
        remote.Pause();
        QTRY_VERIFY(!w.moreJob);
        QCOMPARE(w.track,2);
        QCOMPARE(remote.status(),"Paused");
        QVERIFY(!w.playJob && !w.media && !w.loginDialog);
        remote.Play();
        QVERIFY(w.playJob);
        remote.Stop();
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
    }
#endif
    void reconnectStream() {
        QTemporaryDir dir;
        const bool soak=qEnvironmentVariableIsSet("QINGYIN_STREAM_SOAK");
        const bool clocked=!QMediaDevices::audioOutputs().isEmpty();
        if(soak || qEnvironmentVariableIsSet("QINGYIN_REQUIRE_AUDIO"))
            QVERIFY2(clocked,"Real-time stream tests require an audio output");
        QFile wav(makeWav(dir.filePath("silence.wav"),soak?1400:60));
        QVERIFY(wav.open(QIODevice::ReadOnly));
        const auto bytes=wav.readAll();
        QTcpServer server;
        server.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        Window w;
        int requests=0;
        decltype(w.playSerial) interrupted=0;
        bool changedQuality=false;
        connect(&server,&QTcpServer::newConnection,&server,[&]{
            auto *client=server.nextPendingConnection();
            connect(client,&QTcpSocket::readyRead,client,[&,client]{
                if(!client->peek(65536).contains("\r\n\r\n")) return;
                const auto headers=client->readAll();
                if(!headers.startsWith("GET /high.wav ")) changedQuality=true;
                if(++requests==1) {
                    client->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    const auto range=headers.toLower().indexOf("range: bytes=");
                    const auto from=range<0?0:headers.mid(range+13).split('-').first().toInt();
                    QByteArray reply=range<0?QByteArray("HTTP/1.1 200 OK\r\n"):
                        "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes "+QByteArray::number(from)+"-"+
                        QByteArray::number(bytes.size()-1)+"/"+QByteArray::number(bytes.size())+"\r\n";
                    reply+="Content-Type: audio/wav\r\nAccept-Ranges: bytes\r\nConnection: close\r\nContent-Length: "+
                           QByteArray::number(bytes.size()-from)+"\r\n\r\n";
                    client->write(reply);
                    // The first playable response ends mid-song, despite the
                    // advertised content length. Only loopback silence is used.
                    // Some decoders probe the header and issue a second range
                    // request before playback. Truncate the entire first load.
                    if(!interrupted) interrupted=w.playSerial;
                    const int cutoff=16000*(soak?970:16);
                    const bool truncate=clocked && interrupted==w.playSerial;
                    client->write(bytes.mid(from,truncate?qMax(0,cutoff-from):-1));
                }
                client->disconnectFromHost();
            });
        });
        simulate(w);
        w.quality="high";
        w.accounts["kg"]={{"session",Obj{{"valid",1}}}};
        auto item=song(1);
        item["id"]="reconnect";
        item["port"]=int(server.serverPort());
        w.queue.rows={item,song(2)};
        w.selectTrack(0);
        QTRY_VERIFY_WITH_TIMEOUT(w.status()=="Playing" && w.canSeek(),12000);
        QVERIFY(requests>=2);
        QVERIFY(!changedQuality);
        if(clocked) {
            const auto initial=w.playSerial;
            QTRY_VERIFY_WITH_TIMEOUT(w.playSerial>initial && w.status()=="Playing" && w.canSeek(),
                                     soak?1020000:30000);
            QVERIFY(requests>=3);
            QVERIFY(w.position()>500);
            QCOMPARE(w.track,0);
            if(soak) {
                QTRY_VERIFY_WITH_TIMEOUT(w.position()>1210000,350000);
                qInfo("Sustained playback beyond 20 minutes with a truncated response");
            }
        }
        // The next scenario is a new play request, with its own retry budget.
        w.selectTrack(0);
        QTRY_VERIFY(w.status()=="Playing" && w.canSeek());
        w.seek(16000);
        // Without an output the backend can seek but has no advancing clock.
        QTRY_VERIFY(w.position()>=16000);
        if(clocked) QTRY_VERIFY(w.position()>16100);
        const auto before=w.position();
        const auto serial=w.playSerial;
        w.quality="standard";
        w.media->errorOccurred(QMediaPlayer::NetworkError,"");
        w.media->errorOccurred(QMediaPlayer::ResourceError,"");
        QTRY_VERIFY(w.stream.recovering);
        QCOMPARE(w.sessionStatus(),"Buffering");
        QCOMPARE(w.playSerial,serial+1);
        QVERIFY(w.position()>=before-200);
        QTRY_VERIFY_WITH_TIMEOUT(!w.stream.recovering && w.status()=="Playing",10000);
        QVERIFY(w.position()>=before-300);
        QVERIFY(!changedQuality);
        QCOMPARE(w.track,0);
        w.media->errorOccurred(QMediaPlayer::NetworkError,"");
        QTRY_VERIFY(w.stream.recovering);
        w.remoteControl("pause");
        const auto pausedSerial=w.playSerial;
        QTest::qWait(850);
        QCOMPARE(w.playSerial,pausedSerial);
        QVERIFY(!w.playJob && !w.stream.recovering);
        QCOMPARE(w.status(),"Paused");
        QVERIFY(w.position()>=before-300);
        w.remoteControl("play");
        QTRY_VERIFY(w.status()=="Playing" && w.position()>=before-300);
        w.remoteControl("pause");
        w.media->errorOccurred(QMediaPlayer::NetworkError,"");
        QTRY_VERIFY(w.pausedSelection);
        QVERIFY(!w.stream.recovering && w.status()=="Paused");
        w.remoteControl("play");
        QTRY_VERIFY(w.status()=="Playing" && w.position()>=before-300);
        // A decoder failure partway through a stream gets one fresh URL.
        const auto formatSerial=w.playSerial;
        w.media->errorOccurred(QMediaPlayer::FormatError,"");
        QTRY_VERIFY(w.playSerial>formatSerial && w.stream.recovering);
        QTRY_VERIFY_WITH_TIMEOUT(!w.stream.recovering && w.status()=="Playing",10000);
        QVERIFY(w.position()>=before-300);
        QCOMPARE(w.track,0);
        w.media->errorOccurred(QMediaPlayer::FormatError,"");
        QTRY_VERIFY(w.status()=="Stopped");
        QVERIFY(!w.stream.recovering);
        QVERIFY(w.notice->text().contains("格式"));
    }
    void missingAudioOnAdvance() {
        Window w;
        simulate(w);
        w.accounts["kg"]={{"session",Obj{{"valid",1}}}};
        auto item=song(2);
        item["id"]="not-playable";
        w.queue.rows={song(1),item};
        w.selectTrack(0,QMediaPlayer::StoppedState);
        w.changeTrack(1,Window::Advance::Automatic);
        QCOMPARE(w.track,1);
        QTRY_VERIFY(w.stream.recovering);
        QCOMPARE(w.stream.retries,1);
        const auto serial=w.playSerial;
        QTRY_VERIFY(!w.stream.recovering && !w.playJob);
        QCOMPARE(w.playSerial,serial+2); // reload and final stop
        QCOMPARE(w.track,1);
        QVERIFY(w.notice->text().contains("完整音频"));
        for(const auto code:{"preview","region-restricted"}) {
            w.queue.rows[1]["id"]=code;
            w.selectTrack(1);
            const auto request=w.playSerial;
            QTRY_VERIFY(!w.playJob);
            QCOMPARE(w.playSerial,request+1);
            QVERIFY(!w.stream.recovering);
            QCOMPARE(w.status(),"Stopped");
        }
    }
    void retryCancellation() {
        Window w;
        simulate(w);
        w.accounts["kg"]={{"session",Obj{{"valid",1}}}};
        auto item=song(1);
        item["id"]="offline";
        w.queue.rows={item,song(2)};
        w.selectTrack(0);
        QTRY_VERIFY(w.stream.recovering);
        w.selectTrack(1,QMediaPlayer::PausedState);
        QTest::qWait(850);
        QCOMPARE(w.track,1);
        QCOMPARE(w.status(),"Paused");
        QVERIFY(!w.playJob && !w.stream.recovering);
        w.selectTrack(0);
        QTRY_VERIFY(w.stream.recovering);
        w.stop();
        QTest::qWait(850);
        QCOMPARE(w.status(),"Stopped");
        QVERIFY(!w.playJob && !w.stream.recovering);
        w.selectTrack(0);
        w.stream.retries=3;
        QTRY_VERIFY(!w.playJob);
        QCOMPARE(w.status(),"Paused");
        QVERIFY(!w.stream.recovering);
        QVERIFY(w.notice->text().contains("网络"));
    }
    void mobilePauseWhileLoading() {
        Window w;
        simulate(w);
        w.accounts["kg"]={{"session",Obj{{"valid",1}}}};
        auto first=song(1);
        first["id"]="pending";
        w.queue.provider="kg";
        w.queue.op="search";
        w.queue.query="example";
        w.queue.rows={first,song(2)};
        w.selectTrack(0);
        QVERIFY(w.playJob);
        QCOMPARE(w.sessionStatus(),"Buffering");
        w.remoteControl("pause");
        QCOMPARE(w.sessionStatus(),"Paused");
        QVERIFY(!w.playJob && !w.media);
        w.remoteControl("play");
        QVERIFY(w.playJob);
        w.remoteControl("stop");
        QCOMPARE(w.sessionStatus(),"Stopped");
        w.queue.next=2;
        w.selectTrack(1,QMediaPlayer::StoppedState);
        w.changeTrack(1,Window::Advance::Automatic);
        QVERIFY(w.moreJob);
        w.remoteControl("pause");
        QTRY_VERIFY(!w.moreJob);
        QCOMPARE(w.track,2);
        QCOMPARE(w.sessionStatus(),"Paused");
        QVERIFY(!w.playJob && !w.media && !w.loginDialog);
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
    }
    void queuePrefetchRace() {
        Window w;
        simulate(w);
        w.queue.op="search";
        w.queue.provider="kg";
        w.queue.query="example";
        for(int i=1;i<=20;i++) w.queue.rows.append(song(i));
        w.queue.next=20;
        w.selectTrack(19,QMediaPlayer::PausedState);
        w.showQueue(true);
        QTRY_VERIFY(w.moreJob);
        w.changeTrack(1,Window::Advance::Remote);
        QTRY_COMPARE(w.track,20);
        QCOMPARE(w.status(),"Paused");
        QCOMPARE(w.now()["id"].toString(),"21");
        QCOMPARE(w.queue.rows.size(),40);
        w.selectTrack(39,QMediaPlayer::StoppedState);
        w.changeTrack(1,Window::Advance::Remote);
        QVERIFY(w.moreJob);
        w.stop();
        QTRY_VERIFY(!w.moreJob);
        QCOMPARE(w.track,39);
        QCOMPARE(w.status(),"Stopped");
        QVERIFY(!w.loginJob);
    }
    void cancelBeforeAndDuringRequest() {
        Window w;
        simulate(w);
        bool called=false;
        QProcess *job=w.bridge.request({{"op","login"}},[&](const Obj &){called=true;});
        w.bridge.abort(job);
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QVERIFY(!job && !called);
        w.settings.setValue("kg/method","qr");
        w.login("kg");
        QTRY_VERIFY(w.loginJob && w.loginJob->state()==QProcess::Running);
        w.loginDialog->reject();
        QVERIFY(!w.loginDialog && !w.loginJob);
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QVERIFY(w.accounts.isEmpty());
        w.bridge.workerPath.clear();
        Obj result;
        w.bridge.request({},[&](const Obj &r){result=r;});
        QTRY_COMPARE(result["code"].toString(),"internal");
    }
    void coverPolicy() {
        Obj item{{"provider","kg"},{"cover","https://imge.kugou.com/a/b.jpg"}};
        QVERIFY(!Covers::address(item).isEmpty());
        for(const auto *bad:{"http://imge.kugou.com/a.jpg","https://imge.kugou.com.example/a.jpg",
              "https://imge.kugou.com/a.jpg?key=x","https://imge.kugou.com/b.svg",
              "file:///tmp/c.jpg","https://i0.hdslb.com/x.png","https://imge.kugou.com:443/a.jpg"}) {
            item["cover"]=bad;
            QVERIFY(Covers::address(item).isEmpty());
        }
    }
    void webSignInPolicy() {
        WebSession bili("bili");
        QVERIFY(bili.acceptsMethod("web-sms"));
        QVERIFY(bili.acceptsMethod("web-qq"));
        QVERIFY(bili.acceptsMethod("web-wx"));
        QVERIFY(!bili.acceptsMethod("untrusted"));
        QVERIFY(bili.panelScript("web-sms").contains("短信登录"));
        QVERIFY(bili.panelScript("web-qq").contains("QQ登录"));
        QVERIFY(bili.panelScript("web-wx").contains("微信登录"));
        QVERIFY(bili.panelScript("invalid").isEmpty());
        QVERIFY(bili.permits(bili.entry()));
        QVERIFY(bili.permits(QUrl("https://graph.qq.com/")));
        QVERIFY(!bili.permits(QUrl("http://www.bilibili.com/")));
        QVERIFY(!bili.permits(QUrl("https://www.bilibili.com.example.org/")));
        QVERIFY(!bili.permits(QUrl("https://www.bilibili.com:9443/")));
        QVERIFY(!bili.permits(QUrl("file:///tmp/example")));
        QVERIFY(!bili.update("qq.com","SESSDATA","test"));
        QVERIFY(!bili.update("notbilibili.com","SESSDATA","test"));
        QVERIFY(!bili.update("bilibili.com","unrelated","test"));
        QVERIFY(!bili.update("bilibili.com","SESSDATA","test; extra=bad"));
        QVERIFY(bili.update(".bilibili.com","SESSDATA","sample"));
        QVERIFY(bili.session().isEmpty());
        QVERIFY(bili.update("passport.bilibili.com","DedeUserID","123"));
        QCOMPARE(bili.session()["uid"].toString(),"123");
        QVERIFY(bili.update(".bilibili.com","SESSDATA","new"));
        QVERIFY(bili.update(".bilibili.com","SESSDATA","sample",true));
        QVERIFY(bili.session()["cookie"].toString().contains("SESSDATA=new"));
        QVERIFY(bili.update("bilibili.com","SESSDATA","",true));
        QVERIFY(bili.session().isEmpty());
        WebSession wy("wy");
        QVERIFY(wy.acceptsMethod("web-sms"));
        QVERIFY(wy.panelScript("web-sms").contains("手机号登录"));
        QVERIFY(!wy.acceptsMethod("sms"));
        WebSession tx("tx");
        QVERIFY(!tx.acceptsMethod("web-qq"));
        QVERIFY(!tx.update(".qq.com","uin","9"));
        QVERIFY(tx.update(".y.qq.com","uin","9"));
        QVERIFY(tx.session().isEmpty());
        QVERIFY(tx.update("y.qq.com","qm_keyst","sample"));
        QCOMPARE(tx.session()["uin"].toString(),"9");
        WebSession mg("mg");
        QVERIFY(!mg.update(".bilibili.com","pacmtoken","example"));
        QVERIFY(mg.update(".migu.cn","pacmtoken","example"));
        QCOMPARE(mg.session().size(),1);
        WebSession none("unknown");
        QVERIFY(none.entry().isEmpty());
        QVERIFY(none.session().isEmpty());
        for(const auto &id:QStringList{"kw-site","mg-site","kg-site","kugou-site"}) {
            WebSession site(id);
            QVERIFY(site.siteOnly() && site.permits(site.entry()));
            QVERIFY(!site.update(site.entry().host(),"pacmtoken","dummy"));
            QVERIFY(site.session().isEmpty());
            QVERIFY(!site.acceptsMethod("web-sms"));
        }
    }
    void webSignInTab() {
        if(!webLoginAvailable("bili")) QSKIP("Built without the optional browser component");
        Window w;
        simulate(w);
        w.login("bili");
        auto *tabs=w.loginDialog->findChild<QFrame *>("tabs");
        auto buttons=tabs->findChildren<QPushButton *>();
        QCOMPARE(buttons.size(),4);
        const QStringList webTabs={"web-sms","web-qq","web-wx"};
        for(int i=0;i<3;++i) {
            buttons[i+1]->click();
            QCOMPARE(buttons[i+1]->property("method").toString(),webTabs[i]);
            QVERIFY(!w.loginJob);
            QPushButton *launch=nullptr;
            for(auto *b:w.loginDialog->findChildren<QPushButton *>("primary"))
                if(b->isVisible()) launch=b;
            QVERIFY(launch && launch->isEnabled());
            QVERIFY(launch->text().contains(buttons[i+1]->text()));
            if(i==0) screenshot(*w.loginDialog,"login-bili");
            launch->click();
            QVERIFY(w.loginJob);
            QCOMPARE(w.loginJob->arguments(),QStringList({"bili",webTabs[i]}));
            QVERIFY(!launch->isEnabled());
            // Cancel before the deferred start to keep this test offline.
            buttons[0]->click();
        }
        buttons[2]->click();
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        screenshot(*w.loginDialog,"login-bili-qq");
        w.loginDialog->reject();
        w.login("mg");
        QVERIFY(!w.loginJob);
        w.loginDialog->reject();
        QVERIFY(w.accounts.isEmpty());
    }
    void loginMethods() {
        Window w;
        simulate(w);
        auto buttons=[&]{
            QHash<QString,QPushButton *> lookup;
            for(auto *button:w.loginDialog->findChildren<QPushButton *>()) {
                if(button->property("method").isValid())
                    lookup.insert(button->property("method").toString(),button);
                else lookup.insert(button->text(),button);
            }
            return lookup;
        };
        w.login("tx");
        const auto tx=buttons();
        QVERIFY(tx.contains("qq") && tx.contains("wx") && tx.contains("mobile"));
        QVERIFY(tx["qq"]->isChecked());
        tx["wx"]->click();
        QVERIFY(tx["wx"]->isChecked());
        screenshot(*w.loginDialog,"login-qq");
        tx["mobile"]->click();
        w.loginDialog->reject();
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        w.settings.setValue("kg/method","sms");
        w.choose("kg");
        w.login("kg");
        const auto conceptTabs=buttons();
        QVERIFY(!conceptTabs.contains("sms"));
        QVERIFY(conceptTabs.contains("qr") && conceptTabs["qr"]->isChecked());
        QVERIFY(conceptTabs.contains("kg-wechat"));
        conceptTabs["kg-wechat"]->click();
        QVERIFY(conceptTabs["kg-wechat"]->isChecked() && w.loginJob);
        QVERIFY(conceptTabs.contains("qq"));
        conceptTabs["qq"]->click();
        QVERIFY(conceptTabs["qq"]->isChecked() && w.loginJob);
        w.loginDialog->reject();
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        for(const auto &p:QStringList{"kugou","wy"}) {
            w.choose(p);
            w.login(p);
            auto b=buttons();
            QVERIFY(b.contains("sms") && b.contains("qr"));
            if(p=="wy" && webLoginAvailable(p)) {
                QVERIFY(b.contains("web-sms") && b.contains("web"));
                b["web-sms"]->click();
                QVERIFY(!w.loginJob);
            }
            if(p!="wy") {
                QVERIFY(b.contains("qq") && b["sms"]->isChecked() && !w.loginJob);
                b["qq"]->click();
                QVERIFY(w.loginJob);
                QVERIFY(b["qq"]->isChecked());
            }
            b["sms"]->click();
            QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
            QVERIFY(!w.loginJob);
            if(p=="kugou") screenshot(*w.loginDialog,"login-sms");
            auto inputs=w.loginDialog->findChildren<QLineEdit *>();
            QCOMPARE(inputs.size(),3);
            auto *phone=inputs.first(), *code=inputs.at(1);
            QVERIFY(inputs.last()->isHidden());
            auto *send=b.value("获取验证码"), *submit=b.value("登录");
            QVERIFY(send && submit);
            QVERIFY(!send->isEnabled() && !submit->isEnabled());
            QCOMPARE(code->echoMode(),QLineEdit::Password);
            phone->setText(QString("13")+QString(9,'0'));
            QVERIFY(send->isEnabled() && !submit->isEnabled());
            send->click();
            QTRY_VERIFY(!w.loginJob);
            QVERIFY(!send->isEnabled());
            QVERIFY(send->text().contains("重发"));
            code->setText("1000");
            QVERIFY(submit->isEnabled());
            submit->click();
            QTRY_VERIFY(!w.loginJob);
            QVERIFY(code->text().isEmpty());
            QVERIFY(!w.accounts.contains(p));
            b["qr"]->click();
            QVERIFY(phone->text().isEmpty());
            b["sms"]->click();
            phone->setText(QString("13")+QString(9,'0'));
            QVERIFY(!send->isEnabled());
            code->setText("000007");
            submit->click();
            QTRY_VERIFY(!w.loginDialog && w.accounts.contains(p));
            QCOMPARE(w.settings.value(p+"/method").toString(),"sms");
            QTRY_VERIFY(!w.listJob && !w.page.rows.empty());
            QTRY_VERIFY(!w.keyringBusy.contains(p));
            w.logout(p);
        }
        w.settings.sync();
        QFile saved(w.settings.fileName());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto data=saved.readAll();
        QVERIFY(!data.contains("000007") && !data.contains("13000000000"));
    }
    void webAuthorizationFlow() {
        if(!webLoginAvailable("bili")) QSKIP("No web login helper");
        Window w;
        simulate(w);
        w.choose("bili");
        w.settings.setValue("bili/method","web-qq");
        w.login("bili");
        QPushButton *launch=nullptr, *sms=nullptr;
        for(auto *b:w.loginDialog->findChildren<QPushButton *>()) {
            if(b->isVisible() && b->objectName()=="primary") launch=b;
            if(b->property("method").toString()=="web-sms") sms=b;
        }
        QVERIFY(launch && sms && launch->text().contains("QQ"));
        auto start=[&](QString mode) {
            launch->click();
            QVERIFY(w.loginJob && !launch->isEnabled());
            // Replace the deferred program before the event loop can start it.
            w.loginJob->setProgram(w.bridge.nodeProgram);
            w.loginJob->setArguments({fixture,"web-dialog",mode});
        };
        for(auto mode:{"cancel","reject"}) {
            start(mode);
            QTRY_VERIFY(!w.loginJob && launch->isEnabled());
            QVERIFY(w.accounts.isEmpty() && w.loginDialog);
        }
        start("wait");
        QTRY_VERIFY(w.loginJob && w.loginJob->state()==QProcess::Running);
        sms->click();
        QVERIFY(!w.loginJob && launch->isEnabled());
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QVERIFY(w.accounts.isEmpty());
        start("allow");
        QTRY_VERIFY(w.accounts.contains("bili") && !w.loginDialog);
        QCOMPARE(w.settings.value("bili/method").toString(),"web-sms");
        QTRY_VERIFY(!w.listJob && w.page.rows.size()==20);
        QCOMPARE(w.page.title,"我的收藏夹");
#ifdef QINGYIN_KEYRING
        QTRY_VERIFY(w.settings.value("bili/remember").toBool());
#endif
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
    }
    void expiredAccount() {
        Window w;
        simulate(w);
        w.choose("kugou");
        const Obj stale{{"name","test"},{"session",Obj{{"expired",true}}}};
        const Obj valid{{"name","other"},{"session",Obj{{"valid",1}}}};
        w.accounts["kugou"]=stale;
        w.accounts["kg"]=valid;
        w.home();
        QTRY_VERIFY(!w.listJob);
        QVERIFY(w.expiredAccounts.contains("kugou") && !w.accounts.contains("kugou"));
        QCOMPARE(w.accounts.value("kg"),valid);
        // Session removal completes asynchronously on Windows and Linux.
        QTRY_VERIFY(!w.keyringBusy.contains("kugou"));
        QCOMPARE(w.loginButton->text(),"重新登录");
        QCOMPARE(w.cta->text(),"重新登录");
        QVERIFY(!w.loginDialog);
        w.settings.setValue("kugou/method","sms");
        w.cta->click();
        QVERIFY(w.loginDialog && !w.loginJob);
        const auto fields=w.loginDialog->findChildren<QLineEdit *>();
        fields.at(0)->setText("13000000000");
        fields.at(1)->setText("000007");
        QTest::keyClick(fields.at(1),Qt::Key_Return);
        QTRY_VERIFY(!w.loginDialog && !w.listJob && !w.page.rows.isEmpty());
        QVERIFY(!w.expiredAccounts.contains("kugou"));
        QVERIFY(!w.expireLogin("kugou",{{"code","auth-required"}},stale));
        QVERIFY(w.accounts.contains("kugou"));
        w.queue.rows={song(1,"kg")};
        w.accounts["kg"]=stale;
        w.selectTrack(0);
        QTRY_VERIFY(!w.playJob);
        QVERIFY(w.expiredAccounts.contains("kg") && !w.accounts.contains("kg"));
        QVERIFY(w.queue.rows.isEmpty() && w.now().isEmpty() && w.track==-1);
        QVERIFY(w.accounts.contains("kugou") && !w.loginDialog);
        QCOMPARE(w.source,"kugou");
        QCOMPARE(w.status(),"Stopped");
    }
#if defined(QINGYIN_KEYRING) && !defined(Q_OS_WIN)
    void keyringRoundTrip() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QFile stub(temp.filePath("store"));
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write(R"(#!/bin/sh
case "$1" in
store) cat > "$0.data" ;;
lookup) cat "$0.data" ;;
clear) : > "$0.data" ;;
esac
)");
        stub.close();
        QVERIFY(stub.setPermissions(QFile::ReadOwner|QFile::ExeOwner));
        Window w;
        simulate(w);
        w.bridge.keyringProgram=stub.fileName();
        const Obj valid{{"name","test"},{"session",Obj{{"valid",1}}}};
        auto input=valid;
        input.insert("sms","ignored");
        w.accounts["wy"]=input;
        w.saveAuth("wy",input);
        QTRY_VERIFY(!w.keyringBusy.contains("wy"));
        QVERIFY(w.settings.value("wy/remember").toBool());
        w.accounts.clear();
        w.restoreAuth("wy");
        QTRY_VERIFY(!w.keyringBusy.contains("wy"));
        QCOMPARE(w.accounts.value("wy"),valid);
        w.logout("wy");
        QTRY_VERIFY(!w.keyringBusy.contains("wy"));
        QVERIFY(!w.settings.value("wy/remember").toBool());
        QCOMPARE(QFileInfo(stub.fileName()+".data").size(),0);
        w.accounts["wy"]=valid;
        w.saveAuth("wy",valid);
        w.logout("wy");
        QTRY_VERIFY(!w.keyringBusy.contains("wy"));
        QVERIFY(!w.settings.value("wy/remember").toBool() && !w.accounts.contains("wy"));
        QCOMPARE(QFileInfo(stub.fileName()+".data").size(),0);
    }
    void keyringLogout() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QFile stub(temp.filePath("keyring"));
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write("#!/bin/sh\n[ \"$1\" = clear ] || exit 1\nexit 0\n");
        stub.close();
        QVERIFY(stub.setPermissions(QFile::ReadOwner|QFile::ExeOwner));
        Window w;
        simulate(w);
        w.bridge.keyringProgram=stub.fileName();
        const Obj auth{{"name","user"},{"session",Obj{{"valid",1}}}};
        for(bool expired:{false,true}) {
            w.accounts["kg"]=auth;
            w.settings.setValue("kg/remember",true);
            w.queue.provider="kg";
            w.queue.op="tracks";
            w.queue.item={{"title","private"}};
            w.queue.next=50;
            w.queue.rows={song(1,"kg"),song(2,"wy"),song(3,"kg"),song(4,"bd")};
            w.selectTrack(1,QMediaPlayer::PausedState);
            const auto serial=w.trackSerial;
            if(expired) QVERIFY(w.expireLogin("kg",{{"code","auth-required"}},auth));
            else w.logout("kg");
            QVERIFY(!w.accounts.contains("kg"));
            QCOMPARE(w.queue.rows.size(),2);
            QCOMPARE(w.track,0);
            QCOMPARE(w.now()["provider"].toString(),"wy");
            QCOMPARE(w.status(),"Paused");
            QCOMPARE(w.trackSerial,serial);
            QVERIFY(w.queue.item.isEmpty() && w.queue.provider.isEmpty() && w.queue.next==-1);
            QTRY_VERIFY(!w.keyringBusy.contains("kg"));
            QCOMPARE(w.emptyAction,"login");
            QVERIFY(w.cta->isVisible() && w.loginButton->isEnabled());
            QVERIFY(!w.settings.value("kg/remember").toBool());
            QVERIFY(!w.notice->text().contains("清理失败"));
        }
        w.bridge.keyringProgram=temp.filePath("missing");
        w.accounts["kg"]=auth;
        w.settings.setValue("kg/remember",true);
        w.logout("kg");
        QTRY_VERIFY(!w.keyringBusy.contains("kg"));
        QCOMPARE(w.emptyAction,"login");
        QVERIFY(w.notice->text().contains("清理失败"));
    }
#endif
    void smsAccountChoice() {
        Window w;
        simulate(w);
        const QString p="kugou";
        for(bool reselect:{true,false}) {
            w.choose(p);
            w.settings.setValue(p+"/method","sms");
            w.login(p);
            QVERIFY(w.loginDialog && !w.loginJob);
            auto *account=w.loginDialog->findChild<QComboBox *>();
            auto fields=w.loginDialog->findChildren<QLineEdit *>();
            auto *phone=fields.at(0),*code=fields.at(1),*manual=fields.at(2);
            QPushButton *submit=nullptr;
            for(auto *button:w.loginDialog->findChildren<QPushButton *>("primary"))
                if(button->isVisible() && button->text()=="登录") submit=button;
            QVERIFY(submit && account && manual->isHidden() && account->isHidden());
            phone->setText("13000000000");
            code->setText("000008");
            QTest::keyClick(code,Qt::Key_Return);
            QTRY_VERIFY(!w.loginJob && account->isVisible());
            QCOMPARE(account->count(),2);
            QCOMPARE(account->currentIndex(),-1);
            QVERIFY(!submit->isEnabled());
            QVERIFY(w.accounts.isEmpty());
            account->setCurrentIndex(1);
            QVERIFY(submit->isEnabled());
            phone->setText("13000000001");
            QVERIFY(account->isHidden() && account->count()==0 && code->text().isEmpty());
            code->setText("000009");
            submit->click();
            QTRY_VERIFY(!w.loginJob && manual->isVisible());
            QVERIFY(!submit->isEnabled());
            manual->setText("112233");
            QVERIFY(submit->isEnabled());
            if(reselect) {
                phone->setText("13000000000");
                QVERIFY(manual->isHidden() && manual->text().isEmpty());
                code->setText("000008");
                submit->click();
                QTRY_VERIFY(!w.loginJob && account->isVisible());
                account->setCurrentIndex(1);
            }
            submit->click();
            QTRY_VERIFY(!w.loginDialog && w.accounts.contains(p));
            QTRY_VERIFY(!w.listJob && !w.page.rows.isEmpty());
            QTRY_VERIFY(!w.keyringBusy.contains(p));
            w.logout(p);
            QTRY_VERIFY(!w.keyringBusy.contains(p));
        }
        w.settings.sync();
        QFile settings(w.settings.fileName());
        QVERIFY(settings.open(QIODevice::ReadOnly));
        const auto data=settings.readAll();
        QVERIFY(!data.contains("1300000000") && !data.contains("000008") && !data.contains("112233"));
    }
    void bridgeAndSourceFiles() {
        Window w;
        w.bridge.nodeProgram=testNode();
        const QByteArray script=R"(/** @name fixture */
          lx.on('request',()=>Promise.reject());
          lx.send('inited',{sources:{kg:{actions:['musicUrl'],qualitys:['128k']}}});)";
        Obj result;
        w.bridge.request({{"op","lx-info"},{"provider","bd"},{"script",QString::fromUtf8(script)}},
            [&](const Obj &r){result=r;});
        QTRY_VERIFY(!result.isEmpty());
        QVERIFY(result["ok"].toBool());
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QVERIFY(!w.saveScript(QByteArray(1024*1024+1,'a'),result));
        QVERIFY(w.saveScript(script,result));
        w.settings.beginGroup("sources");
        const auto keys=w.settings.childKeys();
        w.settings.endGroup();
        QCOMPARE(keys.size(),1);
        QVERIFY(w.selectedScript("kg").isNull());
        w.settings.setValue("activeSource",keys.first());
        QCOMPARE(w.selectedScript("kg").toUtf8(),script);
        QCOMPARE(w.selectedScript("kugou").toUtf8(),script);
        QVERIFY(w.selectedScript("bd").isNull());
        QFile file(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/sources/"+keys.first()+".js");
#ifndef Q_OS_WIN
        QVERIFY(!(file.permissions() & (QFile::ReadGroup|QFile::ReadOther)));
#endif
        QVERIFY(file.open(QIODevice::Append));
        file.write(" ");
        file.close();
        QVERIFY(w.selectedScript("kg").isEmpty());
        QVERIFY(!w.selectedScript("kg").isNull());
        w.queue.rows={song(1)};
        w.selectTrack(0);
        QVERIFY(w.notice->text().contains("重新导入"));
        QVERIFY(!w.playJob && !w.loginDialog);
    }
    void sourceDialogLifecycle() {
        QTemporaryDir d;
        QFile original(d.filePath("custom.js"));
        QVERIFY(original.open(QIODevice::WriteOnly));
        original.write(R"(/** @name 轻音测试 */
            const {on,send,EVENT_NAMES}=globalThis.lx;
            on(EVENT_NAMES.request,()=>Promise.reject());
            send(EVENT_NAMES.inited,{sources:{kg:{type:'music',actions:['musicUrl'],qualitys:['128k']}}});)");
        original.close();
        Window w;
        // Use the real offline LX importer. The catalog fixture cannot parse scripts.
        w.bridge.nodeProgram=testNode();
        w.show();
        QVERIFY(QFileInfo(w.bridge.worker()).isFile());
        auto find=[](QWidget *root,const QString &caption) -> QPushButton * {
            for(auto *b:root->findChildren<QPushButton *>()) if(b->text()==caption) return b;
            return nullptr;
        };
        auto interact=[&](std::function<void(QDialog *,QListWidget *)> action){
            w.sourceDialog();
            QPointer<QDialog> dialog=w.sourceManager;
            QVERIFY(dialog && dialog->isVisible());
            auto *choices=dialog->findChild<QListWidget *>();
            QVERIFY(choices);
            action(dialog,choices);
            if(dialog && dialog->isVisible()) dialog->reject();
            QTRY_VERIFY(!dialog);
        };
        interact([&](QDialog *dialog,QListWidget *choices){
            auto *add=find(dialog,"导入 .js…");
            QVERIFY(add);
            QTimer::singleShot(80,dialog,[&]{
                auto *file=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                QVERIFY(file);
                auto *name=file->findChild<QLineEdit *>("fileNameEdit");
                QVERIFY(name);
                name->setText(original.fileName());
                QMetaObject::invokeMethod(file,"accept",Qt::QueuedConnection);
            });
            add->click();
            QTRY_COMPARE_WITH_TIMEOUT(choices->count(),2,4000);
            QCOMPARE(choices->currentRow(),1);
            QVERIFY(choices->currentItem()->text().contains("轻音测试"));
            auto *use=find(dialog,"使用所选音源");
            QVERIFY(use && use->isEnabled());
            use->click();
        });
        QVERIFY(!w.selectedScript("kg").isEmpty());
        const auto id=w.settings.value("activeSource").toString();
        for(int index:{0,1}) {
            interact([&](QDialog *dialog,QListWidget *choices){
                choices->setCurrentRow(index);
                auto *use=find(dialog,"使用所选音源");
                QVERIFY(use && use->isEnabled());
                use->click();
            });
            QCOMPARE(w.selectedScript("kugou").isNull(),index==0);
        }
        interact([&](QDialog *dialog,QListWidget *choices){
            QCOMPARE(choices->currentRow(),1);
            auto *remove=find(dialog,"删除");
            QVERIFY(remove && remove->isEnabled());
            QTimer::singleShot(40,dialog,[]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                QCOMPARE(box->defaultButton(),box->button(QMessageBox::Cancel));
                QCOMPARE(box->button(QMessageBox::Yes)->text(),QString("删除"));
                QCOMPARE(box->button(QMessageBox::Cancel)->text(),QString("取消"));
                box->button(QMessageBox::Yes)->click();
            });
            remove->click();
            QCOMPARE(choices->count(),1);
        });
        QVERIFY(w.selectedScript("kg").isNull() && w.scriptInfo(id).isEmpty());
        QVERIFY(original.exists());
        QVERIFY(!QFile::exists(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/sources/"+id+".js"));
    }
    void lxChannel() {
        Window w;
        simulate(w);
        w.choose("lx");
        QCOMPARE(w.platforms->currentText(),"LX Music");
        QCOMPARE(w.loginButton->text(),"添加 LX Music 音源");
        QVERIFY(!w.search->isEnabled() && !w.loginDialog && w.lxCatalog->isHidden());
        auto interact=[&](bool cancel){
            w.loginButton->click();
            auto *d=w.sourceManager.data();
            QVERIFY(d && d->isVisible());
            auto *link=d->findChild<QLineEdit *>("sourceLink");
            auto *choices=d->findChild<QListWidget *>();
            auto *use=d->findChild<QPushButton *>("primary");
            QVERIFY(link && choices && use);
            link->setText("http://example.org/not-https");
            QTest::keyClick(link,Qt::Key_Return);
            QVERIFY(choices->isEnabled());
            link->setText(cancel?"https://source.example.org/wait":"https://source.example.org/fixture.js");
            QTest::keyClick(link,Qt::Key_Return);
            QVERIFY(!choices->isEnabled() && !use->isEnabled() && link->text().isEmpty());
            QVERIFY(!link->isUndoAvailable());
            if(cancel) {d->reject();return;}
            QTRY_COMPARE(choices->count(),2);
            QVERIFY(!w.settings.contains("activeSource") && use->isEnabled());
            QVERIFY(choices->currentItem()->text().contains("链接测试"));
            screenshot(*d,"lx-sources");
            use->click();
        };
        interact(true);
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        interact(false);
        QVERIFY(w.lxCatalog->isVisible() && w.search->isEnabled());
        QCOMPARE(w.lxCatalog->count(),3);
        screenshot(w,"lx-channel");
        const auto id=w.settings.value("activeSource").toString();
        QVERIFY(w.selectedScript("kg").isNull());
        QVERIFY(!w.selectedScript("kg",true).isEmpty());
        const auto meta=w.settings.value("sources/"+id).toByteArray();
        QVERIFY(!meta.contains("example.org") && !meta.contains("scriptBase64"));
        w.accounts["kg"]={{"session",Obj{{"expired",true}}}};
        w.search->setText("测试");w.runSearch();
        QTRY_VERIFY(!w.listJob);
        QCOMPARE(w.page.provider,"kg");
        QVERIFY(!w.page.rows.isEmpty() && w.page.rows.first()["viaLx"].toBool());
        QVERIFY(!w.pageArgs(w.page,20).contains("auth"));
        w.page.rows.first()["freeSign"]="fixture";
        w.page.rows.first()["session"]=Obj{{"fixture",true}};
        w.page.rows.first()["albumId"]=Obj{{"fixture",true}};
        w.activate(0);
        QTRY_VERIFY(!w.playJob);
        QVERIFY(w.notice->text().contains("音源未返回") && !w.loginDialog);
        w.lxCatalog->setCurrentIndex(w.lxCatalog->findData("wy"));
        emit w.lxCatalog->activated(w.lxCatalog->currentIndex());
        QTRY_VERIFY(!w.listJob && w.page.provider=="wy");
        QCOMPARE(w.queue.provider,"kg");
        w.settings.remove("activeSource");
        w.choose("tx");
        w.toggle();
        QVERIFY(!w.playJob && !w.loginDialog && w.notice->text().contains("不支持此曲库"));
        w.choose("lx");
        w.resize(650,400);
        QTRY_VERIFY(w.loginButton->width()>=w.loginButton->sizeHint().width());
    }
    void lxCatalogIdentity() {
        Page catalog;
        catalog.provider="kg";
        catalog.op="search";
        catalog.query="测试";
        catalog.viaLx=true;
        QString temporary;
        {
            Window w;
            const auto first=w.pageArgs(catalog,0);
            temporary=first["device"].toString();
            QVERIFY(temporary.size()==32 && !first.contains("auth"));
            QVERIFY(!w.settings.contains("kg/device"));

            // Signing in must not attach the account, or its device, to
            // an anonymous result page already in the playback queue.
            w.accounts["kg"]={{"session",Obj{{"valid",true}}}};
            const auto account=w.args("kg","search");
            QVERIFY(account.contains("auth") && account["device"].toString()!=temporary);
            const auto next=w.pageArgs(catalog,20);
            QVERIFY(!next.contains("auth") && next["device"].toString()==temporary);
            QVERIFY(w.settings.value("kg/device").toString()==account["device"].toString());
            auto other=catalog;
            other.provider="kugou";
            const auto second=w.pageArgs(other,0);
            QVERIFY(second["device"].toString().size()==32 && second["device"].toString()!=temporary);
            QVERIFY(!w.settings.contains("kugou/device"));
            QVERIFY(w.pageArgs(catalog,40)["device"].toString()==temporary);
        }
        Window reopened;
        QVERIFY(reopened.pageArgs(catalog,0)["device"].toString()!=temporary);
    }
    void lxNarrowHeader() {
        Window w;
        w.resize(650,400);
        w.show();
        // Reproduce wider font metrics even on hosts with CJK fonts.
        auto font=w.loginButton->font();
        font.setLetterSpacing(QFont::AbsoluteSpacing,5);
        w.loginButton->setFont(font);
        w.choose("lx");
        QCoreApplication::processEvents();
        QCOMPARE(w.width(),650);
        QCOMPARE(w.loginButton->text(),"添加 LX Music 音源");
        const auto hint=w.loginButton->sizeHint().width();
        const auto description=QString("available %1, button %2, requested %3, search %4")
            .arg(w.width()).arg(w.loginButton->width()).arg(hint).arg(w.search->width());
        QVERIFY2(w.loginButton->width()>=hint,qPrintable(description));
        QVERIFY(w.search->width()>=140 && w.platforms->width()>=142);
        QVERIFY(w.menuButton->geometry().right()<w.width());
        QVERIFY(w.search->geometry().right()<w.loginButton->geometry().left());
        screenshot(w,"lx-narrow");
        w.choose("kg");
        QTRY_COMPARE(w.loginButton->text(),"登录");
        QVERIFY(w.loginButton->maximumWidth()<=121);
        w.resize(790,530);
        w.choose("lx");
        QTRY_VERIFY(w.loginButton->width()>=hint);
    }
    void lxQueueSurvivesAccountChange() {
        Window w;
        simulate(w);
        w.choose("lx");
        w.queue.provider="kg";
        w.queue.op="search";
        w.queue.query="测试";
        w.queue.viaLx=true;
        w.queue.rows={song(1)};
        const Obj first{{"next",20},{"items",QJsonArray{song(1),song(2),song(2)}}};
        w.appendPage(w.queue,first);
        QCOMPARE(w.queue.rows.size(),3);
        QVERIFY(!w.queue.rows[0]["viaLx"].toBool() && w.queue.rows[1]["viaLx"].toBool());
        w.selectTrack(1,QMediaPlayer::StoppedState);
        w.expandQueue();
        QVERIFY(w.moreJob);
        const Obj expired{{"session",Obj{{"expired",true}}}};
        w.accounts["kg"]=expired;
        QVERIFY(w.expireLogin("kg",{{"code","auth-required"}},expired));
        QVERIFY(w.moreJob && w.queue.viaLx);
        QCOMPARE(w.track,0);
        QVERIFY(w.now()["viaLx"].toBool());
        QTRY_VERIFY(!w.moreJob);
        QCOMPARE(w.queue.next,40);
        QCOMPARE(w.queue.rows.size(),23);
        for(const auto &row:std::as_const(w.queue.rows)) QVERIFY(row["viaLx"].toBool());
        // The inverse case discards the private cursor, keeping anonymous rows.
        w.queue.viaLx=false;
        w.queue.rows.append(song(3));
        w.clearAccountQueue("kg");
        QCOMPARE(w.queue.next,-1);
        QVERIFY(w.queue.provider.isEmpty() && w.now()["viaLx"].toBool());
        QCOMPARE(w.queue.rows.size(),23);
        QCOMPARE(w.source,"lx");
    }
    void lxMultipleSources() {
        const auto open=[](Window &window,const std::function<void(QDialog *,QListWidget *,QPushButton *,QCheckBox *)> &run){
            window.loginButton->click();
            QPointer<QDialog> d=window.sourceManager;
            QVERIFY(d && d->isVisible());
            auto *choices=d->findChild<QListWidget *>("sourceChoices");
            auto *use=d->findChild<QPushButton *>("primary");
            auto *shared=d->findChild<QCheckBox *>("shareLxSource");
            QVERIFY(choices && use && shared);
            run(d,choices,use,shared);
            if(d && d->isVisible()) d->reject();
            QTRY_VERIFY(!d);
        };
        QString active;
        {
            Window w;
            simulate(w);
            w.choose("lx");
            open(w,[](QDialog *d,QListWidget *choices,QPushButton *use,QCheckBox *shared){
                auto *link=d->findChild<QLineEdit *>("sourceLink");
                QVERIFY(link && !shared->isChecked());
                for(int i=0;i<2;++i) {
                    link->setText("https://source.example.org/fixture.js");
                    QTest::keyClick(link,Qt::Key_Return);
                    QTRY_VERIFY(choices->isEnabled() && use->isEnabled());
                    QCOMPARE(choices->count(),2);
                }
                use->click();
            });
            active=w.settings.value("activeSource").toString();
            QVERIFY(!active.isEmpty());
            QVERIFY(w.saveScript("/* second */",{{"info",Obj{{"name","第二个"}}},
                {"abilities",Obj{{"kw",QJsonArray{"320k"}}}}}));
            w.search->setText("匿名搜索");
            w.runSearch();
            QTRY_VERIFY(!w.listJob);
            w.enqueue(0);
            w.showQueue(true);
            open(w,[](auto *,QListWidget *choices,QPushButton *use,QCheckBox *shared){
                QCOMPARE(choices->count(),3);
                QVERIFY(!use->isEnabled() && !shared->isChecked());
                choices->setCurrentRow(3-choices->currentRow());
                QVERIFY(choices->currentItem()->text().contains("第二个"));
                shared->click();
                use->click();
            });
            QVERIFY(w.queueView && w.queue.rows.size()==1);
            w.goBack();
            QVERIFY(w.page.rows.isEmpty() && w.page.op=="library");
            QCOMPARE(w.lxCatalog->count(),1);
            QCOMPARE(w.lxCatalog->currentData().toString(),"kw");
            QCOMPARE(w.selectedScript("kw"),"/* second */");
        }
        Window restored;
        simulate(restored);
        QCOMPARE(restored.source,"lx");
        QCOMPARE(restored.lxCatalog->currentData().toString(),"kw");
        open(restored,[&](QDialog *d,QListWidget *choices,QPushButton *use,QCheckBox *shared){
            QCOMPARE(choices->count(),3);
            QVERIFY(shared->isChecked());
            shared->click();
            QVERIFY(use->isEnabled());
            for(auto *b:d->findChildren<QPushButton *>()) if(b->text()=="删除") {
                QTimer::singleShot(25,d,[]{
                    auto *question=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    QVERIFY(question);
                    question->button(QMessageBox::Yes)->click();
                });
                b->click();
                break;
            }
            QCOMPARE(choices->count(),2);
            QVERIFY(!restored.search->isEnabled());
            choices->setCurrentRow(1);
            QCOMPARE(choices->currentItem()->data(Qt::UserRole).toString(),active);
            use->click();
        });
        QVERIFY(restored.selectedScript("kg").isNull());
        QCOMPARE(restored.selectedScript("kg",true),"/* link fixture */");
    }
    void audioDialogLifecycle() {
        // On Windows the player must release the WAV before directory cleanup.
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        Window w;
        w.show();
        w.openDialog();
        QPointer<QFileDialog> picker=w.findChild<QFileDialog *>("audioChooser");
        QVERIFY(picker && picker->isVisible());
        QCOMPARE(picker->fileMode(),QFileDialog::ExistingFiles);
        w.openDialog();
        QCOMPARE(w.findChildren<QFileDialog *>("audioChooser").size(),1);
        picker->reject();
        QTRY_VERIFY(!picker);
        QVERIFY(w.queue.rows.isEmpty());
        auto file=makeWav(temp.filePath("轻音 sample.wav"));
        QVERIFY(!file.isEmpty());
        w.openDialog();
        picker=w.findChild<QFileDialog *>("audioChooser");
        QVERIFY(picker);
        picker->setDirectory(temp.path());
        auto *name=picker->findChild<QLineEdit *>("fileNameEdit");
        QVERIFY(name);
        name->setText(file);
        QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
        QTRY_VERIFY(!picker);
        QTRY_COMPARE(w.status(),"Playing");
        QCOMPARE(w.now()["id"].toString(),QFileInfo(file).canonicalFilePath());
        w.openDialog();
        picker=w.findChild<QFileDialog *>("audioChooser");
        QVERIFY(picker);
        w.close();
        QTRY_VERIFY(!picker);
    }
    void localPlaybackAndSeek() {
        QTemporaryDir dir;
        const QString a=makeWav(dir.filePath("第一首.wav")),b=makeWav(dir.filePath("second.WAV"));
        Window w;
        w.show();
        QVERIFY(!w.openFiles({dir.filePath("missing.mp3"),fixture}));
        QVERIFY(w.openFiles({a,b},false));
        QCOMPARE(w.page.rows.size(),2);
        QVERIFY(!w.media);
        w.activate(0);
        QTRY_COMPARE(w.status(),"Playing");
        QTRY_VERIFY(w.canSeek());
        QCOMPARE(w.duration(),15000);
        w.toggle();
        QTRY_COMPARE(w.status(),"Paused");
        QSignalSpy seeks(&w,&Window::seeked);
        w.seek(3400);
        QCOMPARE(seeks.count(),1);
        QCOMPARE(w.position(),3400);
        w.setMode(2);
        w.changeTrack(1,Window::Advance::Automatic);
        QCOMPARE(w.track,0);
        QTRY_COMPARE(w.status(),"Playing");
        w.changeTrack(1);
        QCOMPARE(w.track,1);
        QTRY_COMPARE(w.status(),"Playing");
        w.setMode(1);
        w.changeTrack(1,Window::Advance::Automatic);
        QCOMPARE(w.track,0);
        w.setMode(0);
        w.changeTrack(1);
        w.changeTrack(1,Window::Advance::Automatic);
        QCOMPARE(w.status(),"Stopped");
        QCOMPARE(w.position(),0);
        QVERIFY(!w.canSeek());
    }
    void onlineLyricsLifecycle() {
        Window w;
        simulate(w);
        w.queue.rows={song(1,"wy"),song(2,"wy"),song(3,"wy"),song(4,"bili")};
        w.accounts["wy"]={{"name","fixture"},{"session",Obj{{"valid",1}}}};
        w.selectTrack(0,QMediaPlayer::StoppedState);
        QVERIFY(!w.lyricJob && !w.lyricsPage);
        w.nowPlaying->click();
        QVERIFY(w.lyricJob);
        QTRY_VERIFY(w.lyricJob->state()==QProcess::Running);
        w.changeTrack(1,Window::Advance::Remote);
        QTRY_VERIFY(!w.lyricJob);
        auto *lines=w.lyricsPage->findChild<QListWidget *>();
        QVERIFY(lines);
        QTRY_COMPARE(lines->count(),1);
        QCOMPARE(lines->item(0)->text(),"测试行 2");
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        QCOMPARE(w.status(),"Stopped");
        w.changeTrack(1,Window::Advance::Remote);
        QTRY_VERIFY(!w.lyricJob);
        QVERIFY(lines->isHidden());
        const auto message=[&]{
            for(auto *l:w.lyricsPage->findChildren<QLabel *>())
                if(l->isVisible() && l->text().contains("歌词")) return l->text();
            return QString();
        };
        QVERIFY(message().contains("网络"));
        w.changeTrack(1,Window::Advance::Remote);
        QVERIFY(!w.lyricJob);
        QVERIFY(message().contains("暂不提供"));
        screenshot(w,"lyrics-empty");
        w.changeTrack(1,Window::Advance::Remote);
        QVERIFY(w.lyricJob);
        w.goBack();
        QVERIFY(!w.lyricJob && !w.nowPlaying->isChecked());
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
        w.nowPlaying->click();
        QVERIFY(w.lyricJob);
        w.removeFromQueue(0);
        QVERIFY(!w.lyricJob && !w.nowPlaying->isEnabled() && !w.nowPlaying->isChecked());
        QVERIFY(!w.loginDialog && w.accounts.contains("wy"));
    }
    void playlistLocal() {
        Window w;
        simulate(w);
        w.importButton->click();
        QPointer<QDialog> d=w.findChild<QDialog *>("importDialog");
        previewTransfer(w,d);
        if(QTest::currentTestFailed()) return;
        auto *rows=d->findChild<QListWidget *>("importPreview");
        auto *candidate=d->findChild<QComboBox *>("importCandidate");
        auto *start=d->findChild<QPushButton *>("primary");
        auto *title=d->findChild<QLineEdit *>("importName");
        QVERIFY(candidate && title);
        rows->setCurrentRow(1);
        QCOMPARE(candidate->count(),2);
        candidate->activated(1);
        QCOMPARE(rows->item(1)->checkState(),Qt::Checked);
        screenshot(*d,"playlist-preview");
        start->click();
        QCOMPARE(title->text(),"原歌单");
        QCOMPARE(start->text(),"保存到本机");
        title->setText("   ");
        QVERIFY(!start->isEnabled());
        title->setText("本机测试");
        start->click();
        QTRY_VERIFY(d.isNull());
        QCOMPARE(w.page.op,"imported");
        QCOMPARE(w.page.rows.size(),2);
        QCOMPARE(w.page.rows.last()["id"].toString(),"3");
        QCOMPARE(w.page.provider,"tx");
        QCOMPARE(w.source,"tx");
        QCOMPARE(w.platforms->currentData().toString(),"tx");
        QCOMPARE(w.settings.value("platform").toString(),"kg");
        QCOMPARE(w.page.title,"本机测试");
        const auto entry=w.page.item;
        const auto id=entry["saved"].toString();
        QCOMPARE(id.size(),32);
        QFile file(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/playlists/"+id+".json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes=file.readAll();
        QVERIFY(!bytes.contains("private-") && !bytes.contains("://") && !bytes.contains("session"));
        QCOMPARE(QJsonDocument::fromJson(bytes).object()["songs"].toArray().size(),2);
#ifndef Q_OS_WIN
        QVERIFY(!(file.permissions() & (QFile::ReadGroup|QFile::ReadOther)));
#endif
        file.close();
        w.importPlaylist();
        d=w.findChild<QDialog *>("importDialog");
        QVERIFY(d);
        auto *mode=d->findChild<QComboBox *>("importMode");
        auto *target=d->findChild<QComboBox *>("importPlatform");
        QVERIFY(mode && target);
        QCOMPARE(mode->currentData().toString(),"current");
        target->setCurrentIndex(target->findData("tx"));
        d->findChild<QPushButton *>("primary")->click();
        rows=d->findChild<QListWidget *>("importPreview");
        QCOMPARE(rows->count(),2);
        QCOMPARE(rows->item(1)->checkState(),Qt::Checked);
        d->reject();
        QTRY_VERIFY(d.isNull());
        w.goBack();
        QCOMPARE(w.page.op,"imports");
        QCOMPARE(w.source,"kg");
        QVERIFY(w.page.rows.contains(entry));
        QVERIFY(file.remove());
        w.openImported(entry);
        QCOMPARE(w.page.op,"imports");
    }
    void playlistTransfer_data() {
        QTest::addColumn<QString>("mode");
        for(const auto *m:{"create","append","changed","stop"}) QTest::newRow(m)<<QString::fromLatin1(m);
    }
    void playlistTransfer() {
        QFETCH(QString,mode);
        Window w;
        simulate(w);
        w.accounts["tx"]=Obj{{"name","模拟账号"},{"session",Obj{{"transfer",true}}}};
        w.importPlaylist();
        auto *d=w.findChild<QDialog *>("importDialog");
        previewTransfer(w,d);
        if(QTest::currentTestFailed()) return;
        auto *rows=d->findChild<QListWidget *>("importPreview");
        auto *start=d->findChild<QPushButton *>("primary");
        auto *keywords=d->findChild<QLineEdit *>("importKeywords");
        auto *save=d->findChild<QComboBox *>("importDestination");
        auto *status=d->findChild<QLabel *>("importStatus");
        QVERIFY(keywords && save && status && button(d,"重搜"));
        rows->setCurrentRow(1);
        keywords->setText("手动重搜");
        button(d,"重搜")->click();
        QTRY_VERIFY(start->isEnabled());
        QCOMPARE(rows->item(1)->checkState(),Qt::Checked);
        start->click();
        QCOMPARE(save->currentData().toString(),"create");
        QCOMPARE(start->text(),"确认新建并导入");
        if(mode=="changed") {
            w.accounts.remove("tx");
            start->click();
            QCOMPARE(save->currentData().toString(),"local");
            QVERIFY(status->text().contains("登录状态已变化"));
            d->reject();
            return;
        }
        if(mode=="append") {
            QVERIFY(button(d,"加载我的歌单…"));
            button(d,"加载我的歌单…")->click();
            QTRY_VERIFY(start->isEnabled());
            QCOMPARE(save->currentData().toString(),"801");
            QCOMPARE(save->findData("800"),-1);
            QCOMPARE(start->text(),"确认追加");
        }
        screenshot(*d,"playlist-"+mode);
        start->click();
        if(mode=="stop") {
            // Cancellation must not silently kill a request already sent to
            // the platform or send a second write after the stop request.
            d->reject();
            QVERIFY(d->isVisible());
            QVERIFY(status->text().contains("正在等待本批结果"));
        }
        QTRY_VERIFY_WITH_TIMEOUT(button(d,"完成"),12000);
        if(mode=="stop") {
            QVERIFY(status->text().contains("已停止"));
            QVERIFY(status->text().contains("平台已接收 0 首"));
        } else if(mode=="append") {
            QVERIFY2(status->text().contains("跳过已收录 1 首"),qPrintable(status->text()));
            QVERIFY(status->text().contains("部分歌曲未确认"));
        } else {
            QVERIFY2(status->text().contains("回读确认 2 / 2"),qPrintable(status->text()));
        }
        screenshot(*d,"playlist-result-"+mode);
        button(d,"完成")->click();
    }
    void playlistResume() {
        Window w;
        simulate(w);
        w.importPlaylist();
        QPointer<QDialog> d=w.findChild<QDialog *>("importDialog");
        QVERIFY(d);
        auto *input=d->findChild<QPlainTextEdit *>("importInput");
        auto *rows=d->findChild<QListWidget *>("importPreview");
        auto *status=d->findChild<QLabel *>("importStatus");
        auto *target=d->findChild<QComboBox *>("importPlatform");
        auto *start=d->findChild<QPushButton *>("primary");
        auto *resume=button(d,"继续匹配");
        QVERIFY(input && rows && status && target && start && resume);
        input->setPlainText("https://music.163.com/playlist?id=730");
        target->setCurrentIndex(target->findData("tx"));
        start->click();
        d->reject();
        QVERIFY(start->isEnabled());
        QVERIFY(status->text().contains("已停止读取"));
        start->click();
        QTRY_COMPARE_WITH_TIMEOUT(rows->count(),2,12000);
        d->reject();
        QVERIFY(resume->isVisible() && resume->isEnabled());
        QVERIFY(status->text().contains("尚未写入账号"));
        resume->click();
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(),12000);
        QCOMPARE(rows->count(),2);
        QCOMPARE(rows->item(0)->checkState(),Qt::Checked);
        QVERIFY(rows->item(1)->text().contains("请核对"));
        QVERIFY(resume->isHidden());
        d->reject();
        QTRY_VERIFY(d.isNull());
        QTRY_VERIFY(w.bridge.findChildren<QProcess *>().isEmpty());
    }
    void errorMessages() {
        QVERIFY(Bridge::errorText({{"code","preview"}},"kg").contains("试听"));
        QVERIFY(Bridge::errorText({{"code","region-restricted"}},"bd").contains("中国大陆"));
        QVERIFY(Bridge::errorText({{"code","verify"}},"tx").contains("验证"));
        QCOMPARE(stamp(125500),"2:05");
    }
};

int main(int argc,char **argv) {
    QTemporaryDir dir;
    if(!dir.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME",dir.path().toUtf8());
    qputenv("XDG_CACHE_HOME",dir.path().toUtf8());
    qputenv("XDG_DATA_HOME",dir.path().toUtf8());
    qunsetenv("QINGYIN_SPOTIFY_CLIENT_ID");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QApplication::setStyle("Fusion");
    QCoreApplication::setOrganizationName("qingyin");
    QCoreApplication::setApplicationName("gui-tests");
    GuiTests tests;
    return QTest::qExec(&tests,argc,argv);
}
#include "gui.moc"
