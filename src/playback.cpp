#include "window.hpp"
#include "lyrics.hpp"
#ifndef QINGYIN_LOCAL_ONLY
#include "phone.hpp"
#include "readahead.hpp"
#endif
#include <QJsonArray>
#include <QPainter>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QMenu>
#include <algorithm>
#include <QMediaMetaData>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSignalBlocker>

namespace {
QString qualityName(const QString &s) {
    if(s=="standard") return "标准";
    if(s=="lossless") return "无损";
    if(s=="high") return "高品质";
    return {};
}
}

Obj Window::now() const {
    return track>=0 && track<queue.rows.size()?queue.rows.at(track):Obj();
}
QString Window::status() const {
    if(pausedSelection) return "Paused";
    if(!media || media->source().isEmpty()) return "Stopped";
    if(media->playbackState()==QMediaPlayer::PlayingState) return "Playing";
    if(media->playbackState()==QMediaPlayer::PausedState) return "Paused";
    return "Stopped";
}
qint64 Window::position() const {
    if(stream.recovering || pausedSelection) return stream.checkpoint;
    return media && !media->source().isEmpty() ? media->position() : 0;
}
qint64 Window::duration() const {
    if(media && !media->source().isEmpty() && media->duration()>0) return media->duration();
    return now()["seconds"].toInteger()*1000;
}
bool Window::canSeek() const {
    return !stream.recovering && media && !media->source().isEmpty() && media->isSeekable() && duration()>0;
}
double Window::volumeValue() const {return volume->value()/100.;}
void Window::setVolume(double v){if(qIsFinite(v)) volume->setValue(qRound(100*qBound(0.,v,1.)));}
void Window::setMode(int id) {
    playMode=qBound(0,id,3);
    const QStringList modes={"order","loop","single","random"};
    const QStringList names={"顺序播放","列表循环","单曲循环","随机播放"};
    settings.setValue("mode",playMode);
    order->setIcon(glyph(modes[playMode],playMode?colors().accent:colors().second,18));
    order->setToolTip(names[playMode]);order->setAccessibleName(names[playMode]);emit playerChanged();
}
void Window::activate(int i) {
    const auto &v=queueView?queue:page;
    if(i<0 || i>=v.rows.size()) return;
    const Obj item=v.rows.at(i);
    if(item["kind"]=="playlist") {
#ifndef QINGYIN_LOCAL_ONLY
        if(item.contains("saved")) {openImported(item);return;}
#endif
        Page dest;dest.op="tracks";dest.provider=item["provider"].toString();
        dest.viaLx=item["viaLx"].toBool();
        dest.title=item["title"].toString();dest.item=item;navigate(dest);
        return;
    }
    if(queueView && i==track && media && !media->source().isEmpty()) {toggle();return;}
    if(!queueView) {
#ifndef QINGYIN_LOCAL_ONLY
        bridge.abort(moreJob);
#endif
        queueFailed=false;
        stop();
        queue=page;
        track=-1;
    }
    selectTrack(i);
}
void Window::enqueue(int row) {
    if(row<0 || row>=page.rows.size() || page.op=="library" || page.rows.at(row)["kind"]=="playlist") return;
    const auto &item=page.rows.at(row);
    for(const auto &o:queue.rows) if(rowKey(o)==rowKey(item)) {
        showNotice("歌曲已在播放队列里。",1900);return;
    }
    queue.rows.append(item);updatePlayer();
    showNotice(QString("已加入播放队列 · %1 首").arg(queue.rows.size()),1900);
}
void Window::removeFromQueue(int i) {
    if(i<0 || i>=queue.rows.size()) return;
    if(i==track) {stop();track=-1;}
    if(i<track) --track;
    queue.rows.removeAt(i);
    if(queue.rows.isEmpty()) {
#ifndef QINGYIN_LOCAL_ONLY
        bridge.abort(moreJob);
#endif
        queue=Page{};
    }
    if(queueView) render();
    updatePlayer();
}
void Window::showQueue(bool on) {
    showLyrics(false);
    if(on && !queueView) page.scroll=list->verticalScrollBar()->value();
    queueView=on;
    render(true);
}
void Window::stop() {
    ++playSerial;
    stream={};
    advanceAfterLoad.reset();
    pausedSelection=false;
#ifndef QINGYIN_LOCAL_ONLY
    bridge.abort(playJob);
    delete ahead; ahead=nullptr;
#endif
    if(media) {media->stop();media->setSource({});}
    actualQuality.clear();
    updatePlayer();
}
void Window::toggle() {
    if(stream.recovering) {pauseStream();return;}
    advanceAfterLoad.reset();
    if(playJob) {stop();return;}
    if(track<0) {
        if(!queue.rows.empty()) selectTrack(0);
        else if(!page.rows.empty() && page.op!="library") activate(qMax(0,list->currentRow()));
#ifdef QINGYIN_LOCAL_ONLY
        else openDialog();
#else
        else if(!accounts.contains(source) && page.op=="library") login(source);
        else search->setFocus();
#endif
        return;
    }
    if(!media || media->source().isEmpty() || media->mediaStatus()==QMediaPlayer::InvalidMedia) {loadCurrent();return;}
    if(media->isPlaying()) media->pause();
    else resumeMedia();
}
QString Window::sessionStatus() const {
    if(now().isEmpty()) return "Stopped";
    if(advanceAfterLoad==QMediaPlayer::PausedState) return "Paused";
    if(stream.recovering || playJob || advanceAfterLoad==QMediaPlayer::PlayingState) return "Buffering";
    const auto state=status();
    if(state=="Stopped" && media && !media->source().isEmpty() &&
       media->mediaStatus()==QMediaPlayer::LoadingMedia) return "Buffering";
    return state;
}

void Window::remoteControl(const QString &action,qint64 position) {
    if(now().isEmpty()) return;
    if(action=="stop") stop();
    else if(action=="previous") changeTrack(-1,Advance::Remote);
    else if(action=="next") changeTrack(1,Advance::Remote);
    else if(action=="seek") seek(position);
    else if(action=="play") {
        if(advanceAfterLoad==QMediaPlayer::PausedState) {
            advanceAfterLoad=QMediaPlayer::PlayingState;
            emit playerChanged();
        } else if(!playJob && status()=="Paused") toggle();
    } else if(action=="pause") {
        // A pause can race a page fetch or URL lookup. Keep the selection,
        // but don't let a late response start audio after the pause.
        if(advanceAfterLoad==QMediaPlayer::PlayingState) {
            advanceAfterLoad=QMediaPlayer::PausedState;
            emit playerChanged();
        }
        if(stream.recovering) pauseStream();
        else if(playJob) selectTrack(track,QMediaPlayer::PausedState);
        else if(media && (status()=="Playing" || sessionStatus()=="Buffering"))
            media->pause();
    }
}

void Window::resumeMedia() {
#ifdef Q_OS_ANDROID
    if(!requestAudioFocus()) {
        const auto message=QStringLiteral("当前无法获得音频焦点，请回到轻音后重试。");
        if(media->playbackState()==QMediaPlayer::PausedState)
            showNotice(message,12000);
        else failPlayback(message);
        return;
    }
#endif
    media->play();
}
void Window::seek(qint64 value) {
    if(!canSeek()) return;
    value=qBound<qint64>(0,value,duration());
    if(!stream.quality.isEmpty()) stream.stableFrom=stream.checkpoint=value;
    media->setPosition(value);emit seeked(value);
}
#ifndef QINGYIN_LOCAL_ONLY
void Window::expandQueue() {
    if(moreJob || queue.next<0) return;
    queueFailed=false;
    auto q=pageArgs(queue,queue.next);
    moreJob=bridge.request(q,[this,auth=q["auth"].toObject()](const Obj &r){
        moreJob=nullptr;
        const auto provider=queue.provider;
        if(expireLogin(provider,r,auth)) return;
        queueFailed=!r["ok"].toBool();
        if(queueFailed) showNotice(Bridge::errorText(r,queue.provider));
        else appendPage(queue,r);
        if(queueView) render();
        if(advanceAfterLoad && !queueFailed && track>=0) {
            if(track+1<queue.rows.size()) {
                selectTrack(track+1,*advanceAfterLoad);
                return;
            }
            if(queue.next>0) {expandQueue();return;}
            if(playMode==1) {selectTrack(0,*advanceAfterLoad);return;}
        }
        advanceAfterLoad.reset();
        updatePlayer();
    });
    if(queueView) render();
}
#endif
void Window::changeTrack(int delta,Advance cause) {
    const auto n=int(queue.rows.size());if(!n) return;
    const bool automatic=cause==Advance::Automatic;
    auto state=QMediaPlayer::PlayingState;
    if(cause==Advance::Remote && !playJob && !stream.recovering) {
        if(status()=="Paused") state=QMediaPlayer::PausedState;
        else if(status()=="Stopped") state=QMediaPlayer::StoppedState;
    }
    int target=track;
    if(track<0) target=0;
    else if(playMode==3 && n>1) {
        target=(track+1+QRandomGenerator::global()->bounded(n-1))%n;
    } else if(!(automatic && playMode==2)) {
#ifndef QINGYIN_LOCAL_ONLY
        if(track+delta>=n && queue.next>0) {
            // A scroll may already be fetching this page when a track ends.
            advanceAfterLoad=state;
            expandQueue();
            return;
        }
#endif
        if(automatic && playMode==0 && track+delta>=n) {stop();return;}
        target=(track+delta+n)%n;
    }
    const bool restarting=automatic && target==track;
    selectTrack(target,state);
    // When the same track loops the track id stays the same. MPRIS
    // controllers extrapolate Position until they receive a discontinuity.
    if(restarting) emit seeked(0);
}
void Window::selectTrack(int index,QMediaPlayer::PlaybackState state) {
    if(index<0 || index>=queue.rows.size()) return;
    stop();
    if(track!=index) ++trackSerial;
    track=index;
    if(queueView && track<list->count()) list->scrollToItem(list->item(track));
    // Remote skips while stopped or paused must not start playback or prompt for login.
    pausedSelection=state==QMediaPlayer::PausedState;
    if(state==QMediaPlayer::StoppedState || (pausedSelection && now()["provider"]!="local")) {
        updatePlayer();
        return;
    }
    loadCurrent();
}
// Re-resolve through the selected provider. Never cache or log the media URL.
bool Window::retryStream() {
    if(stream.quality.isEmpty() || pausedSelection) return false;
    if(stream.paused) {pauseStream();return true;}
    if(stream.retries>=3) {
        pauseStream();
        showNotice("连接中断，已重试 3 次。网络恢复后请按播放继续。",12000);
        return true;
    }
    const auto serial=++playSerial;
    stream.recovering=true;
    stream.stableFrom=stream.checkpoint;
#ifndef QINGYIN_LOCAL_ONLY
    delete ahead; ahead=nullptr;
#endif
    const int delays[]={stream.checkpoint>0?100:600,2000,5000};
    const int delay=delays[stream.retries++];
    if(media && !media->source().isEmpty()) {
        media->stop();
        media->setSource({});
    }
    updatePlayer();
    QTimer::singleShot(delay,this,[this,serial]{
        if(serial==playSerial && stream.recovering) loadCurrent();
    });
    return true;
}

void Window::pauseStream() {
    auto saved=stream;
    stop();
    saved.recovering=false;
    saved.paused=false;
    saved.retries=0;
    stream=saved;
    pausedSelection=true;
    updatePlayer();
}

void Window::restoreStream() {
    if(!stream.recovering || !media || media->source().isEmpty() ||
       media->mediaStatus()==QMediaPlayer::LoadingMedia || !media->isSeekable() ||
       media->duration()<=stream.checkpoint) return;
    const auto target=stream.checkpoint;
    media->setPosition(target);
    stream.recovering=false;
    emit seeked(target);
    resumeMedia();
    updatePlayer();
}

void Window::loadCurrent() {
    const Obj item=now();
    if(item.isEmpty()) return;
    const auto p=item["provider"].toString();
    ++playSerial;
    showNotice("");
    const bool paused=pausedSelection && p=="local";
    pausedSelection=false;
    if(p=="local") {
        const auto path=item["id"].toString();
        if(item["document"].toBool()) {
            const QUrl uri(path,QUrl::StrictMode);
            if(!uri.isValid() || uri.scheme()!="content" || uri.host().isEmpty()) {
                failPlayback("无法打开所选音频。");return;
            }
            startMedia(uri,paused);
        } else startMedia(QUrl::fromLocalFile(path),paused);
        return;
    }
#ifndef QINGYIN_LOCAL_ONLY
    const auto serial=playSerial;
    const bool viaLx=item["viaLx"].toBool();
    const auto script=selectedScript(p,viaLx);
    const auto sourceId=script.isNull()?QString():settings.value("activeSource").toString();
    if(stream.recovering && (stream.sourceId!=sourceId || (script.isNull() && !accounts.contains(p)))) {
        failPlayback("音源或登录状态已改变，请重新播放。");
        return;
    }
    if(viaLx && script.isNull()) {
        failPlayback("当前 LX Music 音源不支持此曲库，请切换到兼容的音源。");
        return;
    }
    if(script.isNull() && !supportsLogin(p)) {
        updatePlayer();
        showNotice("在官网窗口使用会员账号收听，或在「更多」中选择已授权的 LX 音源。");
        return;
    }
    if(script.isNull() && !accounts.contains(p)) {
        updatePlayer();
        login(p,[this,serial]{if(serial==playSerial) loadCurrent();});
        return;
    }
    if(!script.isNull() && script.isEmpty()) {
        failPlayback("自定义音源文件已丢失或被更改，请在「更多」里重新导入。");return;
    }
    Obj q=script.isNull()?args(p,"audio"):lxRequest(item,script,"lx-audio");
    if(script.isNull()) q["item"]=item;
    if(!stream.recovering) {
        stream.quality=quality;
        stream.sourceId=sourceId;
        stream.recovering=stream.checkpoint>0;
    }
    q["quality"]=stream.quality;
    playJob=bridge.request(q,[this,p,serial,auth=q.value("auth").toObject(),custom=!script.isNull()](const Obj &r){
        if(playSerial!=serial) return;
        playJob=nullptr;
        if(expireLogin(p,r,auth)) return;
        if(!r["ok"].toBool()) {
            const auto code=r["code"].toString();
            // A provider can return an empty URL when advancing the queue.
            // Ask once more at the same quality. Explicit denial, preview and
            // authentication errors must still stop immediately.
            const bool missingUrl=code=="not-playable" && !stream.retries;
            if((missingUrl || code=="network" || code=="timeout" || code=="lx-network") && retryStream()) return;
            failPlayback(Bridge::errorText(r,p));return;
        }
        const QUrl url(r["url"].toString(),QUrl::StrictMode);
        if(!url.isValid() || (url.scheme()!="https" && (custom || url.scheme()!="http")) ||
           url.host().isEmpty() || !url.userInfo().isEmpty()) {
            failPlayback("平台没有给出可用的音频。");return;
        }
        actualQuality=qualityName(r["quality"].toString());
        if(r["custom"].toBool()) actualQuality="LX · "+actualQuality;
        startMedia(url);
    });
    updatePlayer();
#endif
}
void Window::refreshOutput() {
    auto target=QMediaDevices::defaultAudioOutput();
    const auto available=QMediaDevices::audioOutputs();
    if(!preferredOutput.isEmpty()) {
        const auto chosen=std::find_if(available.cbegin(),available.cend(),[this](const QAudioDevice &d){
            return d.id()==preferredOutput;
        });
        if(chosen!=available.cend()) target=*chosen;
        else preferredOutput.clear();
    }
    if(!out || target.isNull() || out->device().id()==target.id()) return;
    // Keep the decoder, current media URL and playback state intact.
    const auto previous=out->device();
    if(media && std::none_of(available.cbegin(),available.cend(),[&](const QAudioDevice &d){return d.id()==previous.id();})) {
        auto *old=out;
        out=new QAudioOutput(target,this);
        out->setVolume(old->volume());
        out->setMuted(old->isMuted());
        media->setAudioOutput(out);
        old->deleteLater();
    } else out->setDevice(target);
}

void Window::outputMenu(QMenu *menu) {
    connect(menu,&QMenu::aboutToShow,menu,[this,menu]{
        menu->clear();
        auto add=[this,menu](const QString &label,const QByteArray &id){
            auto *option=menu->addAction(label,[this,id]{preferredOutput=id;refreshOutput();});
            option->setCheckable(true);
            option->setChecked(preferredOutput==id);
        };
        add("跟随系统默认",{});
        menu->addSeparator();
        for(const auto &device:QMediaDevices::audioOutputs())
            add(device.description().replace("&","&&"),device.id());
    });
}

void Window::startMedia(QUrl url,bool paused) {
    if(!out) {
        devices=new QMediaDevices(this);
        routeTimer.setSingleShot(true);
        routeTimer.setInterval(180);
        connect(devices,&QMediaDevices::audioOutputsChanged,this,[this]{routeTimer.start();});
        connect(&routeTimer,&QTimer::timeout,this,&Window::refreshOutput);
        out=new QAudioOutput(this);
        out->setVolume(volumeValue());
    }
    refreshOutput();
    if(!media) {
        media=new QMediaPlayer(this);
        media->setAudioOutput(out);
        media->setVideoOutput(nullptr);
        connect(media,&QMediaPlayer::positionChanged,this,[this](qint64 ms){
            // A failed decoder may report zero or jump to duration before its error.
            if(!stream.quality.isEmpty() && !stream.recovering && ms>0 && media->isPlaying() &&
               (media->duration()<=0 || ms<media->duration())) {
                stream.checkpoint=ms;
                if(ms-stream.stableFrom>=30000) stream.retries=0;
            }
            updateClock();
        });
        connect(media,&QMediaPlayer::durationChanged,this,[this]{updateClock();emit playerChanged();});
        connect(media,&QMediaPlayer::seekableChanged,this,[this]{updateClock();emit playerChanged();});
        // Some backends publish seekability and duration after LoadedMedia.
        auto ready=[this]{
            if(!stream.recovering) return;
            QTimer::singleShot(0,this,[this,serial=playSerial]{if(playSerial==serial) restoreStream();});
        };
        connect(media,&QMediaPlayer::seekableChanged,this,ready);
        connect(media,&QMediaPlayer::durationChanged,this,ready);
        connect(media,&QMediaPlayer::metaDataChanged,this,[this]{
            const auto item=now();
            if(item["provider"]=="local" && !media->source().isEmpty()) {
                const auto tags=media->metaData();
                auto photo=tags.value(QMediaMetaData::CoverArtImage).value<QImage>();
#if QT_VERSION < QT_VERSION_CHECK(6,12,0)
                if(photo.isNull()) photo=tags.value(QMediaMetaData::ThumbnailImage).value<QImage>();
#endif
                covers.embedded(item,photo);
            }
            updateLyrics();
            emit playerChanged();
        });
        connect(media,&QMediaPlayer::playbackStateChanged,this,[this](QMediaPlayer::PlaybackState state){
            if(state!=QMediaPlayer::StoppedState && !stream.quality.isEmpty())
                stream.paused=state==QMediaPlayer::PausedState;
            updatePlayer();
        });
        connect(media,&QMediaPlayer::mediaStatusChanged,this,[this](QMediaPlayer::MediaStatus s){
            if(stream.recovering && s==QMediaPlayer::LoadedMedia) {
                const auto serial=playSerial;
                QTimer::singleShot(0,this,[this,serial]{if(playSerial==serial) restoreStream();});
            }
            if(s==QMediaPlayer::EndOfMedia) {
                const auto serial=playSerial;
                QTimer::singleShot(0,this,[this,serial]{
                    if(playSerial!=serial || media->mediaStatus()!=QMediaPlayer::EndOfMedia) return;
                    // A truncated response can look like EOF. Only trust a known
                    // decoder duration, never the catalog's approximate length.
                    if(stream.checkpoint>0 && media->duration()-stream.checkpoint>8000 && retryStream()) return;
                    changeTrack(1,Advance::Automatic);
                });
            }
            updatePlayer();
        });
        connect(media,&QMediaPlayer::errorOccurred,this,[this](QMediaPlayer::Error e,const QString &){
            if(e==QMediaPlayer::NoError || media->source().isEmpty()) return;
            auto serial=playSerial;
            QTimer::singleShot(0,this,[this,serial,e]{
                if(serial!=playSerial) return;
#ifndef QINGYIN_LOCAL_ONLY
                if(ahead && !stream.checkpoint && !stream.recovering) {
                    // A backend or server may not support proxied playback.
                    const auto original=ahead->direct();
                    delete ahead; ahead=nullptr;
                    ++playSerial;
                    media->setSource(original);
                    if(!stream.paused) resumeMedia();
                    return;
                }
#endif
                if(now()["provider"]=="local") {failPlayback("无法打开本地音频，请检查文件和格式。");return;}
                if(e==QMediaPlayer::NetworkError || e==QMediaPlayer::ResourceError ||
                   // A stream that already decoded may have been truncated.
                   // Retry once, leaving unsupported formats at startup alone.
                   ((e==QMediaPlayer::AccessDeniedError || e==QMediaPlayer::FormatError) &&
                    stream.checkpoint>0 && !stream.retries)) {
                    if(!retryStream()) failPlayback("音频连接中断，重试未成功。请检查网络后重新播放。");
                } else failPlayback(e==QMediaPlayer::AccessDeniedError?"播放地址不可用，请重新播放或检查账号权限。":
                                    "音频格式无法播放，请尝试其他音质。");
            });
        });
    }
    const bool restore=stream.recovering && stream.checkpoint>0;
    if(!restore) stream.recovering=false;
#ifndef QINGYIN_LOCAL_ONLY
    delete ahead; ahead=nullptr;
    if(cacheLimit() && (url.scheme()=="https" || url.scheme()=="http")) {
        ahead=new ReadAhead(this);
        const auto buffered=ahead->open(url,cacheLimit()*Phone::MiB);
        if(buffered.isEmpty()) {delete ahead; ahead=nullptr;}
        else url=buffered;
    }
#endif
    media->setSource(url);
    if(restore) {
        // Do not start the song from zero while the new stream is opening.
        const auto serial=playSerial;
        QTimer::singleShot(15000,this,[this,serial]{
            if(serial!=playSerial || !stream.recovering) return;
            restoreStream();
            if(!stream.recovering) return;
            if(media->mediaStatus()==QMediaPlayer::LoadingMedia && retryStream()) return;
            failPlayback("当前音频不支持恢复进度，请重新播放。");
        });
    } else if(paused) media->pause();
    else resumeMedia();
    updatePlayer();
}
void Window::failPlayback(const QString &why) {
    stop();
    showNotice(why,12000);
}
void Window::refreshActive() {
    delegate->active=track<0 ? QString() : rowKey(now());
    delegate->playing=status()=="Playing";delegate->isQueue=queueView;
    list->viewport()->update();
}
void Window::updateClock() {
#ifdef Q_OS_ANDROID
    if(!updatesEnabled()) return;
#endif
    if(nowPlaying->isChecked() && lyricsPage) lyricsPage->sync(position());
    if(dragging) return;
    const qint64 d=duration(), t=position();
    progress->setEnabled(canSeek());
    progress->setValue(d>0 ? int(10000*t/d):0);
    time->setText(stamp(t)+" / "+stamp(d));
}
void Window::updateCover() {
    const auto photo=covers.image(now(),true);
    if(lyricsPage) lyricsPage->setCover(photo);
    if(photo.isNull()) cardCover->setPixmap(glyph("music",colors().accent,23).pixmap(23,23));
    else {
        const auto ratio=cardCover->devicePixelRatioF();
        QPixmap icon(cardCover->size()*ratio);
        icon.setDevicePixelRatio(ratio);
        icon.fill(Qt::transparent);
        QPainter painter(&icon);
        paintCover(painter,cardCover->rect(),photo);
        painter.end();
        cardCover->setPixmap(icon);
    }
}
void Window::updateCard() {
    Obj item=now();
    QString main="未在播放", sub="可拖入本地音乐";
    if(source=="local") sub="选择本地音频";
    if(!item.isEmpty()) {
        main=item["title"].toString();
        auto p=item["provider"].toString();
        QStringList parts;
        if(stream.recovering) parts<<"正在重连…";
        else if(playJob || (media && media->mediaStatus()==QMediaPlayer::LoadingMedia)) parts<<"连接中…";
        if(item["viaLx"].toBool()) parts<<"LX Music";
        parts<<nameOf(p);
        if(p!="local" && !actualQuality.isEmpty()) parts<<actualQuality;
        if(p!="local" && !item["artist"].toString().isEmpty()) parts<<item["artist"].toString();
        if(p=="local" && !item["album"].toString().isEmpty()) parts<<item["album"].toString();
        sub=parts.join(" · ");
    } else if(!queue.rows.isEmpty()) sub=QString("播放队列 · %1 首").arg(queue.rows.size());
#ifdef QINGYIN_COMPACT
    const int available=qMax(38,nowPlaying->width()-93);
#else
    const int available=qMax(38,nowPlaying->width()-53);
#endif
    title->setText(title->fontMetrics().elidedText(main,Qt::ElideRight,available));
    detail->setText(detail->fontMetrics().elidedText(sub,Qt::ElideRight,available));
    nowPlaying->setToolTip((main+"\n"+sub+(item.isEmpty()?QString():"\n点击切换歌词   Ctrl+I")).toHtmlEscaped());
}
void Window::updatePlayer() {
    const auto c=colors();
    nowPlaying->setEnabled(!now().isEmpty());
#ifdef QINGYIN_COMPACT
    nowPlaying->setVisible(!now().isEmpty());
#endif
#ifdef QINGYIN_EMBEDDED
    if(height()<385) layoutCatalogHeader();
#endif
    updateCard();
    updateCover();
    updateLyrics();
    if(qualityButton) qualityButton->setText(qualityName(quality));
    const bool pause=stream.recovering || playJob || status()=="Playing";
    play->setIcon(glyph(pause?"pause":"play","#ffffff",22));
    play->setAccessibleName(stream.recovering?"暂停":playJob?"取消加载":pause?"暂停":"播放");
    previous->setEnabled(!queue.rows.empty());next->setEnabled(!queue.rows.empty());
    queueButton->setToolTip(QString("播放队列 · %1 首   Ctrl+L").arg(queue.rows.size()));
    mute->setIcon(glyph(volume->value()?"volume":"mute",c.second));
    updateClock();refreshActive();emit playerChanged();
}
