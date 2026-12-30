#pragma once
#include "widgets.hpp"
#include "covers.hpp"
#include <QAudioOutput>
#include <QComboBox>
#include <QDeadlineTimer>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <optional>

class ReadAhead;
struct Page {
    QString provider, op, title, query, channel;
    QString publicDevice;
    Obj item;
    QList<Obj> rows;
    int next=-1;
    int emptyPages=0;
    int scroll=0;
    bool viaLx=false;
};
class PlayerBus;
class QMediaDevices;
class QSystemTrayIcon;
class QMenu;
class LyricsPage;
class QHBoxLayout;
class QBoxLayout;
class QStackedWidget;
class Window final : public QWidget {
    Q_OBJECT
public:
    explicit Window(QWidget *parent=nullptr);
    ~Window() override;
#ifdef Q_OS_HARMONY
    void setupHarmonyPlayback();
#endif
    bool openFiles(const QStringList &paths, bool start=true);
    void raisePlayer();
#ifdef QINGYIN_DESKTOP
    void setupTray();
    void quitPlayer();
#endif
    enum class Advance { Manual, Automatic, Remote };
    void changeTrack(int delta, Advance cause=Advance::Manual);
    void toggle();
    void remoteControl(const QString &action, qint64 position=0);
    QString sessionStatus() const;
    void stop();
    void seek(qint64 ms);
    bool canSeek() const;
    void setMode(int id);
    QString status() const;
    qint64 position() const;
    qint64 duration() const;
    double volumeValue() const;
    void setVolume(double v);
    Obj now() const;
    int mode() const {return playMode;}
signals:
    void playerChanged();
    void seeked(qint64 ms);
protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
private:
    friend class GuiTests;
    friend class LocalTests;
    friend class EmbeddedTests;
    friend class Transport;
    friend class PlaylistTransfer;
    QString source;
    QString quality;
    QSettings settings;
#ifdef QINGYIN_DESKTOP
    QSystemTrayIcon *tray=nullptr;
    bool quitting=false;
    void addExitActions(QMenu &menu);
    bool backgroundAvailable() const;
#endif
#ifndef QINGYIN_LOCAL_ONLY
    Bridge bridge;
    void phoneSettings();
    void downloadTrack(Obj item);
    bool downloadable(const Obj &item) const;
    Obj lxRequest(const Obj &item,const QString &script,const QString &op) const;
    int cacheLimit() const;
    void setCacheLimit(int limit,bool clear=false);
    ReadAhead *ahead=nullptr;
    QHash<QString,QString> lxCatalogDevices;
    QHBoxLayout *catalogHeader=nullptr;
#ifdef QINGYIN_EMBEDDED
    friend class RemoteNavigation;
    bool television=false;
#ifdef QINGYIN_PHONE
    void openSettingsPage();
    QWidget *settingsPage=nullptr;
    void setupPhoneList();
#endif
    void setupNavigation();
    void enableTelevision();
    void openTelevisionMusic();
    QBoxLayout *headerRows=nullptr;
    QHBoxLayout *queryRow=nullptr;
#endif
    QLabel *brandName=nullptr;
    QPushButton *importButton=nullptr,*submitSearch=nullptr;
    void layoutCatalogHeader();
    void importPlaylist(const Obj &from={});
    void showImported();
    void openImported(const Obj &entry);
    void removeImported(const Obj &entry);
#endif
    QHash<QString, Obj> accounts;
    QSet<QString> expiredAccounts;
    QSet<QString> keyringBusy;
    QHash<QString,QDeadlineTimer> smsCooldown;
    Page page, queue;
    QList<Page> history;
    bool queueView=false, loading=false, failed=false, retryMore=false;
    bool queueFailed=false, pageCheckPending=false;
    RequestJob *listJob=nullptr, *playJob=nullptr, *loginJob=nullptr, *moreJob=nullptr;
    RequestJob *lyricJob=nullptr,*sourceJob=nullptr;
    QStackedWidget *pages=nullptr;
    LyricsPage *lyricsPage=nullptr;
    QPushButton *nowPlaying=nullptr;
    QString lyricKey;
    int playMode=0, track=-1;
    std::optional<QMediaPlayer::PlaybackState> advanceAfterLoad;
    quint64 playSerial=0, trackSerial=0;
    bool dragging=false, pausedSelection=false;
    QPointer<QDialog> loginDialog,sourceManager;
#ifndef QINGYIN_EMBEDDED
    QHash<QString,QProcess *> siteWindows;
#endif
    void openSite(const QString &provider);
    QMediaPlayer *media=nullptr;
    QAudioOutput *out=nullptr;
    QMediaDevices *devices=nullptr;
    QTimer routeTimer;
    struct StreamState {
        int retries=0;
        qint64 checkpoint=0,stableFrom=0;
        bool recovering=false,paused=false;
        QString quality,sourceId;
    } stream;
    bool retryStream();
    void pauseStream();
    void restoreStream();
    QByteArray preferredOutput;
    void refreshOutput();
    void outputMenu(QMenu *menu);
    QComboBox *platforms=nullptr,*lxCatalog=nullptr;
    QPushButton *loginButton=nullptr, *back=nullptr, *refresh=nullptr, *menuButton=nullptr, *more=nullptr;
    QPushButton *cta=nullptr, *previous=nullptr, *play=nullptr, *next=nullptr, *order=nullptr;
    QPushButton *queueButton=nullptr,*qualityButton=nullptr,*mute=nullptr;
    QLineEdit *search=nullptr;
    QLabel *heading=nullptr,*count=nullptr,*notice=nullptr,*emptyIcon=nullptr,*emptyTitle=nullptr,*emptyInfo=nullptr;
    QWidget *empty=nullptr;
    QListWidget *list=nullptr;
    Covers covers{this};
    QLabel *cardCover=nullptr;
    void updateCover();
    SongDelegate *delegate=nullptr;
    QLabel *title=nullptr,*detail=nullptr,*time=nullptr,*logo=nullptr;
    Seek *progress=nullptr,*volume=nullptr;
    QTimer bannerTimer;
    int previousVolume=65;
    QString actualQuality;
    QString emptyAction;
    QString deviceId(const QString &provider);
    Obj args(QString provider,QString op);
    void setup();
#ifdef Q_OS_ANDROID
    void setupAndroidPlayback();
    bool editWithRemote(QWidget *field);
    bool requestAudioFocus();
    bool backgroundPlayback();
#endif
    void resumeMedia();
    void showNotice(QString msg,int ms=6500);
    void updateAccount();
    void saveAuth(QString provider, const Obj &auth);
    void restoreAuth(QString provider);
    bool expireLogin(const QString &provider,const Obj &reply,const Obj &requestedAuth);
    void forgetAuth(const QString &provider);
    void clearAccountQueue(const QString &provider);
    void logout(QString provider);
    void login(QString provider, std::function<void()> after={});
    void accountMenu();
    void choose(QString provider);
    void displayChannel(const QString &provider);
    void home();
    void navigate(Page dest,bool remember=true);
    void goBack();
    void query(int offset=0);
    void runSearch();
    void browseBodian();
    void checkPageEnd();
    void sourceDialog();
    void refreshSources();
    void showSourceHome();
    QString selectedScript(const QString &provider,bool viaLx=false) const;
    bool saveScript(const QByteArray &script,const Obj &result);
    Obj scriptInfo(const QString &id) const;
    void updateSourceButton();
    Obj pageArgs(const Page &dest,int offset);
    static void appendPage(Page &dest,const Obj &result);
    void render(bool reset=false);
    void setEmpty(QString icon,QString main,QString info,QString button={},QString action={});
    void activate(int row);
    void enqueue(int row);
    void removeFromQueue(int row);
    void showQueue(bool on);
    void openDialog();
    bool openAudioUrls(const QList<QUrl> &urls,bool start);
    void selectTrack(int index, QMediaPlayer::PlaybackState state=QMediaPlayer::PlayingState);
    void loadCurrent();
    void startMedia(QUrl url, bool paused=false);
    void failPlayback(const QString &reason);
    void updatePlayer();
    void updateCard();
    void showLyrics(bool on);
    void updateLyrics(bool reload=false);
    void chooseLyrics();
    void loadLyricFile(const QString &path);
    void updateClock();
    void expandQueue();
    void refreshActive();
};
