#include "window.hpp"
#include "lyrics.hpp"
#ifdef QINGYIN_EMBEDDED
#include "spotify.hpp"
#include "tvfiles.hpp"
#ifdef Q_OS_ANDROID
#include "appconfirmation.hpp"
#include "websession.hpp"
#endif
#endif
#include <utility>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QScroller>
#include <QShortcut>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {
QLabel *label(QString text,QString id="fine") {
    auto l=new QLabel(text); l->setTextFormat(Qt::PlainText); l->setObjectName(id);
    return l;
}
QPushButton *button(QString text,QString id={},QString tip={}) {
    auto b=new QPushButton(text); b->setCursor(Qt::PointingHandCursor); b->setObjectName(id);
    b->setAutoDefault(false);
    if(!tip.isEmpty()) {b->setToolTip(tip);b->setAccessibleName(tip);}
    return b;
}
QPushButton *iconBtn(QString name,QString tip,int size=19) {
    auto b=button("","icon",tip); b->setFixedSize(32,32);
    b->setIcon(glyph(name,colors().second,size)); b->setIconSize({size,size}); return b;
}
QWidget *divider() {
    auto w=new QWidget(); w->setObjectName("line");w->setFixedHeight(1);return w;
}
QHBoxLayout *row(int gap=8) {
    auto r=new QHBoxLayout();r->setContentsMargins(0,0,0,0);r->setSpacing(gap);return r;
}
}

Window::Window(QWidget *parent) : QWidget(parent)
#ifndef QINGYIN_LOCAL_ONLY
    , bridge(this)
#endif
{
    setObjectName("root");
    setWindowTitle("轻音");
    setWindowIcon(QIcon(":/qingyin.svg"));
    setAcceptDrops(true);
    setStyleSheet(::styleSheet(colors()));
#ifdef Q_OS_ANDROID
    setupAndroidPlayback();
#elif defined(Q_OS_HARMONY)
    setupHarmonyPlayback();
#endif
#ifdef QINGYIN_LOCAL_ONLY
    setMinimumSize(300,300);
    resize(settings.value("size",QSize(390,670)).toSize().expandedTo(minimumSize()));
    source="local";
    setup();
    page.provider=page.op=source;
    page.title="本地音乐";
    render(true);
#else
#ifdef QINGYIN_EMBEDDED
    setMinimumSize(300,280);
    resize(390,670);
#else
    setMinimumSize(650,400);
    resize(settings.value("size",QSize(790,530)).toSize().expandedTo(minimumSize()));
#endif
    source=settings.value("platform","kg").toString();
    if(!providerIds().contains(source)) source="kg";
    quality=settings.value("quality","high").toString();
    if(quality!="standard" && quality!="lossless") quality="high";
    setup();
#ifdef QINGYIN_KEYRING
    for(const auto &p:providerIds())
        if(supportsLogin(p) && settings.value(p+"/remember",false).toBool()) restoreAuth(p);
#endif
    choose(source);
#endif
    updatePlayer();
#ifdef QINGYIN_EMBEDDED
    setupNavigation();
#endif
}
Window::~Window() {
#ifndef QINGYIN_LOCAL_ONLY
#ifndef QINGYIN_EMBEDDED
    for(auto *site:siteWindows) {
        site->disconnect(this);
        site->closeWriteChannel();
        if(!site->waitForFinished(1400)) {site->kill();site->waitForFinished(800);}
    }
#endif
    for(auto job:{&listJob,&playJob,&loginJob,&moreJob,&lyricJob,&sourceJob}) bridge.abort(*job);
#endif
    if(media) {media->disconnect(this);media->stop();}
}
void Window::setup() {
    const auto c=colors();
    auto outer=new QVBoxLayout(this); outer->setSpacing(0);outer->setContentsMargins(0,0,0,0);
    pages=new QStackedWidget;
    outer->addWidget(pages,1);
    auto catalog=new QWidget;
    auto contents=new QVBoxLayout(catalog);
    contents->setContentsMargins(0,0,0,0);
    contents->setSpacing(0);
    pages->addWidget(catalog);
    auto top=row(13);top->setContentsMargins(20,16,20,15);
    auto brand=row(8);
    logo=label("");logo->setPixmap(QIcon(":/qingyin.svg").pixmap(30,30));
    auto *name=label("轻音","brand");
    brand->addWidget(logo);brand->addWidget(name);
    top->addLayout(brand);top->addSpacing(3);
#ifdef QINGYIN_LOCAL_ONLY
    top->addStretch();
    auto *chooseFiles=button("选择音频…","soft");
    chooseFiles->setIcon(glyph("folder",c.accent,17));
    chooseFiles->setMinimumHeight(36);
    connect(chooseFiles,&QPushButton::clicked,this,&Window::openDialog);
    top->addWidget(chooseFiles);
#else
    catalogHeader=top;
    brandName=name;
    platforms=choiceBox();
    platforms->setAccessibleName("音乐平台");
    platforms->setCursor(Qt::PointingHandCursor);
    platforms->setMinimumWidth(142);
    for(const auto &p:providerIds()) platforms->addItem(nameOf(p),p);
    connect(platforms,&QComboBox::activated,this,[this](int i){choose(platforms->itemData(i).toString());});
#ifdef QINGYIN_EMBEDDED
    platforms->setMinimumWidth(122);
    platforms->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    top->addWidget(platforms,1);
#else
    top->addWidget(platforms);
#endif
    search=new QLineEdit;search->setMaxLength(180);search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索歌曲或歌手"); search->setAccessibleName("搜索歌曲或歌手");
    search->setMinimumWidth(140);
    auto searchAction=search->addAction(glyph("search",c.muted,18),QLineEdit::LeadingPosition);
    connect(searchAction,&QAction::triggered,this,&Window::runSearch);
    connect(search,&QLineEdit::returnPressed,this,&Window::runSearch);
#ifndef QINGYIN_EMBEDDED
    top->addWidget(search,1);
#endif
    loginButton=button("登录","soft");loginButton->setFixedHeight(34);
    loginButton->setIcon(glyph("user",c.accent,16));loginButton->setMaximumWidth(121);
    connect(loginButton,&QPushButton::clicked,this,&Window::accountMenu);
    top->addWidget(loginButton);
    menuButton=iconBtn("menu","更多 · 本地文件与音源",20);
    updateSourceButton();
    connect(menuButton,&QPushButton::clicked,this,[this]{
#ifdef QINGYIN_PHONE
        if(!television) {openSettingsPage();return;}
#endif
        QMenu menu(this);
        menu.addAction(glyph("list",colors().accent,17),"导入歌单…",[this]{importPlaylist();});
        menu.addAction("已导入的本机歌单",this,&Window::showImported);
        if(source=="bd") menu.addAction("浏览波点公开歌单",this,&Window::browseBodian);
        if(!queueView && page.op=="imported")
            menu.addAction("删除此本机歌单…",[this]{removeImported(page.item);});
        menu.addSeparator();
#ifdef QINGYIN_EMBEDDED
        if(television) menu.addAction(glyph("folder",colors().second,17),"电视音乐目录",this,&Window::openTelevisionMusic);
#endif
        QString audioTitle="选择本地音频…";
#ifndef QINGYIN_EMBEDDED
        audioTitle+="\tCtrl+O";
#endif
#ifdef QINGYIN_EMBEDDED
        if(!television || TvFiles::hasDocumentPicker())
#endif
            menu.addAction(glyph("folder",colors().second,17),audioTitle,this,&Window::openDialog);
#ifdef QINGYIN_EMBEDDED
        if(!television)
#endif
        {
            menu.addAction("缓存与同步…",this,&Window::phoneSettings);
            menu.addAction("下载当前歌曲…",[this,item=now()]{downloadTrack(item);});
        }
        outputMenu(menu.addMenu("播放设备"));
        menu.addAction("选择本地歌词…",this,&Window::chooseLyrics)->setEnabled(!now().isEmpty());
#ifndef QINGYIN_EMBEDDED
        menu.addAction("用文件管理器打开音乐文件夹",[this]{
            auto dir=QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
            if(!QFileInfo(dir).isDir()) dir=QDir::homePath();
            if(!QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
                showNotice("无法打开文件管理器。请将本地音乐拖入轻音。");
            else showNotice("从文件管理器把音乐文件拖入轻音即可播放。",4500);
        });
#endif
        menu.addAction("LX Music 音源…",this,&Window::sourceDialog);
        menu.addAction("Spotify 登录…",[this]{
#ifdef QINGYIN_EMBEDDED
            auto *dialog=new SpotifyLogin(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->open();
#else
#ifdef Q_OS_WIN
            auto program=QCoreApplication::applicationDirPath()+"/K-on-Spotify.exe";
#else
            auto program=QCoreApplication::applicationDirPath()+"/qingyin-spotify";
#endif
            if(!QProcess::startDetached(program,{})) showNotice("无法启动 Spotify 登录窗口，请检查安装文件。");
#endif
        });
        menu.addSeparator();
#ifdef Q_OS_ANDROID
        if(!television && !AppConfirmation::clientPackage(source).isEmpty())
            menu.addAction("打开本机"+nameOf(source),[this]{
                if(!AppConfirmation::launchClient(source)) showNotice("无法打开"+nameOf(source)+"，请检查是否已安装。");
                else showNotice("客户端登录不会自动同步到轻音。");
            });
#endif
#if !defined(QINGYIN_EMBEDDED) || defined(Q_OS_ANDROID)
        if((source=="kw" || source=="mg" || source=="kg" || source=="kugou") && webLoginAvailable(source))
            menu.addAction("在独立窗口登录和使用官网",[this]{openSite(source);});
#endif
        menu.addAction("打开"+nameOf(source)+"官网",[this]{QDesktopServices::openUrl(QUrl(siteOf(source)));});
#ifdef QINGYIN_DESKTOP
        addExitActions(menu);
#endif
        menu.exec(menuButton->mapToGlobal(QPoint(menuButton->width()-menu.sizeHint().width(),menuButton->height()+3)));
    });
    top->addWidget(menuButton);
#endif
#ifdef QINGYIN_EMBEDDED
    headerRows=new QBoxLayout(QBoxLayout::TopToBottom);
    headerRows->setSpacing(0);
    headerRows->addLayout(top);
    queryRow=row(6);
    queryRow->setContentsMargins(12,0,12,8);
    queryRow->addWidget(search,1);
    submitSearch=button("搜索","soft");
    submitSearch->setMinimumHeight(36);
    connect(submitSearch,&QPushButton::clicked,this,&Window::runSearch);
    queryRow->addWidget(submitSearch);
    headerRows->addLayout(queryRow);
    contents->addLayout(headerRows);
#else
    contents->addLayout(top);
#endif
    contents->addWidget(divider());

    auto body=new QVBoxLayout;body->setContentsMargins(18,9,18,6);body->setSpacing(4);
    auto bar=row(7);
#ifdef QINGYIN_EMBEDDED
    body->setContentsMargins(10,5,10,4);
    bar->setSpacing(3);
#endif
    heading=label("我的歌单","heading");heading->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);
    count=label("","muted");
    back=iconBtn("back","返回   Alt+←");connect(back,&QPushButton::clicked,this,&Window::goBack);
    bar->addWidget(back);bar->addWidget(heading);bar->addWidget(count);
#ifdef QINGYIN_EMBEDDED
    bar->setStretch(1,1);
#endif
#ifndef QINGYIN_LOCAL_ONLY
    refresh=iconBtn("refresh","刷新   F5",16);connect(refresh,&QPushButton::clicked,this,[this]{query();});
    lxCatalog=choiceBox();
    lxCatalog->setAccessibleName("LX Music 搜索曲库");
    lxCatalog->setToolTip("在音源支持的公开曲库中搜索");
    lxCatalog->setMinimumWidth(140);
    connect(lxCatalog,&QComboBox::activated,this,[this]{
        settings.setValue("lxCatalog",lxCatalog->currentData());
        const auto term=search->text();
        home();
        if(!term.trimmed().isEmpty()) {search->setText(term);runSearch();}
    });
    bar->addWidget(refresh);
#ifndef QINGYIN_EMBEDDED
    bar->addStretch();
#endif
    bar->addWidget(lxCatalog);
    importButton=button("导入歌单");
    importButton->setIcon(glyph("plus",c.accent,16));
    importButton->setAccessibleName("导入歌单");
    connect(importButton,&QPushButton::clicked,this,[this]{importPlaylist();});
    bar->addWidget(importButton);
#else
    bar->addStretch();
    auto *chooseLrc=button("选择歌词…");
    chooseLrc->setAccessibleName("为当前歌曲选择本地歌词");
    chooseLrc->hide();
    connect(this,&Window::playerChanged,chooseLrc,[this,chooseLrc]{chooseLrc->setVisible(!now().isEmpty());});
    connect(chooseLrc,&QPushButton::clicked,this,&Window::chooseLyrics);
    bar->addWidget(chooseLrc);
#endif
    body->addLayout(bar);
    notice=label("","warn");notice->setWordWrap(true);notice->hide();
    outer->addWidget(notice);
    bannerTimer.setSingleShot(true);
    connect(&bannerTimer,&QTimer::timeout,notice,&QWidget::hide);

    empty=new QWidget();auto blank=new QVBoxLayout(empty);blank->setSpacing(9);blank->setContentsMargins(6,0,6,12);
    emptyIcon=label("");emptyTitle=label("","hero");emptyInfo=label("","fine");emptyInfo->setWordWrap(true);
    cta=button("登录","primary");
    blank->addStretch(4);
    for(auto l:{emptyIcon,emptyTitle,emptyInfo}){l->setAlignment(Qt::AlignCenter);blank->addWidget(l);}
    blank->addSpacing(5);blank->addWidget(cta,0,Qt::AlignHCenter);blank->addStretch(5);
#ifdef QINGYIN_EMBEDDED
    blank->setContentsMargins(6,0,6,2);
    blank->setSpacing(6);
    empty->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Ignored);
#endif
    body->addWidget(empty,1);
    connect(cta,&QPushButton::clicked,this,[this]{
        if(emptyAction=="open") openDialog();
        else if(emptyAction=="home") goBack();
#ifndef QINGYIN_LOCAL_ONLY
        else if(emptyAction=="site") openSite(source);
        else if(emptyAction=="login") login(source);
        else if(emptyAction=="discover") browseBodian();
        else if(emptyAction=="retry") query(retryMore?page.next:0);
        else if(emptyAction=="sources") sourceDialog();
#endif
    });

    list=new QListWidget;list->setUniformItemSizes(true);list->setMouseTracking(true);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
#if defined(QINGYIN_COMPACT) && !defined(QINGYIN_PHONE)
    QScroller::grabGesture(list->viewport(),QScroller::TouchGesture);
#endif
#ifndef QINGYIN_LOCAL_ONLY
    connect(list->verticalScrollBar(),&QScrollBar::valueChanged,this,&Window::checkPageEnd);
    connect(list->verticalScrollBar(),&QScrollBar::rangeChanged,this,&Window::checkPageEnd);
#endif
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setAccessibleName("曲目与歌单");list->viewport()->installEventFilter(this);
    delegate=new SongDelegate(list);list->setItemDelegate(delegate);
#ifdef QINGYIN_PHONE
    setupPhoneList();
#elif defined(QINGYIN_COMPACT)
    connect(list,&QListWidget::itemClicked,this,[this](auto *item){activate(list->row(item));});
#else
    connect(list,&QListWidget::itemDoubleClicked,this,[this](auto *item){activate(list->row(item));});
#endif
    list->installEventFilter(this);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(list,&QListWidget::customContextMenuRequested,this,[this](QPoint point){
        auto item=list->itemAt(point);if(!item) return;
        int i=list->row(item);
        bool folder=item->data(Qt::UserRole).toJsonObject()["kind"]=="playlist";
        QMenu menu(this);
        menu.addAction(folder?"打开歌单":"播放",[this,i]{activate(i);});
#ifndef QINGYIN_LOCAL_ONLY
        if(folder) {
            const auto playlist=item->data(Qt::UserRole).toJsonObject();
            menu.addAction("导入到其他平台…",[this,playlist]{importPlaylist(playlist);});
            if(playlist.contains("saved")) menu.addAction("删除本机歌单…",[this,playlist]{removeImported(playlist);});
        }
        const auto song=item->data(Qt::UserRole).toJsonObject();
#ifdef QINGYIN_EMBEDDED
        if(!television)
#endif
        if(!folder && song["provider"]!="local") {
            menu.addAction("下载歌曲…",[this,song]{downloadTrack(song);});
        }
#endif
        if(!folder && !queueView) menu.addAction("加入播放队列",[this,i]{enqueue(i);});
        if(queueView) menu.addAction("从队列移除",[this,i]{removeFromQueue(i);});
        menu.exec(list->viewport()->mapToGlobal(point));
    });
    body->addWidget(list,1);
#ifndef QINGYIN_LOCAL_ONLY
    more=button("重新加载下一页","soft");body->addWidget(more,0,Qt::AlignHCenter);
    connect(more,&QPushButton::clicked,this,[this]{if(queueView) expandQueue();else query(page.next);});
#endif
    contents->addLayout(body,1);

    auto seekRow=row(10);seekRow->setContentsMargins(20,0,20,0);
    progress=new Seek;progress->setRange(0,10000);progress->setFixedHeight(18);
    progress->setAccessibleName("播放进度");
    time=label("0:00 / 0:00","muted");time->setMinimumWidth(78);time->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    seekRow->addWidget(progress,1);seekRow->addWidget(time);outer->addLayout(seekRow);
    connect(progress,&QSlider::sliderPressed,this,[this]{dragging=true;});
    connect(progress,&QSlider::sliderReleased,this,[this]{dragging=false;seek(duration()*progress->value()/10000);});
    connect(progress,&QSlider::sliderMoved,this,[this](int n){
        if(!progress->isSliderDown()) seek(duration()*n/10000);
        else time->setText(stamp(duration()*n/10000)+" / "+stamp(duration()));
    });
    connect(progress,&QSlider::actionTriggered,this,[this](int a){
        if(a!=QAbstractSlider::SliderMove && !dragging) seek(duration()*progress->sliderPosition()/10000);
    });

    auto transport=row(6);transport->setContentsMargins(19,8,19,16);
#ifdef QINGYIN_COMPACT
    transport->setContentsMargins(8,6,8,12);
    transport->setSpacing(3);
#endif
    nowPlaying=button("","nowPlaying","正在播放 · 打开歌词   Ctrl+I");
    nowPlaying->setCheckable(true);
    nowPlaying->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    connect(nowPlaying,&QPushButton::clicked,this,&Window::showLyrics);
    auto card=new QHBoxLayout(nowPlaying);
    card->setContentsMargins(5,1,4,1);card->setSpacing(7);
    auto note=cardCover=label("");
    note->setFixedSize(36,36);
    note->setAlignment(Qt::AlignCenter);
    note->setAccessibleName("歌曲封面");
    delegate->cover=[this](const Obj &item){return covers.image(item);};
    connect(&covers,&Covers::changed,this,[this]{updateCover();list->viewport()->update();});
    note->setPixmap(glyph("music",c.accent,23).pixmap(23,23));
    note->setAttribute(Qt::WA_TransparentForMouseEvents);
    card->addWidget(note);
    auto info=new QVBoxLayout;info->setSpacing(2);
    title=label("未在播放","title");detail=label("","muted");
    for(auto l:{title,detail}) {
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
        l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        info->addWidget(l);
    }
    card->addLayout(info,1);
#ifdef QINGYIN_COMPACT
    auto *lyricsHint=label("歌词","fine");
    lyricsHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    card->addWidget(lyricsHint);
    auto *songRow=row();
    songRow->setContentsMargins(14,0,14,0);
    songRow->addWidget(nowPlaying);
    outer->addLayout(songRow);
#else
    transport->addWidget(nowPlaying,1);
#endif
    nowPlaying->installEventFilter(this);
    previous=iconBtn("prev","上一首   Ctrl+←",21);next=iconBtn("next","下一首   Ctrl+→",21);
    play=button("","play","播放 / 暂停   空格");play->setIconSize({22,22});play->setFixedSize(42,42);
    connect(previous,&QPushButton::clicked,this,[this]{changeTrack(-1);});
    connect(next,&QPushButton::clicked,this,[this]{changeTrack(1);});
    connect(play,&QPushButton::clicked,this,&Window::toggle);
    auto control=row(11);control->addWidget(previous);control->addWidget(play);control->addWidget(next);
#ifdef QINGYIN_COMPACT
    control->setSpacing(10);
#endif
    order=iconBtn("order","播放顺序");
    connect(order,&QPushButton::clicked,this,[this]{
        QMenu menu(this);
        QStringList options={"顺序播放","列表循环","单曲循环","随机播放"};
        for(int i=0;i<options.size();++i) {
            auto a=menu.addAction(options[i],[this,i]{setMode(i);});
            a->setCheckable(true);a->setChecked(i==playMode);
        }
        menu.exec(order->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
    });
#ifndef QINGYIN_LOCAL_ONLY
    qualityButton=button("音质","","下次播放使用的音质");
    connect(qualityButton,&QPushButton::clicked,this,[this]{
        QMenu menu(this);
        const QStringList keys={"standard","high","lossless"},names={"标准","高品质","无损"};
        for(int i=0;i<3;i++) {
            auto a=menu.addAction(names[i],[this,key=keys[i]]{
                quality=key;settings.setValue("quality",key);updatePlayer();
                if(!now().isEmpty() && now()["provider"]!="local") showNotice("新的音质偏好会在下次播放时生效。",2800);
            });a->setCheckable(true);a->setChecked(quality==keys[i]);
        }
        menu.exec(qualityButton->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
    });
#endif
    queueButton=iconBtn("list","播放队列   Ctrl+L");queueButton->setCheckable(true);
    connect(queueButton,&QPushButton::clicked,this,&Window::showQueue);
    mute=iconBtn("volume","静音");
    volume=new Seek;volume->setRange(0,100);volume->setValue(qBound(0,settings.value("volume",65).toInt(),100));
    volume->setFixedWidth(72);volume->setAccessibleName("音量");
    connect(volume,&QSlider::valueChanged,this,[this](int n){
        if(out) out->setVolume(n/100.f);
        volume->setToolTip(QString("%1%").arg(n));
        mute->setIcon(glyph(n?"volume":"mute",colors().second));
        emit playerChanged();
    });
    connect(mute,&QPushButton::clicked,this,[this]{
        if(volume->value()) {previousVolume=volume->value();volume->setValue(0);}
        else volume->setValue(previousVolume);
    });
    auto options=row(6);
    options->addStretch();
#ifdef QINGYIN_COMPACT
    for(auto *button:{previous,next,order,queueButton}) {
        button->setProperty("touch",true);
        button->setFixedSize(40,40);
    }
    auto left=row();
    left->addWidget(order);
#ifdef QINGYIN_EMBEDDED
    left->setSpacing(1);
    qualityButton->setStyleSheet("padding:0 3px; min-height:38px;");
    left->addWidget(qualityButton);
#endif
    left->addStretch();
    transport->addLayout(left,1);
#else
    options->addWidget(qualityButton);
    options->addWidget(order);
#endif
    transport->addLayout(control);
    options->addWidget(queueButton);
    options->addWidget(mute);options->addWidget(volume);
    transport->addLayout(options,1);
    outer->addLayout(transport);
    setMode(settings.value("mode",0).toInt());

    auto shortcut=[this](QKeySequence key,auto action){new QShortcut(key,this,action);};
    if(search) shortcut(QKeySequence::Find,[this]{showLyrics(false);search->setFocus();search->selectAll();});
    shortcut(QKeySequence("Ctrl+I"),[this]{nowPlaying->click();});
    shortcut(QKeySequence::Open,[this]{openDialog();});
    shortcut(QKeySequence("Ctrl+L"),[this]{showQueue(!queueView);});
    shortcut(QKeySequence("Alt+Left"),[this]{goBack();});
    shortcut(QKeySequence("Ctrl+Right"),[this]{changeTrack(1);});
    shortcut(QKeySequence("Ctrl+Left"),[this]{changeTrack(-1);});
    shortcut(QKeySequence("F5"),[this]{
        if(nowPlaying->isChecked()) updateLyrics(true);
#ifndef QINGYIN_LOCAL_ONLY
        else if(!refresh->isHidden()) query();
#endif
    });
    shortcut(QKeySequence("Esc"),[this]{if(search && search->hasFocus()) search->clearFocus();else goBack();});
    shortcut(QKeySequence(Qt::Key_Space),[this]{if(search && search->hasFocus())search->insert(" ");else toggle();});
}

#ifndef QINGYIN_LOCAL_ONLY
QString Window::deviceId(const QString &provider) {
    const auto key=provider+"/device";
    auto value=settings.value(key).toString();
    if (value.size()!=32) {
        value=QUuid::createUuid().toString(QUuid::Id128);
        settings.setValue(key,value);
    }
    return value;
}
Obj Window::args(QString p,QString op) {
    Obj q{{"provider",p},{"device",deviceId(p)},{"op",op}};
    if(op!="login" && op!="sms-send" && op!="web-auth" && accounts.contains(p)) q["auth"]=accounts.value(p);
    return q;
}
void Window::layoutCatalogHeader() {
#ifdef QINGYIN_EMBEDDED
    logo->setVisible(television && width()>=900);
    brandName->setVisible(television && width()>=900);
    catalogHeader->setContentsMargins(8,8,10,7);
    catalogHeader->setSpacing(5);
    const bool landscape=(width()>=570 && height()<520) || (television && width()>=760);
    headerRows->setDirection(landscape?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
    headerRows->setStretch(0,television && landscape?1:0);
    headerRows->setStretch(1,landscape?1:0);
    queryRow->setContentsMargins(landscape?0:12,landscape?7:0,12,8);
    emptyIcon->setVisible(height()>=440);
    emptyInfo->setVisible(height()>=385 || (landscape && now().isEmpty()));
    const int controlSize=television?42:36;
    menuButton->setFixedSize(controlSize,controlSize);
    loginButton->setFixedHeight(controlSize);
    if(source=="lx") loginButton->setText("添加音源");
    importButton->setVisible(lxCatalog->isHidden() || width()>=540);
    count->setVisible(width()>=375 && (lxCatalog->isHidden() || width()>=510));
    heading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    const int free=width()-34-(back->isHidden()?0:35)-(refresh->isHidden()?0:35)-
        (count->isHidden()?0:count->sizeHint().width()+3)-
        (importButton->isHidden()?0:importButton->sizeHint().width()+3)-
        (lxCatalog->isHidden()?0:qMax(lxCatalog->minimumWidth(),lxCatalog->sizeHint().width())+3);
    heading->setText(heading->fontMetrics().elidedText(heading->toolTip(),Qt::ElideRight,qMax(36,free)));
    submitSearch->setEnabled(search->isEnabled());
#else
    // The LX action mixes CJK and Latin text. Make room for the actual
    // font metrics before shrinking any interactive control.
    const int controls=platforms->minimumWidth()+search->minimumWidth()+
        loginButton->sizeHint().width()+menuButton->width();
    const int brandWidth=logo->sizeHint().width()+8+brandName->sizeHint().width();
    const bool compact=source=="lx" && width()<controls+brandWidth+2*20+4*13+3;
    const int inset=compact?10:20, gap=compact?7:13;
    catalogHeader->setContentsMargins(inset,16,inset,15);
    catalogHeader->setSpacing(gap);
    brandName->setVisible(!compact);
    logo->setVisible(!compact || width()>=controls+logo->sizeHint().width()+2*inset+4*gap+3);
#endif
}
void Window::updateAccount() {
    auto name=accounts.value(source)["name"].toString();
    loginButton->setMaximumWidth(source=="lx"?QWIDGETSIZE_MAX:121);
    loginButton->setIcon(glyph(source=="lx"?"plus":"user",colors().accent,16));
    search->setEnabled(source!="lx" || lxCatalog->count()>0);
    if(source=="lx") {
        loginButton->setEnabled(true);
        loginButton->setText("添加 LX Music 音源");
        layoutCatalogHeader();
        loginButton->setToolTip("导入、切换或删除 LX Music 音源");
        search->setPlaceholderText(search->isEnabled()?"搜索歌曲或歌手":"请先启用音源");
        search->setToolTip("使用所选曲库搜索，不向音源发送搜索词");
        return;
    }
    layoutCatalogHeader();
    search->setPlaceholderText(source=="kw"?"搜索歌曲或粘贴酷我歌单链接":
        source=="bili"?"搜索音乐区或输入 BV / AU 号":"搜索歌曲或歌手");
    search->setToolTip("搜索"+nameOf(source)+"，按回车开始   Ctrl+F");
    if(!supportsLogin(source)) {
        loginButton->setEnabled(true);
        loginButton->setText(webLoginAvailable(source)?"官网登录":"官网");
        loginButton->setToolTip("在官网使用"+nameOf(source)+"账号，登录仅对官网生效");
        return;
    }
    loginButton->setEnabled(!keyringBusy.contains(source));
    loginButton->setText(keyringBusy.contains(source)?"请稍候":expiredAccounts.contains(source)?"重新登录":name.isEmpty()?"登录":
                       loginButton->fontMetrics().elidedText(name,Qt::ElideRight,77));
    loginButton->setToolTip(name.isEmpty()?"登录"+nameOf(source):name+" · 管理登录");
}
#ifdef QINGYIN_KEYRING
void Window::saveAuth(QString p,const Obj &auth) {
    keyringBusy.insert(p);updateAccount();
    // A failed or interrupted replacement must never restore a previous account.
    settings.setValue(p+"/remember",false);
    settings.sync();
    const Obj verified{{"name",auth["name"]},{"session",auth["session"]}};
    bridge.keyring("store",p,verified,[this,p](const Obj &r){
        keyringBusy.remove(p);updateAccount();
        const bool ok=r["ok"].toBool();
        if(!accounts.contains(p)) {
            if(ok) forgetAuth(p);
            return;
        }
        settings.setValue(p+"/remember",ok);
        settings.sync();
        if(!ok) showNotice("系统密钥环不可用，这次登录只保留到退出轻音。");
    });
}
void Window::restoreAuth(QString p) {
    keyringBusy.insert(p);
    bridge.keyring("lookup",p,{},[this,p](const Obj &r){
        keyringBusy.remove(p);
        auto auth=r["auth"].toObject();
        if(r["ok"].toBool() && !auth["session"].toObject().isEmpty()) {
            accounts.insert(p,auth);
            if(source==p && page.op=="library" && !queueView) query();
        } else {
            showNotice(nameOf(p)+"的登录暂时无法恢复，请检查系统安全存储或重新登录。");
        }
        updateAccount();render();
    });
}
void Window::forgetAuth(const QString &p) {
    settings.setValue(p+"/remember",false);
    settings.sync();
    keyringBusy.insert(p);
    updateAccount();
    bridge.keyring("clear",p,{},[this,p](const Obj &r){
        keyringBusy.remove(p);
        updateAccount();
        // The empty library was showing a busy state while the keyring was clearing.
        if(source==p && page.op=="library" && !accounts.contains(p) && !queueView) render();
#if defined(Q_OS_ANDROID) || defined(Q_OS_HARMONY) || defined(Q_OS_WIN)
        if(!r["ok"].toBool()) showNotice("清除登录时出错，已停用自动登录。可在系统设置中清除轻音应用数据。",0);
#else
        if(!r["ok"].toBool()) showNotice("密钥环清理失败。可在系统密钥管理器中删除“轻音”对应条目。",0);
#endif
    });
}
#endif
void Window::clearAccountQueue(const QString &p) {
    // A queue can contain tracks added from other platforms. Preserve their
    // order, the current track and any unrelated pagination request.
    const bool detached=queue.provider==p && !queue.viaLx;
    const auto belongsToAccount=[&p](const Obj &row){
        return row["provider"]==p && !row["viaLx"].toBool();
    };
    if(detached) {
        bridge.abort(moreJob);
        advanceAfterLoad.reset();
        queueFailed=false;
    }
    int kept=0, active=-1;
    for(int i=0;i<queue.rows.size();++i) {
        if(belongsToAccount(queue.rows.at(i))) continue;
        if(i==track) active=kept;
        ++kept;
    }
    if(!detached && kept==queue.rows.size()) return;
    if(track>=0 && active<0) stop();
    QList<Obj> rows;
    rows.reserve(kept);
    for(const auto &row:std::as_const(queue.rows))
        if(!belongsToAccount(row)) rows.append(row);
    if(detached) queue=Page{};
    queue.rows=std::move(rows);
    track=active;
    if(queueView) render();
    updatePlayer();
}
bool Window::expireLogin(const QString &p,const Obj &r,const Obj &auth) {
    // An old request can finish after a new login. It must not remove that session.
    if(r["code"]!="auth-required" || auth.isEmpty() || accounts.value(p)!=auth) return false;
    accounts.remove(p);
    expiredAccounts.insert(p);
#ifdef QINGYIN_KEYRING
    if(!keyringBusy.contains(p)) forgetAuth(p);
#endif
    clearAccountQueue(p);
    if(source==p) {
        history.clear();
        if(page.op=="library" || page.op=="tracks") home();
        updateAccount();
    }
    showNotice(nameOf(p)+"登录已失效，请重新登录。",12000);
    return true;
}
void Window::logout(QString p) {
    if(keyringBusy.contains(p) && !accounts.contains(p)) return;
    accounts.remove(p);
    expiredAccounts.remove(p);
#ifdef QINGYIN_KEYRING
    if(!keyringBusy.contains(p)) forgetAuth(p);
#endif
    clearAccountQueue(p);
    history.clear();
    choose(p);
}
void Window::openSite(const QString &provider) {
#ifdef Q_OS_ANDROID
    const WebSession site(provider+"-site");
    if(site.siteOnly() && QNativeInterface::QAndroidApplication::isActivityContext()) {
        const auto context=QNativeInterface::QAndroidApplication::context();
        const auto url=QJniObject::fromString(site.entry().toString());
        const auto script=QJniObject::fromString(site.panelScript("web"));
        if(QJniObject::callStaticMethod<jboolean>("org/qingyin/player/PlatformLogin","launchSite",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
            context.object(),url.object(),script.object())) return;
    }
    if(!QDesktopServices::openUrl(QUrl(siteOf(provider)))) showNotice("无法打开官网。");
#elif defined(QINGYIN_EMBEDDED)
    if(!QDesktopServices::openUrl(QUrl(siteOf(provider)))) showNotice("无法打开浏览器。");
#else
    if((provider!="kw" && provider!="mg" && provider!="kg" && provider!="kugou") || !webLoginAvailable(provider)) {
        if(!QDesktopServices::openUrl(QUrl(siteOf(provider)))) showNotice("无法打开浏览器。");
        return;
    }
    if(siteWindows.contains(provider)) {
        showNotice("已打开"+nameOf(provider)+"官网，请切换到对应窗口。");return;
    }
    auto *process=new QProcess(this);
    siteWindows.insert(provider,process);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    auto clean=[this,provider,process](bool error){
        if(siteWindows.value(provider)!=process) return;
        siteWindows.remove(provider);
        process->deleteLater();
        if(error) showNotice("官网窗口未能正常运行，可在「更多」里打开系统浏览器。");
    };
    connect(process,&QProcess::finished,this,[clean](int code,QProcess::ExitStatus status){
        clean(code!=0 || status!=QProcess::NormalExit);
    });
    connect(process,&QProcess::errorOccurred,this,[clean](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart) clean(true);
    });
    process->start(QCoreApplication::applicationDirPath()+"/qingyin-login",{provider+"-site"});
#endif
}
void Window::accountMenu() {
    if(source=="lx") {sourceDialog();return;}
    if(!supportsLogin(source)) {openSite(source);return;}
    if(!accounts.contains(source)) {login(source);return;}
    QMenu menu(this);auto auth=accounts.value(source);
    menu.addAction(nameOf(source)+" · "+auth["name"].toString())->setEnabled(false);
    menu.addAction(source=="bili"?"我的收藏夹":"我的歌单",[this]{home();});
#ifdef QINGYIN_KEYRING
    menu.addAction("清除此设备的登录记录",[this]{forgetAuth(source);});
#endif
    menu.addSeparator();
    menu.addAction("退出当前账号",[this]{logout(source);});
    menu.exec(loginButton->mapToGlobal(QPoint(0,loginButton->height()+3)));
}

void Window::displayChannel(const QString &p) {
    source=p;
    refreshSources();
    platforms->setCurrentIndex(platforms->findData(p));
    updateAccount();
}
void Window::choose(QString p) {
    settings.setValue("platform",p);
    displayChannel(p);
    home();
}
void Window::home() {
    search->clear();history.clear();
    Page dest;dest.provider=source;dest.op="library";
    dest.title=!supportsLogin(source)?nameOf(source):source=="bili"?"我的收藏夹":"我的歌单";
    navigate(dest,false);
}
void Window::browseBodian() {
    if(source!="bd") return;
    Page dest;
    dest.provider="bd";
    dest.op="discover";
    dest.title="波点公开歌单";
    navigate(dest,page.op!="discover");
}
void Window::runSearch() {
    auto query=search->text().trimmed();
    if(query.isEmpty()) {home();return;}
    Page dest;dest.provider=source;dest.op="search";dest.query=query;dest.title="搜索结果";
    if(source=="lx") {
        if(lxCatalog->currentIndex()<0) {sourceDialog();return;}
        dest.provider=lxCatalog->currentData().toString();
        dest.viaLx=true;
    }
    navigate(dest,page.op!="search");
#ifdef QINGYIN_EMBEDDED
    if(television) {submitSearch->setFocus(Qt::TabFocusReason);return;}
#endif
    search->clearFocus();
}
#endif
void Window::showNotice(QString message,int ms) {
    notice->setText(message);notice->setVisible(!message.isEmpty());
    if(ms) bannerTimer.start(ms);
    else bannerTimer.stop();
}
void Window::navigate(Page dest,bool remember) {
    showLyrics(false);
    if(remember && !page.op.isEmpty() && (source!="local" || !page.rows.isEmpty())) {
        if(!queueView) page.scroll=list->verticalScrollBar()->value();
        if(history.size()>=6) history.pop_front();
        history.append(page);
    }
    queueView=false;loading=false;failed=false;retryMore=false;
    page=std::move(dest);showNotice("");
#ifndef QINGYIN_LOCAL_ONLY
    if(page.publicDevice.isEmpty() && (page.op=="discover" || page.item.value("publicList").toBool()))
        page.publicDevice=QUuid::createUuid().toString(QUuid::Id128);
    bridge.abort(listJob);
    // A saved playlist may belong to another platform. Use that platform's
    // login and search while viewing it, then restore the previous page.
    if(page.op=="imported") page.channel=page.provider;
    if(page.channel.isEmpty()) page.channel=source;
    if(page.channel!=source) displayChannel(page.channel);
    search->setText(page.query);
    if((page.op=="tracks" || page.op=="search" || page.op=="discover" || (page.op=="library" && accounts.contains(source))) &&
       page.rows.isEmpty()) {query();return;}
#endif
    render(true);
}
void Window::keyPressEvent(QKeyEvent *event) {
#ifdef QINGYIN_PHONE
    if(settingsPage && event->key()==Qt::Key_Back) {
        event->accept();
        if(!event->isAutoRepeat()) goBack();
        return;
    }
#endif
    if(event->key()==Qt::Key_Back && (nowPlaying->isChecked() || queueView || !history.isEmpty())) {
        event->accept();
        if(!event->isAutoRepeat()) goBack();
        return;
    }
#ifdef Q_OS_ANDROID
    if(event->key()==Qt::Key_Back && !event->isAutoRepeat() &&
       (status()!="Stopped" || playJob || stream.recovering) && backgroundPlayback()) {
        event->accept();
        return;
    }
#endif
    QWidget::keyPressEvent(event);
}
void Window::goBack() {
#ifdef QINGYIN_PHONE
    if(settingsPage) {pages->setCurrentIndex(0);menuButton->setFocus();return;}
#endif
    if(nowPlaying->isChecked()) {showLyrics(false);return;}
    if(queueView) {showQueue(false);return;}
    if(!history.empty()) navigate(history.takeLast(),false);
#ifndef QINGYIN_LOCAL_ONLY
    else if(page.op!="library") home();
#endif
}
#ifndef QINGYIN_LOCAL_ONLY
Obj Window::pageArgs(const Page &dest,int offset) {
    Obj q;
    if(dest.op=="discover" || (dest.op=="tracks" && dest.item["publicList"].toBool())) {
        // A public playlist remains anonymous even if the user signs in mid-page.
        q={{"provider",dest.provider},{"op",dest.op},{"device",dest.publicDevice}};
    } else if(dest.viaLx) {
        // Keep catalog pagination stable without reusing a signed-in device.
        auto &device=lxCatalogDevices[dest.provider];
        if(device.isEmpty()) device=QUuid::createUuid().toString(QUuid::Id128);
        q={{"provider",dest.provider},{"op",dest.op},{"device",device}};
    } else q=args(dest.provider,dest.op);
    q["offset"]=offset;
    if(!dest.query.isEmpty()) q["query"]=dest.query;
    if(!dest.item.isEmpty()) q["item"]=dest.item;
    return q;
}
void Window::appendPage(Page &dest,const Obj &result) {
    const auto previousSize=dest.rows.size();
    QSet<QString> seen;
    for(const auto &v:dest.rows) seen.insert(rowKey(v));
    for(const auto &v:result["items"].toArray()) {
        auto obj=v.toObject();
        if(obj.isEmpty()) continue;
        if(dest.viaLx) obj["viaLx"]=true;
        if(seen.contains(rowKey(obj))) continue;
        dest.rows.append(obj);
        seen.insert(rowKey(obj));
    }
    const int next=result["next"].toInt(-1);
    dest.emptyPages=dest.rows.size()==previousSize?dest.emptyPages+1:0;
    // A provider that ignores the cursor must not create an endless stream of workers.
    dest.next=next>qMax(0,dest.next) && next<=1000000 && dest.emptyPages<4 ? next : -1;
}
void Window::checkPageEnd() {
    if(pageCheckPending) return;
    pageCheckPending=true;
    QTimer::singleShot(0,this,[this]{
        pageCheckPending=false;
        const auto &view=queueView?queue:page;
        if(view.next<=0 || (queueView ? (moreJob || queueFailed) : (loading || failed))) return;
        const auto *bar=list->verticalScrollBar();
        if(!view.rows.isEmpty() && bar->maximum()-bar->value()>106) return;
        if(queueView) expandQueue();
        else query(page.next);
    });
}
void Window::query(int offset) {
    if(page.op=="local" || page.op=="imported" || page.op=="imports" ||
       offset<0 || (page.op=="library" && !accounts.contains(source))) return;
    bridge.abort(listJob);
    loading=true;failed=false;retryMore=offset>0;
    if(!offset) {page.rows.clear();page.next=-1;page.scroll=0;page.emptyPages=0;}
    else if(!queueView) page.scroll=list->verticalScrollBar()->value();
    showNotice(""); render();
    const auto request=pageArgs(page,offset);
    listJob=bridge.request(request,[this,offset,auth=request["auth"].toObject()](const Obj &r){
        listJob=nullptr;loading=false;
        if(!r["ok"].toBool()) {
            if(expireLogin(page.provider,r,auth)) {
                if(page.op=="search") {failed=true;render();}
                return;
            }
            failed=true;
            const auto error=Bridge::errorText(r,page.provider);
            if(!page.rows.isEmpty()||queueView) showNotice(error);
            render();
            if(!queueView && page.rows.isEmpty()) {
                if(r["code"]=="auth-required" && page.viaLx)
                    setEmpty("search","公开曲库需要验证","可切换其他曲库，或在对应平台登录后搜索。");
                else if(r["code"]=="auth-required" && !accounts.contains(source)) setEmpty("user","需要登录",error,"登录","login");
                else setEmpty("refresh","未能载入",error,"重试","retry");
            }
            return;
        }
        appendPage(page,r);
        if(!queueView) render(offset==0);
    });
}

#endif
void Window::setEmpty(QString icon,QString main,QString info,QString actionText,QString action) {
    emptyIcon->setPixmap(glyph(icon,colors().accent,42).pixmap(42,42));
    emptyTitle->setText(main);emptyInfo->setText(info);
    emptyAction=action;cta->setText(actionText);cta->setVisible(!actionText.isEmpty());
}
void Window::render(bool reset) {
    const Page &v=queueView ? queue : page;
    const bool folders=!queueView && page.op=="library";
    const bool busy=queueView ? moreJob!=nullptr : loading;
    auto text=queueView?QString("播放队列"):page.title;
    const bool showBack=queueView || !history.isEmpty() || (source!="local" && !folders);
    back->setVisible(showBack);
    heading->setText(heading->fontMetrics().elidedText(text,Qt::ElideRight,qMax(120,width()-430)));heading->setToolTip(text);
    const bool playlists=folders || (!v.rows.isEmpty() && v.rows.first()["kind"]=="playlist");
    count->setText(busy?"加载中…":v.rows.isEmpty()?QString():QString("%1%2").arg(v.rows.size()).arg(playlists?(v.provider=="bili"?" 个收藏夹":" 个歌单"):" 首"));
#ifdef QINGYIN_EMBEDDED
    if(television && !busy && !v.rows.isEmpty() && width()>=900 && source!="lx")
        count->setText("← 播放控制   → 更多    "+count->text());
#endif
    queueButton->setChecked(queueView && !nowPlaying->isChecked());
#ifndef QINGYIN_LOCAL_ONLY
    const bool publicImport=!queueView && source=="bd" && folders && !accounts.contains("bd");
    importButton->setText(publicImport?"导入公开歌单":"导入歌单");
    importButton->setAccessibleName(importButton->text());
    lxCatalog->setVisible(source=="lx" && !queueView && page.op!="local" && page.op!="imports" && lxCatalog->count()>0);
    refresh->setVisible(!queueView && page.op!="local" && page.op!="imports" && page.op!="imported" &&
                        (!folders||accounts.contains(source)));
    refresh->setEnabled(!busy);
    more->setVisible(v.next>0 && !v.rows.isEmpty() && (queueView?queueFailed:failed));
    more->setEnabled(!busy);
    layoutCatalogHeader();
#endif
    empty->setVisible(v.rows.isEmpty());list->setVisible(!v.rows.isEmpty());
    if(v.rows.isEmpty()) {
        list->clear();
        if(queueView) setEmpty("list","播放队列是空的","点歌曲右侧的 ＋ 加入队列。","返回","home");
#ifdef QINGYIN_LOCAL_ONLY
        else setEmpty("music","播放本地音乐","播放时轻触下方歌名查看歌词。","选择音频","open");
#else
        else if(loading || (folders&&keyringBusy.contains(source)&&!accounts.contains(source))) setEmpty("bars","正在载入…","");
        else if(page.op=="imports") setEmpty("list","还没有本机歌单","点「导入歌单」添加，也可以打开平台歌单再导入。");
        else if(folders && source=="lx") showSourceHome();
#ifdef QINGYIN_PHONE
        else if(folders && source=="kw" && !television)
            setEmpty("user","酷我音乐","在酷我官网登录和收听，账号仅在官网生效。也可直接搜索，或从更多中管理音源。","酷我官网登录","site");
#endif
        else if(folders && !supportsLogin(source))
            setEmpty("search","搜索"+nameOf(source),source=="kw"?
                "搜索歌曲或粘贴酷我公开歌单链接。账号与会员播放在官网窗口使用，轻音可选用已授权的 LX 音源。":
                "输入歌曲或歌手名。可导入获授权的音源播放，账号服务请在官网使用。","管理音源","sources");
        else if(folders && expiredAccounts.contains(source))
            setEmpty("user","登录已失效","重新登录"+nameOf(source)+"后即可继续使用。","重新登录","login");
        else if(folders && source=="bd" && !accounts.contains(source))
            setEmpty("music","波点音乐","可直接搜索或导入公开歌单。\n登录波点账号需用波点音乐确认。","浏览公开歌单","discover");
        else if(folders && !accounts.contains(source))
            setEmpty("music","听自己的歌单",source=="bili"?(webLoginAvailable(source)?"登录后查看收藏夹。支持扫码、官网短信与第三方授权。":"扫码查看收藏夹，或按 BV 号搜索。"):
                        source=="mg"?"在独立窗口使用咪咕官网登录，也可以先搜索歌曲。":
                        source=="kg"?"可用酷狗音乐概念版或手机 QQ 扫码登录。两版登录状态分别保存。":
                        source=="kugou"?"可用手机号验证码、手机 QQ 或酷狗 App 登录。两版登录状态分别保存。":
                        "登录"+nameOf(source)+"，或直接搜索歌曲。","登录","login");
        else if(failed) setEmpty("refresh","未能载入","请稍后重试。","重试","retry");
        else if(v.next>0) setEmpty("bars","正在载入…","");
        else if(v.op=="discover") setEmpty("list","暂无公开歌单","稍后可刷新列表，或直接导入歌单链接。","重试","retry");
        else if(v.op=="search") setEmpty("search","没有找到歌曲","试试其他歌名或歌手。");
        else setEmpty("list",folders?"还没有歌单":"歌单是空的","可以在上方搜索歌曲。");
#endif
    } else {
        const int oldPos=reset ? v.scroll : list->verticalScrollBar()->value();
        list->setUpdatesEnabled(false);
        // Retain the current item and scroll anchor when the next page arrives.
        if(reset || list->count()>v.rows.size()) list->clear();
        for(int i=0;i<list->count();++i) {
            if(list->item(i)->data(Qt::UserRole).toJsonObject()!=v.rows.at(i)) {
                list->clear();
                break;
            }
        }
        for(int i=list->count();i<v.rows.size();++i) {
            const auto &o=v.rows.at(i);
            auto item=new QListWidgetItem(o["title"].toString(),list);
            item->setData(Qt::UserRole,QVariant::fromValue(o));
            item->setData(Qt::AccessibleTextRole,o["title"].toString()+" "+infoOf(o));
        }
        list->setUpdatesEnabled(true);
        list->doItemsLayout();
        list->verticalScrollBar()->setValue(oldPos);
        if(queueView && reset && track>=0 && track<list->count()) list->scrollToItem(list->item(track));
#ifdef QINGYIN_EMBEDDED
        if(television && reset && !queueView &&
           ((page.op=="search" && submitSearch->hasFocus()) ||
            ((page.op=="discover" || page.item.value("publicList").toBool()) && !focusWidget()))) {
            list->setCurrentRow(0);
            list->setFocus(Qt::TabFocusReason);
        }
#endif
    }
    refreshActive();
#ifndef QINGYIN_LOCAL_ONLY
    if(v.next>0 && !busy) checkPageEnd();
#endif
}

bool Window::eventFilter(QObject *target,QEvent *event) {
    if(target==nowPlaying && event->type()==QEvent::Resize) updateCard();
#ifndef QINGYIN_PHONE
    if(target==list->viewport() && (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick)) {
        auto mouse=static_cast<QMouseEvent *>(event);
        if(mouse->button()!=Qt::LeftButton) return false;
        QPoint pos=mouse->position().toPoint();auto item=list->itemAt(pos);
        if(!item) return false;
        int i=list->row(item);
        if(!queueView && item->data(Qt::UserRole).toJsonObject()["kind"]=="playlist") {
            if(event->type()==QEvent::MouseButtonPress) activate(i);
            return true;
        }
        if(pos.x()>=list->viewport()->width()-46) {
            if(event->type()==QEvent::MouseButtonPress) {if(queueView) removeFromQueue(i);else enqueue(i);}
            return true;
        }
        if(pos.x()<42) {
            if(event->type()==QEvent::MouseButtonPress) activate(i);
            return true;
        }
    }
#endif
    if(target==list && event->type()==QEvent::KeyPress) {
        int key=static_cast<QKeyEvent *>(event)->key();
        if(key==Qt::Key_Return || key==Qt::Key_Enter) {activate(list->currentRow());return true;}
        if(key==Qt::Key_Delete && queueView) {removeFromQueue(list->currentRow());return true;}
        if(key==Qt::Key_Plus && !queueView) {enqueue(list->currentRow());return true;}
    }
    return QWidget::eventFilter(target,event);
}
#ifdef QINGYIN_EMBEDDED
void Window::openTelevisionMusic() {
    if(!openFiles(TvFiles::paths({"*"}),false)) {
        showNotice("电视音乐目录中没有可播放的音频。"+TvFiles::instructions(),14000);
        return;
    }
    list->setCurrentRow(0);
    list->setFocus(Qt::TabFocusReason);
}
#endif
void Window::openDialog() {
#ifdef QINGYIN_EMBEDDED
    if(television && !TvFiles::hasDocumentPicker()) {openTelevisionMusic();return;}
#endif
    // A portal can stay open while a media controller sends Quit. Keep the
    // main event loop in charge of both the window and the chooser lifetime.
    if(auto *existing=findChild<QFileDialog *>("audioChooser")) {
        if(existing->isVisible()) {existing->raise();existing->activateWindow();return;}
    }
#ifdef Q_OS_ANDROID
    auto *chooser=new QFileDialog(this,"选择本地音乐");
    chooser->setSupportedSchemes({"file","content"});
    chooser->setMimeTypeFilters({"audio/*"});
#else
    auto *chooser=new QFileDialog(this,"选择本地音乐",
        QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
        "音乐文件 (*.mp3 *.flac *.wav *.ogg *.opus *.aac *.m4a *.wma *.aiff *.alac *.ape)");
#endif
    chooser->setObjectName("audioChooser");
    chooser->setAttribute(Qt::WA_DeleteOnClose);
    chooser->setFileMode(QFileDialog::ExistingFiles);
    // The widget-based picker emits filesSelected, while native document
    // pickers can return non-file URLs. Read the final selection once.
    connect(chooser,&QDialog::accepted,this,[this,chooser]{
        const auto urls=chooser->selectedUrls();
        if(!urls.isEmpty()) openAudioUrls(urls,true);
    });
    chooser->open();
}
bool Window::openFiles(const QStringList &paths,bool start) {
    QList<QUrl> urls;
    for(const auto &path:paths) urls<<QUrl::fromLocalFile(path);
    return openAudioUrls(urls,start);
}
bool Window::openAudioUrls(const QList<QUrl> &urls,bool start) {
    Page dest;dest.op=dest.provider="local";dest.title="本地音乐";
    for(const auto &url:urls) {
#ifdef Q_OS_ANDROID
        // Keep the system picker's grant attached to its original document URI.
        if(url.isValid() && url.scheme()=="content" && !url.host().isEmpty()) {
            const auto path=url.toString(QUrl::FullyEncoded);
            QFileInfo file(path);
            const auto name=file.completeBaseName().section('/',-1);
            dest.rows.append({{"provider","local"},{"id",path},{"document",true},
                {"title",name.isEmpty()?QString("所选音频"):name},{"artist","本地文件"}});
            continue;
        }
#endif
        if(!url.isLocalFile()) continue;
        QFileInfo file(url.toLocalFile());
        if(!file.isFile() || !file.isReadable()) continue;
        const auto suffix=file.suffix().toLower();
        static const QSet<QString> valid={"mp3","flac","wav","ogg","opus","aac","m4a","wma","aiff","alac","ape"};
        if(!valid.contains(suffix)) continue;
        dest.rows.append({{"provider","local"},{"id",file.canonicalFilePath()},{"title",file.completeBaseName()},
                          {"artist","本地文件"},{"album",suffix.toUpper()}});
    }
    if(dest.rows.isEmpty()) {showNotice("没有找到支持的音频文件。");return false;}
    navigate(dest);
    if(start) activate(0);
    return true;
}
void Window::dragEnterEvent(QDragEnterEvent *e) {
    if(e->mimeData()->hasUrls()) {
        for(const auto &url:e->mimeData()->urls()) if(url.isLocalFile()) {e->acceptProposedAction();break;}
    }
}
void Window::dropEvent(QDropEvent *e) {
    QStringList paths;
    for(const auto &url:e->mimeData()->urls()) if(url.isLocalFile()) paths<<url.toLocalFile();
    if(!paths.empty()) {e->acceptProposedAction();openFiles(paths);}
}
void Window::raisePlayer() {
    if(isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}
void Window::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
#ifdef QINGYIN_EMBEDDED
    for(auto *sheet:findChildren<QDialog *>(QString(),Qt::FindDirectChildrenOnly))
        if(!sheet->isWindow() && sheet->isVisible()) sheet->setGeometry(rect());
#endif
    if(!play || !volume) return;
#ifndef QINGYIN_LOCAL_ONLY
    layoutCatalogHeader();
#endif
    volume->setVisible(width()>=700);
    mute->setVisible(width()>=500);
#ifndef QINGYIN_EMBEDDED
    if(heading) {
        const auto text=queueView?QString("播放队列"):page.title;
        heading->setText(heading->fontMetrics().elidedText(text,Qt::ElideRight,qMax(120,width()-430)));
    }
#endif
    updatePlayer();
}
void Window::closeEvent(QCloseEvent *e) {
    for(auto *dialog:findChildren<QDialog *>("syncDialog")) dialog->reject();
    if(sourceManager) sourceManager->reject();
    if(loginDialog) loginDialog->reject();
    for(auto *chooser:findChildren<QFileDialog *>("audioChooser")) chooser->reject();
    for(auto *chooser:findChildren<QFileDialog *>("lyricChooser")) chooser->reject();
    if(!isMaximized() && !isFullScreen()) settings.setValue("size",size());
    settings.setValue("volume",volume->value());
    settings.setValue("mode",playMode);settings.sync();
#ifdef QINGYIN_DESKTOP
    if(!quitting && backgroundAvailable() && settings.value("closeToTray",true).toBool()) {
        e->ignore();
        hide();
        return;
    }
#endif
    showLyrics(false);
    QWidget::closeEvent(e);
}
