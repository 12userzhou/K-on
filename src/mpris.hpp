#pragma once
#include "window.hpp"
#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>

class PlayerBus final:public QObject {
    Q_OBJECT
public:
    explicit PlayerBus(Window *player);
    static bool raiseExisting();
    ~PlayerBus() override;
private:
    QString name;
};
class PlayerRoot final:public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanRaise READ yes CONSTANT)
    Q_PROPERTY(bool CanQuit READ yes CONSTANT)
    Q_PROPERTY(bool HasTrackList READ no CONSTANT)
    Q_PROPERTY(QString Identity READ title CONSTANT)
    Q_PROPERTY(QString DesktopEntry READ desktop CONSTANT)
    Q_PROPERTY(QStringList SupportedUriSchemes READ schemes CONSTANT)
    Q_PROPERTY(QStringList SupportedMimeTypes READ mimeTypes CONSTANT)
    Window *w;
public:
    PlayerRoot(QObject *parent,Window *p):QDBusAbstractAdaptor(parent),w(p){}
    bool yes() const {return true;}
    bool no() const {return false;}
    QString title() const {return "K-on";}
    QString desktop() const {return "qingyin";}
    QStringList schemes() const {return {"file"};}
    QStringList mimeTypes() const;
public slots:
    void Raise(){w->raisePlayer();}
    void Quit(){w->quitPlayer();}
};

class Transport final:public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ status)
    Q_PROPERTY(QString LoopStatus READ loop WRITE setLoop)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(double Rate READ rate WRITE setRate)
    Q_PROPERTY(double MinimumRate READ rate CONSTANT)
    Q_PROPERTY(double MaximumRate READ rate CONSTANT)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPlay)
    Q_PROPERTY(bool CanSeek READ canSeek)
    Q_PROPERTY(bool CanControl READ yes CONSTANT)
    Window *w;
    QVariantMap prev;
    QTimer publishTimer;
    QDBusObjectPath trackPath() const;
    QVariantMap state() const;
    void publish();
public:
    Transport(QObject *parent,Window *player);
    QString status() const {return w->status();}
    bool canPlay() const {return !w->queue.rows.isEmpty();}
    bool canGoNext() const {return canPlay() && (w->track<0 || w->queue.rows.size()>1 || w->queue.next>0);}
    bool canGoPrevious() const {return canPlay() && (w->track<0 || w->queue.rows.size()>1);}
    bool canSeek() const {return w->canSeek();}
    bool yes() const {return true;}
    double rate() const {return 1.;}
    void setRate(double n){if(n==0) Pause();}
    double volume() const {return w->volumeValue();}
    void setVolume(double n){w->setVolume(n);}
    QString loop() const {return w->mode()==2?"Track":w->mode()==1?"Playlist":"None";}
    void setLoop(const QString &s);
    bool shuffle() const {return w->mode()==3;}
    void setShuffle(bool b){if(b!=shuffle()) w->setMode(b?3:0);}
    QVariantMap metadata() const;
    qlonglong position() const {return w->position()*1000;}
public slots:
    void PlayPause(const QDBusMessage &message);
    void Play();
    void Pause();
    void Stop(){w->stop();}
    void Next(){if(canGoNext()) w->changeTrack(1,Window::Advance::Remote);}
    void Previous(){if(canGoPrevious()) w->changeTrack(-1,Window::Advance::Remote);}
    void Seek(qlonglong offset);
    void SetPosition(const QDBusObjectPath &path,qlonglong value);
    void OpenUri(const QString &uri,const QDBusMessage &message);
signals:
    void Seeked(qlonglong position);
};
