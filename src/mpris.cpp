#include "mpris.hpp"
#include <QCoreApplication>
#include <QMediaMetaData>

namespace {
const QString path="/org/mpris/MediaPlayer2";

void reject(const QDBusMessage &message,QDBusError::ErrorType code,const QString &reason) {
    if(!message.isReplyRequired()) return;
    message.setDelayedReply(true);
    QDBusConnection::sessionBus().send(message.createErrorReply(code,reason));
}
}
bool PlayerBus::raiseExisting() {
    auto bus=QDBusConnection::sessionBus();
    if(!bus.isConnected()) return false;
    auto request=QDBusMessage::createMethodCall("org.mpris.MediaPlayer2.qingyin",path,
                                               "org.mpris.MediaPlayer2","Raise");
    request.setAutoStartService(false);
    return bus.call(request,QDBus::Block,1200).type()==QDBusMessage::ReplyMessage;
}
PlayerBus::PlayerBus(Window *p) {
    QDBusConnection bus=QDBusConnection::sessionBus();
    if(!bus.isConnected()) return;
    new PlayerRoot(this,p);
    new Transport(this,p);
    if(!bus.registerObject(path,this,QDBusConnection::ExportAdaptors)) return;
    name="org.mpris.MediaPlayer2.qingyin";
    if(!bus.registerService(name)) {
        name+=".instance"+QString::number(QCoreApplication::applicationPid());
        if(!bus.registerService(name)) {
            bus.unregisterObject(path);
            name.clear();
        }
    }
}
PlayerBus::~PlayerBus() {
    if(name.isEmpty()) return;
    auto bus=QDBusConnection::sessionBus();
    bus.unregisterService(name);bus.unregisterObject(path);
}
QStringList PlayerRoot::mimeTypes() const {
    return {"audio/mpeg","audio/flac","audio/x-wav","audio/ogg","audio/x-opus+ogg",
            "audio/aac","audio/mp4","audio/x-ms-wma","audio/x-aiff","audio/x-ape"};
}

Transport::Transport(QObject *parent,Window *player):QDBusAbstractAdaptor(parent),w(player) {
    prev=state();
    // A source change can synchronously reset several Qt properties before the new track is ready.
    publishTimer.setSingleShot(true);
    connect(w,&Window::playerChanged,this,[this]{publishTimer.start(0);});
    connect(&publishTimer,&QTimer::timeout,this,&Transport::publish);
    connect(w,&Window::seeked,this,[this](qint64 ms){emit Seeked(ms*1000);});
}
QDBusObjectPath Transport::trackPath() const {
    return QDBusObjectPath(path+"/track/"+QString::number(w->trackSerial));
}
QVariantMap Transport::metadata() const {
    const auto v=w->now();
    if(v.isEmpty()) return {};
    QVariantMap m{{"mpris:trackid",QVariant::fromValue(trackPath())},{"xesam:title",v["title"].toString()}};
    if(w->duration()>0) m["mpris:length"]=w->duration()*1000;
    if(v["provider"]=="local" && w->media && w->media->source().isLocalFile()) {
        const auto tags=w->media->metaData();
        const auto title=tags.stringValue(QMediaMetaData::Title).trimmed();
        const auto album=tags.stringValue(QMediaMetaData::AlbumTitle).trimmed();
        auto artists=tags.value(QMediaMetaData::ContributingArtist).toStringList();
        if(artists.isEmpty()) artists=tags.value(QMediaMetaData::AlbumArtist).toStringList();
        if(!title.isEmpty()) m["xesam:title"]=title;
        if(!album.isEmpty()) m["xesam:album"]=album;
        if(!artists.isEmpty()) m["xesam:artist"]=artists;
    } else if(v["provider"]!="local") {
        if(!v["artist"].toString().isEmpty()) m["xesam:artist"]=QStringList{v["artist"].toString()};
        if(!v["album"].toString().isEmpty()) m["xesam:album"]=v["album"].toString();
    }
    return m;
}
QVariantMap Transport::state() const {
    return {{"PlaybackStatus",status()},{"CanPlay",canPlay()},{"CanPause",canPlay()},
        {"CanGoNext",canGoNext()},{"CanGoPrevious",canGoPrevious()},{"CanSeek",canSeek()},{"Volume",volume()},
        {"LoopStatus",loop()},{"Shuffle",shuffle()},{"Metadata",metadata()}};
}
void Transport::publish() {
    const auto current=state();
    QVariantMap changed;
    for(auto it=current.cbegin();it!=current.cend();++it)
        if(prev.value(it.key())!=it.value()) changed.insert(it.key(),it.value());
    if(changed.isEmpty()) return;
    prev=current;
    auto message=QDBusMessage::createSignal(path,"org.freedesktop.DBus.Properties","PropertiesChanged");
    message<<QStringLiteral("org.mpris.MediaPlayer2.Player")<<changed<<QStringList{};
    QDBusConnection::sessionBus().send(message);
}
void Transport::setLoop(const QString &s) {
    if(s=="Track") w->setMode(2);
    else if(s=="Playlist") w->setMode(1);
    else if(s=="None" && !shuffle()) w->setMode(0);
}
void Transport::PlayPause(const QDBusMessage &message) {
    if(!canPlay()) {reject(message,QDBusError::Failed,"No track selected");return;}
    if(w->stream.recovering || w->playJob || w->advanceAfterLoad==QMediaPlayer::PlayingState || status()=="Playing")
        Pause();
    else Play();
}
void Transport::Play() {
    if(!canPlay() || w->playJob || w->stream.recovering) return;
    if(w->advanceAfterLoad) {
        w->advanceAfterLoad=QMediaPlayer::PlayingState;
        return;
    }
    if(status()!="Playing") w->toggle();
}
void Transport::Pause() {
    if(w->stream.recovering) {w->pauseStream();return;}
    // A page can still be loading when the previous track has already ended.
    // Preserve the pending skip, but never let its completion start audio.
    if(w->advanceAfterLoad==QMediaPlayer::PlayingState)
        w->advanceAfterLoad=QMediaPlayer::PausedState;
    if(w->playJob) {
        // The UI's cancel button stops the player. A media key must retain
        // the selection as paused and allow a fresh lookup on resume.
        w->selectTrack(w->track,QMediaPlayer::PausedState);
    } else if(status()=="Playing") {
        w->media->pause();
    }
}
void Transport::Seek(qlonglong offset) {
    if(!canSeek()) return;
    const auto current=position();
    if(offset>w->duration()*1000-current) Next();
    else w->seek(qMax<qlonglong>(0,current+offset)/1000);
}
void Transport::SetPosition(const QDBusObjectPath &id,qlonglong value) {
    if(canSeek() && id==trackPath() && value>=0 && value<=w->duration()*1000) w->seek(value/1000);
}
void Transport::OpenUri(const QString &uri,const QDBusMessage &message) {
    const QUrl url(uri,QUrl::StrictMode);
    if(!url.isValid() || !url.isLocalFile() || !url.authority().isEmpty() || url.hasQuery()
       || url.hasFragment() || !url.toLocalFile().startsWith('/') || !w->openFiles({url.toLocalFile()}))
        reject(message,QDBusError::InvalidArgs,"Expected a readable local audio file");
}
