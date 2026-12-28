#include "window.hpp"
#include <QApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QPointer>
#include <QTimer>

namespace {
constexpr auto service="org/qingyin/player/PlaybackService";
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

void Window::setupAndroidPlayback() {
    QJniEnvironment env;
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
