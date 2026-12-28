#include "window.hpp"
#include "lyrics.hpp"
#include "appconfirmation.hpp"
#include "spotify.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QTest>
#include <QSignalSpy>
#include <QJsonArray>
#include <QUrlQuery>
#include <QTcpSocket>
#include <QUuid>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QSettings>

class EmbeddedTests:public QObject {
    Q_OBJECT
    void snapshot(QWidget *w,QString name) {
        const auto path=qEnvironmentVariable("QINGYIN_SNAPSHOTS");
        if(!path.isEmpty()) QVERIFY(w->grab().save(path+"/mobile-"+name+".png"));
    }
private slots:
    void init() {QSettings().clear();}
    void compactLayout() {
        Window w;
        w.resize(360,640);
        w.show();
        QTest::qWait(40);
        QCOMPARE(w.size(),QSize(360,640));
        QCOMPARE(w.platforms->count(),9);
        QVERIFY(w.importButton->isVisible() && w.search->isVisible() && w.loginButton->isVisible());
        QVERIFY(w.nowPlaying->isHidden());
        QVERIFY(w.qualityButton->isVisible());
        snapshot(&w,"home");
        w.choose("lx");
        QVERIFY(!w.search->isEnabled() && !w.submitSearch->isEnabled());
        QCOMPARE(w.loginButton->text(),QString("添加音源"));
        snapshot(&w,"lx");
        w.choose("wy");
        QVERIFY(w.submitSearch->isEnabled());
        w.loginButton->click();
        QVERIFY(w.loginDialog);
        auto *picker=w.loginDialog->findChild<QComboBox *>();
        QVERIFY(picker);
        QCOMPARE(picker->currentData().toString(),QString("sms"));
        QTest::qWait(40);
        snapshot(w.loginDialog,"login");
        QVERIFY(w.loginDialog->width()<=360);
        w.loginDialog->reject();
        w.importButton->click();
        auto *dialog=w.findChild<QDialog *>("importDialog");
        QVERIFY(dialog);
        QTest::qWait(40);
        snapshot(dialog,"import");
        QVERIFY(dialog->width()<=360);
        dialog->reject();
        SpotifyLogin spotify(&w);
        spotify.open();
        QTest::qWait(40);
        snapshot(&spotify,"spotify");
        QVERIFY(spotify.width()<=360);
        spotify.reject();
        w.resize(320,520);
        QTest::qWait(40);
        QCOMPARE(w.width(),320);
        snapshot(&w,"narrow");
        w.resize(640,320);
        QTest::qWait(40);
        snapshot(&w,"landscape");
        QCOMPARE(w.height(),320);
    }
    void appConfirmation() {
        const auto link=QString("https://bodian-oia.kuwo.cn/bodian/download.html?pageName=login_pc&pt=3&id=test-123");
        auto target=AppConfirmation::parse("bd",link);
        QCOMPARE(target.package,QString("cn.wenyu.bodian"));
        QCOMPARE(target.url.scheme(),QString("bodian.kuwo.cn"));
        QCOMPARE(target.url.host(),QString("play"));
        for(const auto &url:{link+"&url=x",link+"&id=again",link+"#x",QString(link).replace("kuwo.cn","kuwo.cn.example"),
                              QString(link).replace("https:","http:"),QString(link).replace("login_pc","wrong")})
            QVERIFY(AppConfirmation::parse("bd",url).package.isEmpty());
        QVERIFY(AppConfirmation::parse("tx",link).package.isEmpty());
        QCOMPARE(AppConfirmation::parse("wy","https://music.163.com/login?codekey=sample").package,
                 QString("com.netease.cloudmusic"));
        QVERIFY(AppConfirmation::parse("wy","https://unknown@music.163.com/login?codekey=sample").package.isEmpty());
    }
    void touchChoices() {
        Window w;
        w.resize(360,640);
        w.show();
        QTest::qWait(40);
        QSignalSpy activated(w.platforms,&QComboBox::activated);
        QTest::mouseClick(w.platforms,Qt::LeftButton);
        QPointer<QDialog> sheet=w.findChild<QDialog *>("choiceDialog");
        QVERIFY(sheet && sheet->isVisible());
        auto *list=sheet->findChild<QListWidget *>("touchChoices");
        QVERIFY(list && list->count()==9);
        QTest::qWait(50);
        snapshot(sheet,"platforms");
        const int index=w.platforms->findData("wy");
        const auto rect=list->visualItemRect(list->item(index));
        QVERIFY(rect.height()>=42);
        QVERIFY(list->viewport()->rect().contains(rect.center()));
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,rect.center());
        QTRY_VERIFY(sheet.isNull());
        QCOMPARE(activated.size(),1);
        QCOMPARE(w.source,"wy");
        w.importButton->click();
        auto *d=w.findChild<QDialog *>("importDialog");
        QVERIFY(d);
        auto *mode=d->findChild<QComboBox *>("importMode");
        auto *target=d->findChild<QComboBox *>("importPlatform");
        QVERIFY(mode && target);
        QTest::mouseClick(mode,Qt::LeftButton);
        sheet=d->findChild<QDialog *>("choiceDialog");
        QVERIFY(sheet && sheet->isVisible());
        QTest::keyClick(sheet,Qt::Key_Escape);
        QTRY_VERIFY(sheet.isNull());
        QCOMPARE(mode->currentData().toString(),"link");
        QTest::mouseClick(target,Qt::LeftButton);
        sheet=d->findChild<QDialog *>("choiceDialog");
        QVERIFY(sheet && sheet->isVisible());
        list=sheet->findChild<QListWidget *>("touchChoices");
        QVERIFY(list && list->count()==8);
        QTest::qWait(40);
        const auto tx=list->visualItemRect(list->item(target->findData("tx")));
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,tx.center());
        QTRY_VERIFY(sheet.isNull());
        QCOMPARE(target->currentData().toString(),"tx");
        QVERIFY(d->isVisible());
        d->reject();
    }
    void appLogin_data() {
        QTest::addColumn<QString>("platform");
        for(const auto *id:{"bd","bili","wy","kg","kugou","tx"}) QTest::newRow(id)<<QString::fromLatin1(id);
    }
    void appLogin() {
        if(!qEnvironmentVariableIsSet("QINGYIN_LIVE")) QSKIP("Optional login initialization without credentials");
        QFETCH(QString,platform);
        Bridge bridge(this);
        Obj result;
        auto *job=bridge.request({{"op","login"},{"provider",platform},{"loginMethod",platform=="tx"?"qq":"qr"},
            {"device",QUuid::createUuid().toString(QUuid::Id128)}},[&](const Obj &v){result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),30000);
        bridge.abort(job);
        QVERIFY2(result["event"]=="qr",qPrintable(result.value("code").toString()));
        const auto bytes=QByteArray::fromBase64(result.value("image").toString().section(',',1).toLatin1());
        QVERIFY(!QImage::fromData(bytes).isNull());
        if(platform!="tx")
            QVERIFY(!AppConfirmation::parse(platform,result.value("confirmation").toString()).package.isEmpty());
    }
    void publicCatalog_data() {
        QTest::addColumn<QString>("platform");
        for(const auto *id:{"tx","wy","kg","kugou","kw","bd","mg","bili","playlist"})
            QTest::newRow(id)<<QString::fromLatin1(id);
    }
    void publicCatalog() {
        if(!qEnvironmentVariableIsSet("QINGYIN_LIVE")) QSKIP("Optional live catalog test");
        QFETCH(QString,platform);
        Bridge bridge(this);
        Obj result;
        Obj q{{"op","search"},{"provider",platform},{"device",QUuid::createUuid().toString(QUuid::Id128)},{"query","海阔天空"}};
        if(platform=="playlist") {
            q.remove("query");
            q["op"]="tracks";q["provider"]="wy";
            q["item"]=Obj{{"id","19723756"},{"publicList",true},{"kind","playlist"},{"provider","wy"}};
        }
        bridge.request(q,[&](const Obj &v){result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),40000);
        QVERIFY2(result["ok"].toBool(),qPrintable(result.value("code").toString()));
        QVERIFY(!result["items"].toArray().isEmpty());
    }
    void cancel() {
        Bridge bridge(this);
        bool called=false;
        auto *job=bridge.request({{"op","lx-info"},{"provider","lx"},{"script","for(;;) {}"}},[&](const Obj &){called=true;});
        QTest::qWait(170);
        bridge.abort(job);
        QVERIFY(!job);
        QTRY_VERIFY_WITH_TIMEOUT(bridge.children().isEmpty(),3000);
        QVERIFY(!called);
    }
    void spotifyDenied() {
        Bridge bridge(this);
        Obj event,result;
        auto *job=bridge.request({{"op","spotify-login"},{"provider","spotify"},{"clientId",QString(32,'a')}},
            [&](const Obj &v){if(v.contains("event")) event=v;else result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!event.isEmpty() || !result.isEmpty(),6000);
        QVERIFY2(!event.isEmpty(),qPrintable(result.value("code").toString()));
        const auto query=QUrlQuery(QUrl(event["url"].toString()));
        const auto state=query.queryItemValue("state");
        QCOMPARE(state.size(),43);
        const auto port=QUrl(query.queryItemValue("redirect_uri",QUrl::FullyDecoded)).port();
        QVERIFY(port>=1024);
        auto deny=[port](QString s) {
            QTcpSocket client;
            client.connectToHost(QHostAddress::LocalHost,port);
            if(!client.waitForConnected(2000)) return 0;
            client.write("GET /callback?state="+s.toLatin1()+"&error=access_denied HTTP/1.1\r\nHost: 127.0.0.1:"+
                         QByteArray::number(port)+"\r\n\r\n");
            if(!client.waitForReadyRead(2000)) return 0;
            return client.readAll().split(' ').value(1).toInt();
        };
        QCOMPARE(deny("wrong"),400);
        QCOMPARE(deny(state),200);
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),5000);
        QCOMPARE(result["code"].toString(),QString("spotify-denied"));
        Q_UNUSED(job)
    }
    void provider() {
        Bridge bridge(this);
        Obj result;
        bridge.request({{"op","playlist-input"},{"format","link"},{"input","https://music.163.com/#/playlist?id=42"}},
                       [&](const Obj &v){result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),10000);
        QCOMPARE(result["item"].toObject()["id"].toString(),QString("42"));
    }
    void importDialog() {
        Window w;
        w.resize(360,640);
        w.show();
        w.importButton->click();
        auto *d=w.findChild<QDialog *>("importDialog");
        QVERIFY(d);
        auto *input=d->findChild<QPlainTextEdit *>("importInput");
        auto *target=d->findChild<QComboBox *>("importPlatform");
        auto *start=d->findChild<QPushButton *>("primary");
        auto *status=d->findChild<QLabel *>("importStatus");
        auto *rows=d->findChild<QListWidget *>("importPreview");
        QVERIFY(input && target && start && status && rows);
        target->setCurrentIndex(target->findData("tx"));
        input->setPlainText("https://example.org/playlist/42");
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(),5000);
        QVERIFY2(status->text().contains("分享链接"),qPrintable(status->text()));
        QCOMPARE(rows->count(),0);
        if(!qEnvironmentVariableIsSet("QINGYIN_LIVE")) return;
        input->setPlainText("https://music.163.com/playlist?id=19723756");
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled() || (rows->count() && !rows->item(0)->text().contains("等待匹配")),90000);
        QVERIFY2(rows->count()>0,qPrintable(status->text()));
        QVERIFY2(!rows->item(0)->text().contains("等待匹配"),qPrintable(status->text()));
        if(!start->isEnabled()) d->reject();
        QTest::qWait(40);
        snapshot(d,"match");
        d->reject();
    }
    void offlineScript() {
        Bridge bridge(this);
        Obj result;
        const auto source=QString(R"JS(
            if(typeof process!=='undefined' || typeof __native!=='undefined' || typeof fetch!=='undefined') throw Error();
            lx.on('request',()=>null);
            lx.send('inited',{sources:{tx:{actions:['musicUrl'],qualitys:['128k']}}});
        )JS");
        bridge.request({{"op","lx-info"},{"provider","lx"},{"script",source}},[&](const Obj &v){result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),10000);
        QVERIFY(result["abilities"].toObject().contains("tx"));
    }
};
int main(int argc,char **argv) {
    QTemporaryDir dir;
    if(!dir.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME",dir.path().toUtf8());
    qputenv("XDG_DATA_HOME",dir.path().toUtf8());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    app.setStyle("Fusion");
    app.setOrganizationName("qingyin");app.setApplicationName("embedded-tests");
    EmbeddedTests tests;
    return QTest::qExec(&tests,argc,argv);
}
#include "embedded.moc"
