#include "window.hpp"
#include <QApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QPointer>
#include <QPlainTextEdit>
#include <QTimer>

namespace {
constexpr auto service="org/qingyin/player/PlaybackService";
constexpr auto editor="org/qingyin/player/RemoteEditor";
bool hasEditor=false;
jlong editId=0;
QPointer<QWidget> field;
QMetaObject::Connection editLifetime;

// The Java dialog belongs to this Activity. Never submit abandoned edits to
// another field or a new login after the original dialog was closed.
void JNICALL finishEdit(JNIEnv *,jclass,jlong id,jstring value) {
    if(!qApp) return;
    const bool confirmed=value!=nullptr;
    const auto text=confirmed?QJniObject(value).toString():QString();
    QMetaObject::invokeMethod(qApp,[id,text,confirmed]{
        if(id!=editId || !field) return;
        QObject::disconnect(editLifetime);
        auto *target=field.data();
        field.clear();
        if(!confirmed || !target->isVisible() || !target->isEnabled()) return;
        if(auto *line=qobject_cast<QLineEdit *>(target)) {
            if(line->isReadOnly()) return;
            line->setText(text);
            if(line->property("remoteSearch").toBool()) emit line->returnPressed();
        } else if(auto *area=qobject_cast<QPlainTextEdit *>(target)) {
            if(!area->isReadOnly()) area->setPlainText(text);
        }
    },Qt::QueuedConnection);
}
QPointer<Window> player; // Only accessed on the Qt thread.

// Platform callbacks arrive on Android's main thread. The Qt window owns
// both the queue and the only decoder, including while the activity is hidden.
void JNICALL control(JNIEnv *,jclass,jstring action,jlong position) {
    const auto command=QJniObject(action).toString();
    if(!qApp) return;
    QMetaObject::invokeMethod(qApp,[command,position]{
        if(!player || player->now().isEmpty()) return;
        if(command=="play" && player->status()=="Paused") player->toggle();
        else if(command=="pause" && player->status()=="Playing") player->toggle();
        else if(command=="stop") player->stop();
        else if(command=="previous") player->changeTrack(-1,Window::Advance::Remote);
        else if(command=="next") player->changeTrack(1,Window::Advance::Remote);
        else if(command=="seek") player->seek(position);
    },Qt::QueuedConnection);
}
}

bool Window::requestAudioFocus() {
    const auto context=QNativeInterface::QAndroidApplication::context();
    return context.isValid() && QJniObject::callStaticMethod<jboolean>(
        service,"focus","(Landroid/content/Context;)Z",context.object());
}

bool Window::backgroundPlayback() {
    if(!QNativeInterface::QAndroidApplication::isActivityContext()) return false;
    const auto context=QNativeInterface::QAndroidApplication::context();
    return context.isValid() && context.callMethod<jboolean>("moveTaskToBack",jboolean(true));
}

bool Window::editWithRemote(QWidget *target) {
    if(!hasEditor || !QNativeInterface::QAndroidApplication::isActivityContext()) return false;
    const auto context=QNativeInterface::QAndroidApplication::context();
    if(!context.isValid()) return false;
    auto *line=qobject_cast<QLineEdit *>(target);
    auto *area=qobject_cast<QPlainTextEdit *>(target);
    if((!line && !area) || (line && line->isReadOnly()) || (area && area->isReadOnly())) return false;
    const auto text=QJniObject::fromString(line?line->text():area->toPlainText());
    const auto hint=QJniObject::fromString(line?line->placeholderText():area->placeholderText());
    const jint mode=(target->inputMethodHints().testFlag(Qt::ImhDigitsOnly)?1:0) | (area?2:0) |
                    (line && line->echoMode()!=QLineEdit::Normal?4:0) | (line==search?8:0);
    if(line) line->setProperty("remoteSearch",line==search);
    QObject::disconnect(editLifetime);
    field=target;
    const auto id=++editId;
    editLifetime=connect(target,&QObject::destroyed,qApp,[id]{
        if(id==editId) QJniObject::callStaticMethod<void>(editor,"close","(J)V",id);
    });
    QJniObject::callStaticMethod<void>(editor,"open",
        "(Landroid/content/Context;JLjava/lang/String;Ljava/lang/String;II)V",context.object(),id,
        hint.object<jstring>(),text.object<jstring>(),mode,jint(line?line->maxLength():512*1024));
    return true;
}

void Window::setupAndroidPlayback() {
    QJniEnvironment env;
    hasEditor=env.registerNativeMethods(editor,{
        {const_cast<char *>("finish"),const_cast<char *>("(JLjava/lang/String;)V"),
            reinterpret_cast<void *>(finishEdit)}
    });
    if(!env.registerNativeMethods(service,{
        {const_cast<char *>("control"),const_cast<char *>("(Ljava/lang/String;J)V"),
            reinterpret_cast<void *>(control)}
    })) return;
    player=this;
    connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){
        const bool visible=state!=Qt::ApplicationSuspended && state!=Qt::ApplicationHidden;
        setUpdatesEnabled(visible);
        if(visible) updateClock();
        // Android can recreate the surface after reporting the activity as
        // resumed. A paused player has no position ticks to repaint it later.
        if(state==Qt::ApplicationActive) {
            for(const int delay:{100,650}) QTimer::singleShot(delay,this,[this]{
                if(!updatesEnabled() || !isVisible()) return;
                update();
                if(auto *modal=qApp->activeModalWidget()) modal->update();
            });
        }
    });
    // Merge the temporary stopped/empty state during a change of track.
    auto *refresh=new QTimer(this);
    refresh->setInterval(40);
    refresh->setSingleShot(true);
    connect(this,&Window::playerChanged,refresh,[refresh]{refresh->start();});
    connect(this,&Window::seeked,refresh,[refresh]{refresh->start();});
    connect(refresh,&QTimer::timeout,this,[this]{
        const auto context=QNativeInterface::QAndroidApplication::context();
        if(!context.isValid()) return;
        const auto song=now();
        const bool pending=playJob || advanceAfterLoad.has_value() ||
            (media && media->mediaStatus()==QMediaPlayer::LoadingMedia && status()=="Stopped");
        // android.media.session.PlaybackState: STOPPED, PAUSED, PLAYING, BUFFERING.
        const jint state=song.isEmpty()?1:pending?6:status()=="Playing"?3:status()=="Paused"?2:1;
        const auto title=QJniObject::fromString(song["title"].toString().left(256));
        const auto artist=QJniObject::fromString(song["artist"].toString().left(256));
        QJniObject::callStaticMethod<void>(service,"publish",
            "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;JJZ)V",
            context.object(),state,title.object<jstring>(),artist.object<jstring>(),
            jlong(duration()),jlong(position()),jboolean(canSeek()));
    });
    connect(qApp,&QCoreApplication::aboutToQuit,this,[refresh]{
        refresh->stop();
        player.clear();
        QJniObject::callStaticMethod<void>(service,"finishPlayback","()V");
    });
}
