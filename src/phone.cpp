#include "window.hpp"
#include <QApplication>
#include <QListWidget>
#include <QScrollBar>
#include <QTouchEvent>
#include <QMouseEvent>

namespace {
// Handle a finger sequence as a unit. No synthetic click after scrolling,
// including drags that return to the original row or hit the list boundary.
class TrackTouch final : public QObject {
    QListWidget *list;
    QPersistentModelIndex down;
    QPoint start;
    int offset=0;
    bool moving=false,held=false,touch=false,mouse=false;
    QTimer hold;
    std::function<void(int,bool)> tap;
public:
    TrackTouch(QListWidget *view,std::function<void(int,bool)> action)
        :QObject(view),list(view),tap(std::move(action)) {
        view->viewport()->setAttribute(Qt::WA_AcceptTouchEvents);
        view->viewport()->installEventFilter(this);
        hold.setSingleShot(true);
        connect(&hold,&QTimer::timeout,this,[this]{
            if(!down.isValid() || moving) return;
            held=true;
            emit list->customContextMenuRequested(start);
        });
    }
    bool eventFilter(QObject *target,QEvent *e) override {
        if(target!=list->viewport()) return false;
        bool begin=false,end=false;
        QPoint pos;
        switch(e->type()) {
        case QEvent::TouchCancel:
        case QEvent::Hide:
            hold.stop();down=QModelIndex();moving=true;touch=mouse=false;
            return e->type()==QEvent::TouchCancel;
        case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd: {
            e->accept();
            begin=e->type()==QEvent::TouchBegin;
            end=e->type()==QEvent::TouchEnd;
            touch=!end;mouse=false;
            const auto points=static_cast<QTouchEvent *>(e)->points();
            if(points.size()!=1) {
                moving=true;hold.stop();down=QModelIndex();return true;
            }
            pos=points.first().position().toPoint();
            break;
        }
        case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove: case QEvent::MouseButtonRelease: {
            auto *event=static_cast<QMouseEvent *>(e);
            if(touch || event->source()==Qt::MouseEventSynthesizedByQt) return true;
            begin=e->type()==QEvent::MouseButtonPress || e->type()==QEvent::MouseButtonDblClick;
            end=e->type()==QEvent::MouseButtonRelease;
            if((begin || end) && event->button()!=Qt::LeftButton) return false;
            if(!begin && !mouse) return end;
            mouse=!end;
            pos=event->position().toPoint();
            e->accept();
            break;
        }
        default:return false;
        }
        auto *bar=list->verticalScrollBar();
        if(begin) {
            moving=held=false;
            start=pos;offset=bar->value();down=list->indexAt(pos);
            if(list->contextMenuPolicy()==Qt::CustomContextMenu) hold.start(550);
            return true;
        }
        if(held) return true;
        if((pos-start).manhattanLength()>=qBound(6,QApplication::startDragDistance(),12)) moving=true;
        if(moving) {
            hold.stop();
            bar->setValue(offset+start.y()-pos.y());
        }
        if(end) {
            hold.stop();
            const auto index=down;
            down=QModelIndex();
            const int edge=list->viewport()->width()-46;
            if(!moving && index.isValid() && index==list->indexAt(pos) && offset==bar->value()
               && (start.x()>=edge)==(pos.x()>=edge))
                tap(index.row(),pos.x()>=edge);
        }
        return true;
    }
};
}

void setupLyricTouch(QListWidget *lines) {
    new TrackTouch(lines,[lines](int row,bool){emit lines->itemClicked(lines->item(row));});
}

void Window::setupPhoneList() {
    new TrackTouch(list,[this](int row,bool edge){
        if(edge && list->item(row)->data(Qt::UserRole).toJsonObject()["kind"]!="playlist") {
            if(queueView) removeFromQueue(row);
            else enqueue(row);
        } else activate(row);
    });
}

#include "readahead.hpp"
#include "phone.hpp"
#include "spotify.hpp"
#include "appconfirmation.hpp"
#include <QDesktopServices>
#include <QFrame>
#include <QMenu>
#include <QScroller>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

void Window::openSettingsPage() {
    if(settingsPage) return;
    auto *screen=new QWidget;
    settingsPage=screen;
    screen->setObjectName("settingsPage");
    auto *layout=new QVBoxLayout(screen);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    auto *bar=new QHBoxLayout;
    bar->setContentsMargins(16,4,10,4);
    auto *heading=new QLabel("设置");
    heading->setObjectName("brand");
    bar->addWidget(heading,1);
    auto *close=new QPushButton("返回");
    close->setObjectName("dismiss");
    close->setFixedSize(76,42);
    bar->addWidget(close);
    layout->addLayout(bar);
    connect(close,&QPushButton::clicked,this,&Window::goBack);
    auto *scroll=new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(scroll->viewport(),QScroller::TouchGesture);
    auto *content=new QWidget;
    content->setObjectName("dialogBody");
    scroll->setWidget(content);
    layout->addWidget(scroll,1);
    auto *body=new QVBoxLayout(content);
    body->setContentsMargins(14,4,14,16);
    body->setSpacing(8);
    auto section=[body](const QString &name){
        auto *label=new QLabel(name);
        label->setObjectName("title");
        body->addWidget(label);
        auto *panel=new QFrame;
        panel->setObjectName("settingsGroup");
        auto *rows=new QVBoxLayout(panel);
        rows->setSpacing(2);
        rows->setContentsMargins(10,6,10,6);
        body->addWidget(panel);
        return rows;
    };
    auto action=[screen](QVBoxLayout *group,QString title,auto callback){
        auto *button=new QPushButton(title);
        button->setObjectName("settingsAction");
        button->setMinimumHeight(44);
        button->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        group->addWidget(button);
        QObject::connect(button,&QPushButton::clicked,screen,callback);
        return button;
    };
    auto *playback=section("播放");
    auto choice=[playback](QString text,const QStringList &items) {
        auto *row=new QHBoxLayout;
        auto *label=new QLabel(text);
        row->addWidget(label,1);
        auto *box=choiceBox();
        box->setAccessibleName(text);
        box->addItems(items);
        box->setMinimumSize(136,40);
        row->addWidget(box);
        playback->addLayout(row);
        return box;
    };
    const QStringList qualities={"standard","high","lossless"};
    auto *sound=choice("首选音质",{"标准","高品质","无损"});
    auto *mode=choice("播放顺序",{"顺序播放","列表循环","单曲循环","随机播放"});
    connect(sound,&QComboBox::activated,screen,[this,qualities](int i){
        quality=qualities.at(i);
        settings.setValue("quality",quality);
        updatePlayer();
    });
    connect(mode,&QComboBox::activated,this,&Window::setMode);
    action(playback,"播放设备",[this]{
        QMenu menu(this);
        outputMenu(&menu);
        menu.exec(mapToGlobal(rect().center()));
    });
    auto *buffer=section("自动播放缓存");
    auto *meter=new QLabel;
    meter->setObjectName("fine");
    buffer->addWidget(meter);
    auto *line=new QHBoxLayout;
    auto *capacity=new QSpinBox;
    capacity->setRange(0,2048);
    capacity->setValue(cacheLimit());
    capacity->setSuffix(" MiB");
    capacity->setAccessibleName("缓存容量");
    capacity->setMinimumHeight(40);
    capacity->setButtonSymbols(QAbstractSpinBox::NoButtons);
    capacity->setInputMethodHints(Qt::ImhDigitsOnly);
    line->addWidget(capacity,1);
    auto *save=new QPushButton("保存");
    save->setObjectName("soft");
    auto *clear=new QPushButton("清理");
    for(auto *b:{save,clear}) {b->setMinimumHeight(42);line->addWidget(b);}
    buffer->addLayout(line);
    auto *hint=new QLabel("边播边预读，切歌后释放。设为 0 关闭。");
    hint->setObjectName("fine");
    hint->setWordWrap(true);
    buffer->addWidget(hint);
    auto refresh=[=]{
        sound->setCurrentIndex(qualities.indexOf(quality));
        mode->setCurrentIndex(playMode);
        meter->setText(cacheLimit()?QString("已预读 %1 MiB  /  上限 %2 MiB")
            .arg(double(ahead?ahead->available():0)/Phone::MiB,0,'f',1).arg(cacheLimit()):"预读已关闭");
    };
    refresh();
    auto *timer=new QTimer(screen);
    connect(timer,&QTimer::timeout,screen,refresh);
    timer->start(600);
    connect(save,&QPushButton::clicked,screen,[=]{
        capacity->interpretText();
        setCacheLimit(capacity->value());
        capacity->clearFocus();
        hint->setText(settings.status()!=QSettings::NoError?"本次已应用，保存失败。":
            cacheLimit()?"已保存。边播边预读，切歌后释放。":"已关闭自动预读。");
        refresh();
    });
    connect(clear,&QPushButton::clicked,screen,[=]{
        setCacheLimit(cacheLimit(),true);
        hint->setText("已清理可释放的缓存，下载文件已保留。");
        refresh();
    });
    auto *data=section("同步与音源");
    action(data,"多设备同步",[=]{
        phoneSettings();
        if(auto *sync=findChild<QDialog *>("syncDialog"))
            connect(sync,&QDialog::finished,screen,[=]{capacity->setValue(cacheLimit());refresh();});
    });
    action(data,"LX Music 音源",[this]{sourceDialog();});
    auto *download=action(data,"下载当前歌曲",[this]{goBack();downloadTrack(now());});
    auto *files=section("歌单与本地文件");
    action(files,"导入歌单",[this]{goBack();importPlaylist();});
    action(files,"已导入的本机歌单",[this]{goBack();showImported();});
    if(source=="bd") action(files,"浏览波点公开歌单",[this]{goBack();browseBodian();});
    if(!queueView && page.op=="imported")
        action(files,"删除此本机歌单",[this]{goBack();removeImported(page.item);});
    action(files,"选择本地音频",[this]{goBack();openDialog();});
    auto *lyrics=action(files,"选择本地歌词",[this]{goBack();chooseLyrics();});
    auto availability=[this,download,lyrics]{
        download->setEnabled(!now().isEmpty() && now()["provider"]!="local");
        lyrics->setEnabled(!now().isEmpty());
    };
    availability();
    connect(this,&Window::playerChanged,screen,availability);
    auto *accounts=section("账号与平台");
    if(source!="lx") action(accounts,nameOf(source)+"账号",[this]{goBack();accountMenu();});
    action(accounts,"Spotify 登录",[this]{
        auto *dialog=new SpotifyLogin(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
#ifdef Q_OS_ANDROID
    if(!AppConfirmation::clientPackage(source).isEmpty())
        action(accounts,"打开本机"+nameOf(source),[this]{
            goBack();
            if(!AppConfirmation::launchClient(source)) showNotice("无法打开"+nameOf(source)+"，请检查是否已安装。");
            else showNotice("客户端登录不会自动同步到轻音。");
        });
    if((source=="kw" || source=="mg" || source=="kg" || source=="kugou") && webLoginAvailable(source))
        action(accounts,"在独立窗口登录和使用官网",[this]{goBack();openSite(source);});
#endif
    if(!siteOf(source).isEmpty())
        action(accounts,"打开"+nameOf(source)+"官网",[this]{QDesktopServices::openUrl(QUrl(siteOf(source)));});
    body->addStretch();
    pages->addWidget(screen);
    connect(pages,&QStackedWidget::currentChanged,screen,[this,screen]{
        if(pages->currentWidget()==screen || screen!=settingsPage) return;
        settingsPage=nullptr;
        pages->removeWidget(screen);
        screen->deleteLater();
    });
    pages->setCurrentWidget(screen);
    close->setFocus();
}
