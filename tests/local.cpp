#include "window.hpp"
#include "lyrics.hpp"
#include <QApplication>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QMenu>
#include <QDataStream>
#include <QFileDialog>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

namespace {
void silentFile(const QString &path) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QDataStream stream(&f);
    stream.setByteOrder(QDataStream::LittleEndian);
    const quint32 length=16000*60;
    stream.writeRawData("RIFF",4);
    stream << quint32(36+length);
    stream.writeRawData("WAVEfmt ",8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(8000)
           << quint32(16000) << quint16(2) << quint16(16);
    stream.writeRawData("data",4);
    stream << length;
    QCOMPARE(f.write(QByteArray(length,0)),length);
}
void write(const QString &path,const QByteArray &data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data),data.size());
}
void snapshot(QWidget &w,QString name) {
    const auto path=qEnvironmentVariable("QINGYIN_SNAPSHOTS");
    if(path.isEmpty()) return;
    QCoreApplication::processEvents();
    QVERIFY(w.grab().save(path+"/"+name+".png"));
}
}

class LocalTests final : public QObject {
    Q_OBJECT
private slots:
    void parse() {
        const auto parsed=parseLyrics("\xef\xbb\xbf[ar:测试]\r\n[01:02.5][00:05.004]  第一行 \n"
            "[00:00.10]第二行\n[00:05.004]同步文本\n[offset:+100]\n[00:12]\n");
        QCOMPARE(parsed.size(),3);
        QCOMPARE(parsed.at(0).time,0);
        QCOMPARE(parsed.at(1).time,4904);
        QCOMPARE(parsed.at(1).text,"第一行\n同步文本");
        QCOMPARE(parsed.at(2).time,62400);
        const auto negative=parseLyrics("[offset:-20]\n[1:03]文字");
        QCOMPARE(negative.size(),1);
        QCOMPARE(negative.first().time,63020);
        const auto plain=parseLyrics("[ti:样例]\r文本一\r文本二");
        QCOMPARE(plain.size(),2);
        QCOMPARE(plain.first().time,-1);
        QVERIFY(parseLyrics("[ti:样例]\n[00:30.10]").isEmpty());
        QVERIFY(parseLyrics(QString(262145,'X')).isEmpty());
        QVERIFY(parseLyrics(QString(4097,'X')).isEmpty());
        QVERIFY(parseLyrics(QString("test")+QChar::Null+"other").isEmpty());
        QVERIFY(parseLyrics(QString("x\n").repeated(4097)).isEmpty());
        QVERIFY(parseLyrics(QString("[00:01]").repeated(300)+QString(1200,'x')).isEmpty());
    }
    void mobileTransport() {
        QTemporaryDir dir;
        const auto a=dir.filePath("silent.wav"),b=dir.filePath("second.wav");
        silentFile(a);silentFile(b);
        Window w;
        w.remoteControl("play");
        QCOMPARE(w.sessionStatus(),"Stopped");
        QVERIFY(w.openFiles({a,b}));
        QTRY_VERIFY(w.canSeek() && w.sessionStatus()=="Playing");
        auto *decoder=w.media;
        w.remoteControl("pause");
        w.remoteControl("pause");
        QTRY_COMPARE(w.sessionStatus(),"Paused");
        w.remoteControl("seek",12000);
        QTRY_VERIFY(qAbs(w.position()-12000)<500);
        w.remoteControl("play");
        w.remoteControl("play");
        QTRY_COMPARE(w.sessionStatus(),"Playing");
        QCOMPARE(w.media,decoder);
        QTRY_VERIFY(w.position()>12100);
        w.remoteControl("pause");
        w.remoteControl("next");
        QTRY_COMPARE(w.sessionStatus(),"Paused");
        QCOMPARE(w.track,1);
        w.remoteControl("previous");
        QTRY_COMPARE(w.sessionStatus(),"Paused");
        QCOMPARE(w.track,0);
        w.advanceAfterLoad=QMediaPlayer::PlayingState;
        QCOMPARE(w.sessionStatus(),"Buffering");
        w.remoteControl("pause");
        QCOMPARE(w.sessionStatus(),"Paused");
        w.remoteControl("play");
        QCOMPARE(w.sessionStatus(),"Buffering");
        w.remoteControl("stop");
        w.remoteControl("play");
        QCOMPARE(w.sessionStatus(),"Stopped");
        QVERIFY(!w.advanceAfterLoad);
    }
    void outputSwitch() {
        QTemporaryDir dir;
        const auto path=dir.filePath("silent.wav");
        silentFile(path);
        Window w;
        QVERIFY(w.openFiles({path}));
        QTRY_COMPARE(w.status(),"Playing");
        auto *player=w.media;
        const auto level=w.out->volume();
        QMenu menu;
        w.outputMenu(&menu);
        menu.aboutToShow();
        QVERIFY(menu.actions().first()->isChecked());
        if(menu.actions().size()>2) menu.actions().last()->trigger();
        w.preferredOutput="absent-test-device";
        w.devices->audioOutputsChanged();
        QTRY_VERIFY(w.preferredOutput.isEmpty());
        QCOMPARE(w.media,player);
        QCOMPARE(w.out->volume(),level);
        QCOMPARE(w.out->device().id(),QMediaDevices::defaultAudioOutput().id());
        QCOMPARE(w.status(),"Playing");
        w.play->click();
        menu.actions().first()->trigger();
        QCOMPARE(w.status(),"Paused");
    }
    void playbackAndLyrics() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a=dir.filePath("轻音 · 晨间测试.wav"),b=dir.filePath("下一首.wav");
        silentFile(a);silentFile(b);
        QImage art(90,60,QImage::Format_RGB32);
        art.fill(QColor("#b86333"));
        QVERIFY(art.save(dir.filePath("轻音 · 晨间测试.png")));
        QString text;
        for(int i=1;i<27;++i)
            text+=QString("[00:%1.00] 第 %2 行   ·   同步测试\n").arg(i,2,10,QChar('0')).arg(i);
        write(dir.filePath("轻音 · 晨间测试.lrc"),text.toUtf8());
        Window w;
        w.show();
        w.activateWindow();
        QTRY_VERIFY(w.isActiveWindow());
        QVERIFY(!w.media && !w.lyricsPage && !w.nowPlaying->isEnabled());
        QVERIFY(w.openFiles({a,b}));
        QTRY_VERIFY(w.canSeek() && w.status()=="Playing");
        w.play->click();
        QTRY_COMPARE(w.status(),"Paused");
        w.seek(12500);
        w.showQueue(true);
        w.list->setCurrentRow(1);
        QTest::mouseClick(w.nowPlaying,Qt::LeftButton,Qt::NoModifier,QPoint(13,20));
        QVERIFY(w.lyricsPage && w.lyricsPage->isVisible());
        for(auto *button:w.lyricsPage->findChildren<QPushButton *>())
            QVERIFY(!button->text().contains("打开歌词"));
        QVERIFY(!w.lyricJob && w.queueView && w.play->isVisible() && w.progress->isVisible());
        auto *lines=w.lyricsPage->findChild<QListWidget *>("lyricLines");
        QVERIFY(lines);
        QCOMPARE(lines->count(),26);
        const auto active=[lines](int i){return lines->item(i)->foreground().color()==QColor(colors().accent);};
        QTRY_VERIFY(active(11));
        QTRY_VERIFY(lines->viewport()->rect().contains(lines->visualItemRect(lines->item(11)).center()));
        QTRY_VERIFY(!w.covers.image(w.now()).isNull());
        QCOMPARE(w.covers.image(w.now()).size(),QSize(60,60));
        auto *cover=w.lyricsPage->findChild<QWidget *>("lyricCover");
        QVERIFY(cover);
        QCOMPARE(cover->grab().toImage().pixelColor(cover->rect().center()),QColor("#b86333"));
        QCOMPARE(w.cardCover->grab().toImage().pixelColor(18,18),QColor("#b86333"));
        snapshot(w,"lyrics");
        QSignalSpy seeks(&w,&Window::seeked);
        QTest::mouseClick(lines->viewport(),Qt::LeftButton,Qt::NoModifier,lines->visualItemRect(lines->item(12)).center());
        QTRY_COMPARE(seeks.size(),1);
        QCOMPARE(w.position(),13000);
        QTRY_VERIFY(active(12) && !active(11));
        w.seek(0);
        QTRY_VERIFY(!active(12));
        QTRY_COMPARE(QGuiApplication::focusWindow(),w.windowHandle());
        QTest::keyClick(w.windowHandle(),Qt::Key_I,Qt::ControlModifier);
        QTRY_VERIFY(!w.lyricsPage->isVisible());
        QTest::keyClick(w.windowHandle(),Qt::Key_I,Qt::ControlModifier);
        QTRY_VERIFY(w.lyricsPage->isVisible());
        QCOMPARE(w.status(),"Paused");
        QCOMPARE(lines->count(),26);
        QTest::keyClick(&w,Qt::Key_Escape);
        QTRY_VERIFY(!w.lyricsPage->isVisible());
        QVERIFY(w.queueView && w.queueButton->isChecked() && w.list->currentRow()==1);
        QTest::mouseClick(w.nowPlaying,Qt::LeftButton,Qt::NoModifier,QPoint(w.nowPlaying->width()-12,20));
        QTRY_VERIFY(w.lyricsPage->isVisible());
        w.next->click();
        QTRY_COMPARE(w.status(),"Playing");
        QCOMPARE(w.track,1);
        QVERIFY(w.covers.image(w.now()).isNull());
        QVERIFY(cover->grab().toImage().pixelColor(cover->rect().center())!=QColor("#b86333"));
        QVERIFY(lines->isHidden() && w.lyricsPage->isVisible());
        w.play->click();
        w.goBack();
        QVERIFY(!w.nowPlaying->isChecked());
        w.chooseLyrics();
        auto *picker=w.findChild<QFileDialog *>("lyricChooser");
        QVERIFY(picker && picker->isVisible());
        const auto path=dir.filePath("测试.txt");
        write(path,"无时间戳\n下一行");
        picker->selectFile(path);
        QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
        QTRY_COMPARE(lines->count(),2);
        QVERIFY(w.lyricsPage->isVisible());
        QCOMPARE(lines->item(0)->text(),"无时间戳");
        write(path,QByteArray(262145,'a'));
        w.loadLyricFile(path);
        QVERIFY(lines->isHidden());
        write(path,QByteArray::fromHex("fffe33"));
        w.loadLyricFile(path);
        QVERIFY(lines->isHidden());
        w.loadLyricFile(dir.path());
        QVERIFY(lines->isHidden());
        write(dir.filePath("下一首.LRC"),"[00:01] 刷新测试");
        // The offscreen backend leaves focus unset after the picker closes.
        w.activateWindow();
        QTRY_COMPARE(QGuiApplication::focusWindow(),w.windowHandle());
        QTest::keyClick(w.windowHandle(),Qt::Key_F5);
        QTRY_COMPARE(lines->count(),1);
        QCOMPARE(lines->item(0)->text(),"刷新测试");
        QCOMPARE(w.status(),"Paused");
        w.previous->click();
        QTRY_VERIFY(w.canSeek());
        QCOMPARE(lines->count(),26);
        w.queueButton->click();
        QVERIFY(w.queueView && w.list->isVisible() && !w.lyricsPage->isVisible());
        w.goBack();
        QCOMPARE(w.page.op,"local");
        w.stop();
    }
#ifdef QINGYIN_LOCAL_ONLY
    void tapAndBack() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto first=dir.filePath("第一首.wav"),second=dir.filePath("第二首.wav");
        silentFile(first);
        silentFile(second);
        Window w;
        w.resize(360,640);
        w.show();
        QVERIFY(w.openFiles({first,second},false));
        QTRY_VERIFY(w.list->isVisible() && w.list->count()==2);
        const auto tap=[&](int row,int x){
            auto point=w.list->visualItemRect(w.list->item(row)).center();
            if(x>=0) point.setX(x);
            QTest::mouseClick(w.list->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        };
        tap(0,w.list->viewport()->width()-20);
        QCOMPARE(w.queue.rows.size(),1);
        QVERIFY(!w.media);
        tap(1,-1);
        QTRY_COMPARE(w.status(),"Playing");
        QCOMPARE(w.track,1);
        w.queueButton->click();
        QVERIFY(w.queueView);
        tap(1,-1);
        QTRY_COMPARE(w.status(),"Paused");
        w.nowPlaying->click();
        QVERIFY(w.lyricsPage && w.lyricsPage->isVisible());
        QTest::keyClick(&w,Qt::Key_Back);
        QVERIFY(!w.lyricsPage->isVisible() && w.queueView);
        QTest::keyClick(w.list,Qt::Key_Back);
        QVERIFY(!w.queueView && w.page.op=="local");
        QCOMPARE(w.track,1);
        QCOMPARE(w.status(),"Paused");
    }
    void narrowWindow() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a=dir.filePath("窄屏与长标题显示测试 · 第一首静音文件.wav");
        silentFile(a);
        write(dir.filePath("窄屏与长标题显示测试 · 第一首静音文件.lrc"),
              "[00:00] 窄屏测试\n[00:01] 检查较长的多行文本是否能够正确换行\n[00:03] 第三行");
        Window w;
        w.resize(360,640);
        w.show();
        QTRY_VERIFY(w.isVisible());
        QCOMPARE(w.width(),360);
        QVERIFY(!w.platforms && !w.loginButton && !w.search && !w.qualityButton && !w.lyricsPage);
        QVERIFY(w.cta->isVisible() && !w.back->isVisible() && !w.mute->isVisible());
        snapshot(w,"compact-home");
        QVERIFY(!w.openAudioUrls({QUrl("https://example.invalid/sample.wav")},false));
        w.cta->click();
        auto *picker=w.findChild<QFileDialog *>("audioChooser");
        QVERIFY(picker);
        picker->selectFile(a);
        QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
        QTRY_COMPARE(w.status(),"Playing");
        QTRY_VERIFY(w.canSeek());
        w.play->click();
        w.seek(1500);
        snapshot(w,"compact-list");
        w.nowPlaying->click();
        QTRY_VERIFY(w.lyricsPage && w.lyricsPage->isVisible());
        const auto *lines=w.lyricsPage->findChild<QListWidget *>("lyricLines");
        QVERIFY(lines && lines->count()==3);
        for(const auto &s:{QSize(360,640),QSize(640,360),QSize(320,480)}) {
            w.resize(s);
            QTRY_COMPARE(w.size(),s);
            QCoreApplication::processEvents();
            QVERIFY(w.nowPlaying->width()>=s.width()-32);
            QVERIFY(w.title->text().size()>8);
            QVERIFY(w.nowPlaying->geometry().bottom()<w.play->geometry().top());
            QVERIFY(w.play->isVisible() && w.queueButton->isVisible());
            QCOMPARE(w.play->size(),QSize(42,42));
            QCOMPARE(w.next->size(),QSize(40,40));
            QVERIFY(w.rect().contains(w.queueButton->geometry()));
            QVERIFY(lines->isVisible() && lines->height()>85);
            snapshot(w,"compact-lyrics-"+QString::number(s.width()));
        }
        w.queueButton->click();
        QVERIFY(w.list->isVisible() && !w.lyricsPage->isVisible());
        w.removeFromQueue(0);
        QVERIFY(!w.nowPlaying->isEnabled());
        w.goBack();
        QVERIFY(!w.queueView && !w.back->isVisible() && w.list->count()==1);
    }
#endif
};

int main(int argc,char **argv) {
    QTemporaryDir tmp;
    if(!tmp.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QApplication::setStyle("Fusion");
    QCoreApplication::setOrganizationName("qingyin");
    QCoreApplication::setApplicationName("local-tests");
    LocalTests tests;
    return QTest::qExec(&tests,argc,argv);
}
#include "local.moc"
