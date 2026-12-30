#include "window.hpp"
#include "lyrics.hpp"
#include "tvfiles.hpp"
#include <QDir>
#include <QFileDialog>
#include "phone.hpp"
#include <QStandardPaths>
#include "appconfirmation.hpp"
#include "spotify.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QTest>
#include <QScrollArea>
#include <QStackedWidget>
#include <QScrollBar>
#include <QSpinBox>
#include <QSignalSpy>
#include <QMenu>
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
    void remoteHeader() {
        Window w;
        w.enableTelevision();
        w.resize(960,540);
        w.show();
        QTRY_VERIFY(w.platforms->hasFocus());
        QVERIFY(w.windowTitle()=="轻音");
        QTRY_VERIFY(w.platforms->findChild<QWidget *>("remoteOutline"));
        snapshot(&w,"tv-home");
        QTest::keyClick(w.platforms,Qt::Key_Right);
        QVERIFY(w.loginButton->hasFocus());
        QTest::keyClick(w.loginButton,Qt::Key_Right);
        QVERIFY(w.menuButton->hasFocus());
        QTest::keyClick(w.menuButton,Qt::Key_Right);
        QVERIFY(w.search->hasFocus());
        QTest::keyClick(w.search,Qt::Key_Right);
        QVERIFY(w.submitSearch->hasFocus());
        QTest::keyClick(w.submitSearch,Qt::Key_Down);
        QVERIFY(w.importButton->hasFocus());
        QTest::keyClick(w.importButton,Qt::Key_Select);
        QPointer<QDialog> dialog=w.findChild<QDialog *>("importDialog");
        QTRY_VERIFY(dialog && dialog->isActiveWindow());
        auto *mode=dialog->findChild<QComboBox *>("importMode");
        QTRY_VERIFY(mode->hasFocus());
        QTest::keyClick(mode,Qt::Key_Select);
        QPointer<QDialog> sheet=dialog->findChild<QDialog *>("choiceDialog");
        QTRY_VERIFY(sheet && sheet->isActiveWindow());
        auto *list=sheet->findChild<QListWidget *>("touchChoices");
        QVERIFY(list && list->hasFocus());
        QTest::keyClick(list,Qt::Key_Down);
        QCOMPARE(list->currentRow(),1);
        QTest::keyClick(list,Qt::Key_Back);
        QTRY_VERIFY(sheet.isNull());
        QCOMPARE(mode->currentData().toString(),"link");
        QVERIFY(dialog && dialog->isVisible());
        QTRY_COMPARE(qApp->activeModalWidget(),dialog.data());
        QTest::keyClick(dialog,Qt::Key_Back);
        QTRY_VERIFY(dialog.isNull());
        QTRY_VERIFY(!qApp->activeModalWidget());
        QVERIFY(w.isVisible());
    }
    void remotePlatform() {
        Window w;
        w.enableTelevision();
        w.resize(960,540);
        w.show();
        QTRY_VERIFY(w.platforms->hasFocus());
        const auto before=w.platforms->currentIndex();
        QSignalSpy changed(w.platforms,&QComboBox::activated);
        QTest::keyClick(w.platforms,Qt::Key_Select);
        QPointer<QDialog> sheet=w.findChild<QDialog *>("choiceDialog");
        QTRY_VERIFY(sheet && sheet->isActiveWindow());
        auto *list=sheet->findChild<QListWidget *>("touchChoices");
        QTRY_VERIFY(list && list->hasFocus());
        QTest::keyClick(list,Qt::Key_Down);
        QCOMPARE(list->currentRow(),before+1);
        QCOMPARE(changed.size(),0);
        QCOMPARE(w.platforms->currentIndex(),before);
        snapshot(sheet,"tv-platform");
        QTest::keyClick(list,Qt::Key_Select);
        QTRY_VERIFY(sheet.isNull());
        QCOMPARE(changed.size(),1);
        QCOMPARE(w.platforms->currentIndex(),before+1);
        QCOMPARE(w.source,w.platforms->currentData().toString());
        w.choose("lx");
        w.menuButton->setFocus();
        QTest::keyClick(w.menuButton,Qt::Key_Right);
        QVERIFY(!w.search->hasFocus() && !w.submitSearch->hasFocus());
        QVERIFY(w.loginButton->isVisible());
    }
    void publicBodianImport() {
        Window w;
        w.resize(360,640);
        w.show();
        w.choose("bd");
        QCOMPARE(w.cta->text(),"浏览公开歌单");
        QCOMPARE(w.importButton->text(),"导入公开歌单");
        QCOMPARE(w.loginButton->text(),"登录");
        QVERIFY(w.search->isEnabled());
        QTRY_VERIFY(w.cta->width()>=w.cta->sizeHint().width());
        QTRY_VERIFY(w.emptyInfo->height()>=w.emptyInfo->heightForWidth(w.emptyInfo->width()));
        snapshot(&w,"bd-public");
        w.importButton->click();
        QPointer<QDialog> dialog=w.findChild<QDialog *>("importDialog");
        QTRY_VERIFY(dialog && dialog->isVisible());
        QCOMPARE(dialog->findChild<QComboBox *>("importPlatform")->currentData().toString(),"tx");
        QCOMPARE(dialog->findChild<QComboBox *>("importMode")->currentData().toString(),"link");
        QVERIFY(w.accounts.isEmpty());
        QVERIFY(!w.loginJob && !w.listJob);
        dialog->reject();
    }
    void publicBodianCatalog() {
        Window w;
        w.resize(360,640);
        w.show();
        w.choose("bd");
        const Obj item{{"id","42"},{"provider","bd"},{"kind","playlist"},{"source",4},{"publicList",true},{"title","公开歌单"}};
        Page p;
        p.op="tracks";p.provider="bd";p.item=item;
        p.rows={Obj{{"id","3"},{"title","测试"},{"provider","bd"}}};
        w.navigate(p);
        const auto anon=w.pageArgs(w.page,0);
        QVERIFY(!anon.contains("auth"));
        QCOMPARE(anon["device"].toString().size(),32);
        w.accounts["bd"]=Obj{{"session",Obj{{"uid","4"}}}};
        const auto next=w.pageArgs(w.page,50);
        QVERIFY(!next.contains("auth"));
        QCOMPARE(next["device"],anon["device"]);
        QVERIFY(next["device"]!=w.deviceId("bd"));
        QVERIFY(next["item"].toObject()["publicList"].toBool());
        QCOMPARE(next["offset"].toInt(),50);
        w.accounts.clear();
        w.goBack();
        if(!qEnvironmentVariableIsSet("QINGYIN_LIVE")) return;
        w.cta->click();
        QCOMPARE(w.page.op,"discover");
        QTRY_VERIFY_WITH_TIMEOUT(!w.listJob,40000);
        QVERIFY(!w.page.rows.isEmpty());
        QVERIFY(w.page.rows.first()["publicList"].toBool());
        QVERIFY(w.pageArgs(w.page,0).value("auth").isUndefined());
        snapshot(&w,"bd-playlists");
        w.activate(0);
        QTRY_VERIFY_WITH_TIMEOUT(!w.listJob,40000);
        QCOMPARE(w.page.op,"tracks");
        QVERIFY(!w.page.rows.isEmpty());
        QVERIFY(!w.loginJob && w.accounts.isEmpty());
        w.importButton->click();
        auto *dialog=w.findChild<QDialog *>("importDialog");
        QVERIFY(dialog);
        QCOMPARE(dialog->findChild<QComboBox *>("importMode")->currentData().toString(),"current");
        QCOMPARE(dialog->findChild<QComboBox *>("importPlatform")->currentData().toString(),"tx");
        dialog->reject();
    }
    void remoteSearchResults() {
        Window w;
        w.enableTelevision();
        w.resize(960,540);
        w.show();
        QTRY_VERIFY(w.platforms->hasFocus());
        Page results;
        results.provider="kg";
        results.op="search";
        results.title="搜索结果";
        results.rows={Obj{{"title","测试结果"},{"provider","kg"},{"id","1"}}};
        w.submitSearch->setFocus();
        w.navigate(results);
        QTRY_VERIFY(w.list->hasFocus());
        QCOMPARE(w.list->currentRow(),0);
        auto *outline=w.list->viewport()->findChild<QWidget *>("remoteOutline");
        QTRY_VERIFY(outline && outline->isVisible() && !outline->geometry().isEmpty());
        w.menuButton->setFocus();
        w.render(true);
        QVERIFY(w.menuButton->hasFocus());
    }
    void remoteCatalog() {
        Window w;
        w.enableTelevision();
        w.resize(960,540);
        w.show();
        QTRY_VERIFY(w.platforms->hasFocus());
        Page p;
        p.provider=p.op="local";
        p.title="本地音乐";
        for(int i=0;i<20;++i)
            p.rows.append({{"id",QString::number(i)},{"provider","local"},{"title",QString("测试曲目 %1").arg(i+1)},
                           {"artist","K-on"},{"seconds",65}});
        w.navigate(p);
        w.list->setFocus();
        w.list->setCurrentRow(0);
        for(int i=0;i<12;++i) QTest::keyClick(w.list,Qt::Key_Down);
        QCOMPARE(w.list->currentRow(),12);
        QVERIFY(w.list->viewport()->rect().contains(w.list->visualItemRect(w.list->currentItem()).center()));
        QVERIFY(w.queue.rows.isEmpty());
        snapshot(&w,"tv-catalog");
        QTimer::singleShot(30,&w,[&w]{
            if(auto *menu=w.findChild<QMenu *>()) {
                if(menu->isVisible()) {
                    QTest::keyClick(menu,Qt::Key_Down);
                    QTest::keyClick(menu,Qt::Key_Select);
                    if(menu->isVisible()) menu->close();
                }
            }
        });
        QTest::keyClick(w.list,Qt::Key_Right);
        QCOMPARE(w.queue.rows.size(),1);
        QCOMPARE(w.queue.rows.first()["id"].toString(),"12");
        QTest::keyClick(w.list,Qt::Key_Left);
        QVERIFY(w.play->hasFocus());
        QTest::keyClick(w.play,Qt::Key_Right);
        QVERIFY(w.next->hasFocus());
        QTest::keyClick(w.next,Qt::Key_Right);
        QVERIFY(w.queueButton->hasFocus());
        QTest::keyClick(w.queueButton,Qt::Key_Select);
        QVERIFY(w.queueView);
        QTest::keyClick(w.queueButton,Qt::Key_Back);
        QVERIFY(!w.queueView);
        QCOMPARE(w.list->count(),20);
        w.track=0;
        w.updatePlayer();
        w.nowPlaying->setFocus();
        QTest::keyClick(w.nowPlaying,Qt::Key_Select);
        QVERIFY(w.nowPlaying->isChecked());
        w.lyricsPage->setLyrics("[00:00]第一行\n[00:10]第二行\n[00:20]第三行",0);
        bool remoteHint=false;
        for(auto label:w.lyricsPage->findChildren<QLabel *>())
            if(label->text().contains("确定定位")) remoteHint=true;
        QVERIFY(remoteHint);
        auto *lines=w.lyricsPage->findChild<QListWidget *>("lyricLines");
        QSignalSpy seek(w.lyricsPage,&LyricsPage::seekRequested);
        QTRY_VERIFY(lines->hasFocus());
        QCOMPARE(lines->currentRow(),0);
        w.lyricsPage->sync(11000);
        QCOMPARE(lines->currentRow(),1);
        w.lyricsPage->sync(0);
        QCOMPARE(lines->currentRow(),0);
        QTest::keyClick(lines,Qt::Key_Down);
        QCOMPARE(lines->currentRow(),1);
        w.lyricsPage->sync(21000);
        QCOMPARE(lines->currentRow(),1);
        QTest::keyClick(lines,Qt::Key_Select);
        QCOMPARE(seek.size(),1);
        QCOMPARE(seek.first().first().toLongLong(),10000LL);
        QTest::keyClick(lines,Qt::Key_Back);
        QVERIFY(!w.nowPlaying->isChecked());
        QVERIFY(w.list->isVisible());
    }
    void televisionFiles() {
        const auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const QDir music(root+"/Music");
        QVERIFY(QDir().mkpath(music.path()));
        auto put=[](QString path,QByteArray data){
            QFile f(path);
            return f.open(QIODevice::WriteOnly|QIODevice::NewOnly) && f.write(data)==data.size();
        };
        QVERIFY(put(music.filePath("sample.WAV"),"test"));
        QVERIFY(put(music.filePath("sample.lrc"),"[00:00]test"));
        QVERIFY(put(music.filePath("list.txt"),"one - artist"));
        QVERIFY(put(music.filePath("local.js"),"test"));
        QVERIFY(put(root+"/outside.wav","outside"));
        QVERIFY(QFile::link(root+"/outside.wav",music.filePath("linked.wav")));
        QCOMPARE(TvFiles::paths({"*.wav"}),QStringList{music.filePath("sample.WAV")});
        Window w;
        w.enableTelevision();
        w.resize(960,540);
        w.show();
        QTRY_VERIFY(w.platforms->hasFocus());
        w.openTelevisionMusic();
        QCOMPARE(w.list->count(),1);
        QCOMPARE(w.page.rows.first()["title"].toString(),"sample");
        QCOMPARE(w.track,-1);
        QVERIFY(w.list->hasFocus());
        QString chosen;
        TvFiles::choose(&w,"清单",{"*.txt"},[&](const QString &path){chosen=path;});
        QTRY_VERIFY(qApp->activeModalWidget());
        auto *files=qApp->activeModalWidget()->findChild<QListWidget *>("touchChoices");
        QTRY_VERIFY(files && files->hasFocus());
        QTest::keyClick(files,Qt::Key_Enter);
        QCOMPARE(chosen,music.filePath("list.txt"));
        QTRY_VERIFY(!qApp->activeModalWidget());
        TvFiles::choose(&w,"音源",{"*.js"},[&](const QString &path){chosen=path;});
        QTRY_VERIFY(qApp->activeModalWidget());
        QTest::keyClick(qApp->activeModalWidget(),Qt::Key_Back);
        QTRY_VERIFY(!qApp->activeModalWidget());
        QCOMPARE(chosen,music.filePath("list.txt"));
    }
    void fingerScroll() {
        Window w;
        w.resize(360,640);
        w.show();
        Page p;
        p.provider=p.op="local";
        for(int i=0;i<60;++i)
            p.rows.append({{"provider","local"},{"id",QString::number(i)},{"title",QString("曲目 %1").arg(i)}});
        w.navigate(p);
        auto *v=w.list->viewport();
        auto *bar=w.list->verticalScrollBar();
        QTRY_VERIFY(v->isVisible() && bar->maximum()>300);
        auto *device=QTest::createTouchDevice();
        const QPoint start(80,130),delta(0,64);
        auto touch=QTest::touchEvent(v,device,false);
        touch.press(0,start,v).commit();
        touch.move(0,start-delta,v).commit();
        touch.release(0,start-delta,v).commit();
        QTRY_COMPARE(bar->value(),64);
        QTest::qWait(200);
        QCOMPARE(bar->value(),64);
        QVERIFY(w.queue.rows.isEmpty());
        for(const int x:{15,85,v->width()-10}) {
            bar->setValue(0);
            const QPoint point(x,75);
            touch.press(0,point,v).commit();
            touch.move(0,point+delta,v).commit();
            touch.release(0,point,v).commit();
            QCOMPARE(bar->value(),0);
            QVERIFY(w.queue.rows.isEmpty());
            QTest::mousePress(v,Qt::LeftButton,{},point);
            QTest::mouseMove(v,point-delta);
            QTest::mouseRelease(v,Qt::LeftButton,{},point-delta);
            QCOMPARE(bar->value(),64);
            QVERIFY(w.queue.rows.isEmpty());
        }
        bar->setValue(0);
        const QPoint add(v->width()-16,24);
        touch.press(0,add,v).commit();
        QVERIFY(w.queue.rows.isEmpty());
        touch.release(0,add,v).commit();
        QCOMPARE(w.queue.rows.size(),1);
        QCOMPARE(w.track,-1);
        touch.press(0,start,v).commit();
        QCOMPARE(w.track,-1);
        touch.release(0,start,v).commit();
        QCOMPARE(w.track,2);
        w.stop();
    }
    void lyricsTouch() {
        LyricsPage page;
        page.resize(340,560);
        page.show();
        QString lrc;
        for(int i=0;i<50;++i) lrc+=QString("[00:%1]测试歌词\n").arg(i,2,10,QChar('0'));
        page.setLyrics(lrc,0);
        auto *list=page.findChild<QListWidget *>("lyricLines");
        auto *view=list->viewport();
        QTRY_VERIFY(list->verticalScrollBar()->maximum()>100);
        QSignalSpy seek(&page,&LyricsPage::seekRequested);
        auto *device=QTest::createTouchDevice();
        auto touch=QTest::touchEvent(view,device,false);
        const QPoint point(110,150);
        touch.press(0,point,view).commit();
        touch.move(0,point-QPoint(0,60),view).commit();
        touch.release(0,point-QPoint(0,60),view).commit();
        QCOMPARE(seek.size(),0);
        const auto row=list->visualItemRect(list->item(6)).center();
        touch.press(0,row,view).commit();
        touch.release(0,row,view).commit();
        QCOMPARE(seek.size(),1);
        QCOMPARE(seek.at(0).at(0).toLongLong(),6000);
    }
    void mobileOfflineMenu() {
        Window w;
        w.resize(360,640);
        w.show();
        bool download=false,cache=false;
        auto inspect=[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!menu) return;
            for(auto *action:menu->actions()) {
                download|=action->text().startsWith("下载");
                cache|=action->text().startsWith("缓存") && action->text().contains("歌曲");
            }
            menu->close();
        };
        w.menuButton->click();
        QTRY_VERIFY(w.settingsPage && w.settingsPage->isVisible());
        QCOMPARE(w.pages->currentWidget(),w.settingsPage);
        QVERIFY(!QApplication::activePopupWidget());
        for(auto *action:w.settingsPage->findChildren<QPushButton *>()) {
            download|=action->text().startsWith("下载");
            cache|=action->text().contains("缓存歌曲");
        }
        QVERIFY(download && !cache);
        snapshot(&w,"settings-page");
        auto *limit=w.settingsPage->findChild<QSpinBox *>();
        QVERIFY(limit);
        limit->setValue(32);
        for(auto *button:w.settingsPage->findChildren<QPushButton *>())
            if(button->text()=="保存") button->click();
        QCOMPARE(w.cacheLimit(),32);
        QTest::keyClick(&w,Qt::Key_Back);
        QVERIFY(!w.settingsPage);
        QCOMPARE(w.pages->currentIndex(),0);
        download=cache=false;
        Page page;
        page.provider="kg";page.op="local";
        page.rows.append({{"id","1"},{"provider","kg"},{"title","测试歌曲"}});
        w.navigate(page);
        QTRY_COMPARE(w.list->count(),1);
        QTimer::singleShot(25,&w,inspect);
        emit w.list->customContextMenuRequested(w.list->visualItemRect(w.list->item(0)).center());
        QVERIFY(download && !cache);
    }
    void mobileConfigRoundTrip() {
        Window w;
        w.resize(360,640);w.show();
        w.settings.setValue("activeSource","excluded");
        w.quality="lossless";w.setMode(2);w.setCacheLimit(64);
        w.phoneSettings();
        auto *dialog=w.findChild<QDialog *>("syncDialog");
        QVERIFY(dialog);
        auto *close=dialog->findChild<QPushButton *>("dismiss");
        QVERIFY(close);
        const auto origin=close->mapTo(dialog,QPoint());
        auto press=[dialog](const QString &label){
            for(auto *b:dialog->findChildren<QPushButton *>())
                if(b->text()==label && b->isVisible() && b->isEnabled()) {b->click();return;}
            QFAIL("Unavailable action");
        };
        QTemporaryDir dir;
        const auto path=dir.filePath("settings.json");
        auto choose=[&](const QString &label){
            press(label);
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
        QCOMPARE(file.readAll(),Phone::encode("lossless",2,64));
        file.close();
        w.quality="high";w.setMode(3);w.setCacheLimit(0);
        choose("导入配置");
        QCOMPARE(close->text(),"取消");
        QCOMPARE(close->mapTo(dialog,QPoint()),origin);
        close->click();
        QCOMPARE(w.mode(),3);
        QCOMPARE(w.cacheLimit(),0);
        QCOMPARE(close->text(),"关闭");
        QCOMPARE(close->mapTo(dialog,QPoint()),origin);
        choose("导入配置");
        press("确认应用");
        QCOMPARE(w.mode(),2);
        QCOMPARE(w.quality,"lossless");
        QCOMPARE(w.cacheLimit(),64);
        QCOMPARE(w.settings.value("activeSource").toString(),"excluded");
        close->click();
    }
    void phoneConfirmCancel() {
        Window w;
        w.resize(360,640);w.show();
        bool found=false;
        QTimer::singleShot(20,&w,[&]{
            auto *box=QApplication::activeModalWidget();
            if(!box) return;
            auto *cancel=box->findChild<QPushButton *>("dismiss");
            if(!cancel) {box->close();return;}
            const auto point=cancel->mapTo(box,QPoint());
            found=point.x()>box->width()/2 && point.y()<20 && cancel->text()=="取消";
            cancel->click();
        });
        QVERIFY(!confirmAction(&w,"开启缓存","确认开启缓存？","开启缓存"));
        QVERIFY(found);
    }
    void mobileSettings() {
        Window w;
        w.resize(320,520);
        w.show();
        w.choose("kw");
        QCOMPARE(w.emptyAction,"site");
        w.phoneSettings();
        QPointer<QDialog> d=w.findChild<QDialog *>("syncDialog");
        QTRY_VERIFY(d && d->isVisible());
        auto *close=d->findChild<QPushButton *>("dismiss");
        auto *spin=d->findChild<QSpinBox *>();
        QVERIFY(close && spin);
        auto *body=d->findChild<QWidget *>("dialogBody");
        QVERIFY(body && body->width()<=d->width());
        snapshot(d,"cache-settings");
        const auto pos=close->mapTo(d,QPoint());
        QVERIFY(pos.x()>d->width()/2 && pos.y()<20);
        auto *scroll=d->findChild<QScrollArea *>();
        scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
        QCOMPARE(pos,close->mapTo(d,QPoint()));
        spin->setValue(384);
        for(auto *button:d->findChildren<QPushButton *>()) if(button->text()=="保存") button->click();
        QCOMPARE(w.cacheLimit(),384);
        close->click();
        QTRY_VERIFY(!d);
        w.choose("lx");
        w.loginButton->click();
        QTRY_VERIFY(w.sourceManager);
        QVERIFY(w.sourceManager->findChild<QPushButton *>("dismiss"));
        QVERIFY(!w.sourceManager->findChild<QComboBox *>("offlineRights"));
        snapshot(w.sourceManager,"offline-source");
        bool link=false;
        for(auto *button:w.sourceManager->findChildren<QPushButton *>()) link|=button->text().contains("链接导入");
        QVERIFY(link);
        w.sourceManager->reject();
    }
    void touchSheetLifecycle() {
        Window w;
        w.resize(360,640);
        w.show();
        for(int i=0;i<12;++i) {
            w.choose(i%2?"lx":"wy");
            auto *button=w.loginButton;
            QTest::mouseClick(button,Qt::LeftButton);
            QPointer<QDialog> page=i%2?w.sourceManager:w.loginDialog;
            QVERIFY(page && page->isVisible() && !page->isWindow());
            QVERIFY(!button->isEnabled());
            if(i%2) {
                w.sourceDialog();
                QCOMPARE(w.sourceManager,page);
            } else {
                auto *picker=page->findChild<QComboBox *>();
                QVERIFY(picker && picker->isVisible() && picker->isEnabled());
                QTest::mouseClick(picker,Qt::LeftButton);
                QPointer<QDialog> sheet=w.findChild<QDialog *>("choiceDialog");
                QVERIFY(sheet && !sheet->isWindow());
                QVERIFY(!page->isEnabled());
                w.resize(640,360);
                QCOMPARE(sheet->geometry(),w.rect());
                QTest::keyClick(sheet,Qt::Key_Back);
                QTRY_VERIFY(!sheet);
                QVERIFY(page && page->isEnabled() && page->isVisible());
            }
            w.resize(360,640);
            QCOMPARE(page->geometry(),w.rect());
            QTest::keyClick(page,Qt::Key_Back);
            QTRY_VERIFY(!page);
            QVERIFY(button->isEnabled() && !w.sourceJob && !w.loginJob);
        }
    }
    void repeatedLogin() {
        Window w;
        w.resize(360,640);
        w.show();
        for(int i=0;i<12;++i) {
            w.choose(i%2?"kg":(i%4?"kugou":"wy"));
            w.settings.setValue(w.source+"/method","sms");
            w.loginButton->click();
            QPointer<QDialog> dialog=w.loginDialog;
            QVERIFY(dialog && dialog->isVisible() && !dialog->isWindow());
            auto *picker=dialog->findChild<QComboBox *>();
            QVERIFY(picker);
            if(w.source=="kg") {
                QCOMPARE(picker->currentData().toString(),QString("qr"));
                QCOMPARE(picker->findData("sms"),-1);
                QVERIFY(picker->findData("qq")>=0);
                QVERIFY(picker->findData("kg-wechat")>=0);
                picker->setCurrentIndex(picker->findData("kg-wechat"));
                QVERIFY(w.loginJob);
            } else QCOMPARE(picker->currentData().toString(),QString("sms"));
            QCOMPARE(dialog->geometry(),w.rect());
            w.resize(i%2?360:640,i%2?640:360);
            QCOMPARE(dialog->geometry(),w.rect());
            QTest::keyClick(dialog,Qt::Key_Back);
            QTRY_VERIFY(!dialog && !w.loginDialog && !w.loginJob);
            QVERIFY(w.loginButton->isEnabled() && w.accounts.isEmpty());
        }
    }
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
    void kugouTargets() {
        const QString base="https://h5.kugou.com/apps/loginQRCode/html/index.html?qrcode=sample";
        for(const auto &id:QStringList{"kg","kugou"}) {
            const auto expected=id=="kg"?"com.kugou.android.lite":"com.kugou.android";
            QCOMPARE(AppConfirmation::clientPackage(id),QString(expected));
            const auto route=AppConfirmation::parse(id,base);
            QCOMPARE(route.package,QString(expected));
            QCOMPARE(route.url,QUrl(base));
            for(const auto &bad:QStringList{base+"&qrcode=other",base+"#x",base+"&callback=x",
                   QString(base).replace("https:","http:"),QString(base).replace("h5.","@h5."),
                   QString(base).replace(".com/",".com.example/")})
                QVERIFY(AppConfirmation::parse(id,bad).package.isEmpty());
        }
        QVERIFY(AppConfirmation::parse("bd",base).package.isEmpty());
        QVERIFY(AppConfirmation::clientPackage("lx").isEmpty());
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
        QVERIFY(sheet && !sheet->isWindow() && !w.platforms->isEnabled());
        QCOMPARE(sheet->geometry(),w.rect());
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
        if(result.contains("event")) bridge.abort(job);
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
        if(qEnvironmentVariableIsSet("QINGYIN_CHECK_ART")) {
            Covers covers(this);
            QList<Obj> items;
            for(const auto &value:result["items"].toArray()) {
                const auto item=value.toObject();
                if(!Covers::address(item).isEmpty()) items.append(item);
                if(items.size()==3) break;
            }
            QVERIFY2(!items.isEmpty(),"No safe artwork in catalog results");
            auto loaded=[&]{
                for(const auto &item:std::as_const(items)) if(!covers.image(item).isNull()) return true;
                return false;
            };
            QTRY_VERIFY_WITH_TIMEOUT(loaded(),10000);
        }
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
            lx.send('inited',{sources:{tx:{actions:['musicUrl','downloadUrl'],qualitys:['128k']}}});
        )JS");
        bridge.request({{"op","lx-info"},{"provider","lx"},{"script",source}},[&](const Obj &v){result=v;});
        QTRY_VERIFY_WITH_TIMEOUT(!result.isEmpty(),10000);
        QVERIFY(result["abilities"].toObject().contains("tx"));
        QVERIFY(result["downloads"].toArray().contains("tx"));
        QVERIFY(result["caches"].toArray().contains("tx"));
    }
};
int main(int argc,char **argv) {
    QTemporaryDir dir;
    if(!dir.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME",dir.path().toUtf8());
    qputenv("XDG_CACHE_HOME",dir.path().toUtf8());
    qputenv("XDG_DATA_HOME",dir.path().toUtf8());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    app.setStyle("Fusion");
    app.setOrganizationName("qingyin");app.setApplicationName("embedded-tests");
    EmbeddedTests tests;
    return QTest::qExec(&tests,argc,argv);
}
#include "embedded.moc"
