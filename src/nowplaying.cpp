#include "window.hpp"
#include "lyrics.hpp"
#ifdef QINGYIN_EMBEDDED
#include "tvfiles.hpp"
#endif
#include <QDir>
#include <QFileDialog>
#include <QMediaMetaData>
#include <QStackedWidget>

void Window::showLyrics(bool on) {
    on=on && !now().isEmpty();
    nowPlaying->setChecked(on);
    queueButton->setChecked(!on && queueView);
    if(!on) {
        if(auto *picker=findChild<QFileDialog *>("lyricChooser")) picker->reject();
#ifndef QINGYIN_LOCAL_ONLY
        if(lyricJob) {bridge.abort(lyricJob);lyricKey.clear();}
#endif
        pages->setCurrentIndex(0);
        return;
    }
    if(!lyricsPage) {
        lyricsPage=new LyricsPage;
        pages->addWidget(lyricsPage);
        connect(lyricsPage,&LyricsPage::backRequested,this,&Window::goBack);
        connect(lyricsPage,&LyricsPage::retryRequested,this,[this]{updateLyrics(true);});
        connect(lyricsPage,&LyricsPage::seekRequested,this,[this](qint64 ms){
            if(canSeek()) seek(ms);
            else showNotice("当前曲目暂时不能定位。",2300);
        });
    }
    pages->setCurrentWidget(lyricsPage);
    updateCover();
    updateLyrics();
    lyricsPage->sync(position());
}

void Window::updateLyrics(bool reload) {
    if(!lyricsPage || (!nowPlaying->isChecked() && lyricKey.isEmpty())) return;
    const auto item=now();
    const auto key=rowKey(item);
    if(item.isEmpty() || key!=lyricKey) {
#ifndef QINGYIN_LOCAL_ONLY
        bridge.abort(lyricJob);
#endif
        if(auto *picker=findChild<QFileDialog *>("lyricChooser")) picker->reject();
        lyricKey.clear();
        lyricsPage->message({});
    }
    if(!nowPlaying->isChecked()) return;
    if(item.isEmpty()) {showLyrics(false);return;}
    const auto p=item["provider"].toString();
    QString name=item["title"].toString(),info=infoOf(item);
    if(p=="local" && media && !media->source().isEmpty()) {
        const auto tags=media->metaData();
        const auto tagged=tags.stringValue(QMediaMetaData::Title).trimmed();
        if(!tagged.isEmpty()) name=tagged;
        QStringList parts=tags.value(QMediaMetaData::ContributingArtist).toStringList();
        if(parts.isEmpty()) parts=tags.value(QMediaMetaData::AlbumArtist).toStringList();
        const auto album=tags.stringValue(QMediaMetaData::AlbumTitle).trimmed();
        if(!album.isEmpty()) parts<<album;
        if(!parts.isEmpty()) info=parts.join(" · ");
    }
    lyricsPage->setTrack(name,info);
    if(!reload && lyricKey==key) return;
#ifndef QINGYIN_LOCAL_ONLY
    bridge.abort(lyricJob);
#endif
    lyricKey=key;
    if(p=="local") {
        const QFileInfo track(item["id"].toString());
        if(!item["document"].toBool()) {
            const auto stem=track.absoluteDir().filePath(track.completeBaseName());
            for(const auto ext:{".lrc",".LRC"}) {
                const QFileInfo file(stem+ext);
                if(file.isFile() && !file.isSymLink()) {loadLyricFile(file.filePath());return;}
            }
        }
        lyricsPage->message(item["document"].toBool()?"暂无本地歌词":
            "暂无本地歌词\n同名 .lrc 文件可随音频自动加载。");
        return;
    }
#ifndef QINGYIN_LOCAL_ONLY
    if(p=="bili") {
        lyricsPage->message("此平台暂不提供歌曲歌词。");
        return;
    }
    lyricsPage->message("正在获取歌词…");
    Obj request{{"op","lyrics"},{"provider",p},{"id",item["id"]}};
    if(p=="mg") request["contentId"]=item["contentId"];
    lyricJob=bridge.request(request,[this,key](const Obj &r){
        if(key!=lyricKey || !nowPlaying->isChecked()) return;
        lyricJob=nullptr;
        if(!r["ok"].toBool()) {
            const bool offline=r["code"]=="network" || r["code"]=="timeout";
            lyricsPage->message(offline?"未能连接歌词服务，请检查网络。":"平台暂未提供可用歌词。",true);
            return;
        }
        lyricsPage->setLyrics(r["lyrics"].toString(),position());
    });
#endif
}
void Window::chooseLyrics() {
    if(now().isEmpty() || findChild<QFileDialog *>("lyricChooser")) return;
#ifdef QINGYIN_EMBEDDED
    if(television && !TvFiles::hasDocumentPicker()) {
        TvFiles::choose(this,"选择本地歌词",{"*.lrc","*.txt"},[this,key=rowKey(now()),serial=trackSerial](QString path){
            if(serial!=trackSerial || now().isEmpty() || rowKey(now())!=key) return;
            if(!nowPlaying->isChecked()) {lyricKey=key;showLyrics(true);}
            loadLyricFile(path);
        });
        return;
    }
#endif
    auto *picker=new QFileDialog(this,"选择本地歌词");
#ifdef Q_OS_ANDROID
    // Document providers disagree on the MIME type of LRC. Validate the
    // selected bytes instead of hiding valid files in the system picker.
    picker->setSupportedSchemes({"file","content"});
#else
    picker->setNameFilter("UTF-8 歌词 (*.lrc *.LRC *.txt)");
#endif
    picker->setFileMode(QFileDialog::ExistingFile);
    picker->setObjectName("lyricChooser");
    picker->setAttribute(Qt::WA_DeleteOnClose);
    connect(picker,&QDialog::accepted,this,[this,picker,key=rowKey(now()),serial=trackSerial]{
        if(serial!=trackSerial || now().isEmpty() || rowKey(now())!=key) return;
        const auto url=picker->selectedUrls().value(0);
        if(!nowPlaying->isChecked()) {
            lyricKey=key; // A manual selection should not start an online lookup.
            showLyrics(true);
        }
        if(url.isLocalFile()) loadLyricFile(url.toLocalFile());
#ifdef Q_OS_ANDROID
        else if(url.scheme()=="content") loadLyricFile(url.toString(QUrl::FullyEncoded));
#endif
        else lyricsPage->message("无法读取所选歌词文件。",true);
    });
    picker->open();
}
void Window::loadLyricFile(const QString &path) {
#ifndef QINGYIN_LOCAL_ONLY
    bridge.abort(lyricJob);
#endif
    constexpr int maxSize=256*1024;
    QFile file(path);
    bool document=false;
#ifdef Q_OS_ANDROID
    document=path.startsWith("content://");
#endif
    if((!document && !QFileInfo(file).isFile()) || !file.open(QIODevice::ReadOnly)) {
        lyricsPage->message("无法打开歌词文件，请检查文件权限。",true);
        return;
    }
    const auto bytes=file.read(maxSize+1);
    if(file.error()!=QFileDevice::NoError || bytes.size()>maxSize || !bytes.isValidUtf8() || bytes.contains('\0')) {
        lyricsPage->message("请选择不超过 256 KiB 的 UTF-8 歌词文件。",true);
        return;
    }
    lyricsPage->setLyrics(QString::fromUtf8(bytes),position());
}
