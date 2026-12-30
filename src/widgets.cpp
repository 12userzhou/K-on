#include "widgets.hpp"
#include <QApplication>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QStyleHints>
#include <QCache>
#include <QComboBox>
#include <QDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#ifdef QINGYIN_EMBEDDED
#include <QLabel>
#include <QPointer>
#include <QScroller>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#endif

#ifdef QINGYIN_EMBEDDED
// On touch screens, a short tap can open and immediately dismiss a native
// combo popup. A modal list also gives long song titles room to wrap.
namespace {
class TouchChoice final: public QComboBox {
    QPointer<QDialog> choices;
    bool pressed=false;
protected:
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton) {QComboBox::mousePressEvent(e);return;}
        pressed=true;
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton) {QComboBox::mouseReleaseEvent(e);return;}
        const bool open=pressed && rect().contains(e->position().toPoint());
        pressed=false;
        e->accept();
        if(open) showPopup();
    }
public:
    void showPopup() override {
        if(!count() || !isEnabled()) return;
        if(choices) {choices->raise();return;}
        auto *root=window();
        const bool embedded=root->objectName()=="root" && !root->property("television").toBool()
                            && !QApplication::activeModalWidget();
        auto *dialog=new QDialog(embedded?root:this);
        if(embedded) {
            dialog->setWindowFlags(Qt::Widget);
            dialog->setAutoFillBackground(true);
            // The sheet is a sibling of the page so destroying the picker
            // must explicitly dismiss it and disconnect its handlers.
            connect(this,&QObject::destroyed,dialog,&QObject::deleteLater);
        }
        dialog->setObjectName("choiceDialog");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        if(!embedded) choices=dialog;
        const auto title=accessibleName().isEmpty()?QString("请选择"):accessibleName();
        dialog->setWindowTitle(title);
        auto *layout=new QVBoxLayout(dialog);
        layout->setContentsMargins(12,8,12,12);
        auto *bar=new QHBoxLayout;
        auto *heading=new QLabel(title);
        heading->setObjectName("heading");
        heading->setTextFormat(Qt::PlainText);
        bar->addWidget(heading,1);
        auto *cancel=new QPushButton("取消");
        cancel->setAutoDefault(false);
        cancel->setObjectName("dismiss");
        cancel->setFixedSize(76,42);
        bar->addWidget(cancel);
        layout->addLayout(bar);
        auto *list=new QListWidget;
        list->setObjectName("touchChoices");
        list->setAccessibleName(title);
        list->setWordWrap(true);
        list->setTextElideMode(Qt::ElideNone);
        list->setResizeMode(QListView::Adjust);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        QScroller::grabGesture(list->viewport(),QScroller::TouchGesture);
        for(int i=0;i<count();++i) list->addItem(itemText(i));
        list->setCurrentRow(currentIndex());
        layout->addWidget(list,1);
        auto choose=[this,dialog,list](QListWidgetItem *item){
            const int i=list->row(item);
            if(choices!=dialog || i<0 || i>=count() || itemText(i)!=item->text()) return;
            dialog->accept();
            setCurrentIndex(i);
            emit activated(i);
        };
        connect(list,&QListWidget::itemClicked,this,choose);
        connect(list,&QListWidget::itemActivated,this,choose);
        connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
        connect(dialog,&QDialog::finished,this,[this]{
            choices.clear();
            QComboBox::hidePopup();
        });
        if(embedded) {
            auto *page=static_cast<QWidget *>(this);
            while(page->parentWidget()!=root) page=page->parentWidget();
            connect(dialog,&QDialog::finished,page,[page]{page->setEnabled(true);});
            connect(dialog,&QDialog::finished,this,[this]{setFocus();});
            if(auto *parentDialog=qobject_cast<QDialog *>(page))
                connect(parentDialog,&QDialog::finished,dialog,&QDialog::reject);
            dialog->setGeometry(root->rect());
            // Disabling a combo invokes hidePopup(). Publish the sheet afterwards.
            page->setEnabled(false);
            choices=dialog;
            dialog->show();
            dialog->raise();
        } else {
            auto fit=[this,dialog]{
                dialog->resize(QSize(480,580).boundedTo(screen()->availableGeometry().size()).boundedTo(window()->size()));
            };
            connect(screen(),&QScreen::availableGeometryChanged,dialog,fit,Qt::QueuedConnection);
            fit();
            dialog->open();
        }
        list->setFocus();
        QTimer::singleShot(0,list,[list]{if(list->currentItem()) list->scrollToItem(list->currentItem());});
    }
    void hidePopup() override {
        if(choices) choices->reject();
        else QComboBox::hidePopup();
    }
};
}
#endif

QComboBox *choiceBox() {
#ifdef QINGYIN_EMBEDDED
    return new TouchChoice;
#else
    auto *choice=new QComboBox;
    choice->setView(new QListView);
    return choice;
#endif
}

bool confirmAction(QWidget *parent,const QString &title,const QString &message,const QString &accept) {
#ifdef QINGYIN_PHONE
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto *body=dialogBody(&dialog,{420,300});
    auto *cancel=new QPushButton("取消");
    cancel->setAutoDefault(false);
    pinDismiss(&dialog,cancel);
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    for(auto text:{title,message}) {
        auto *line=new QLabel(text);
        line->setTextFormat(Qt::PlainText);
        line->setWordWrap(true);
        body->addWidget(line);
    }
    auto *confirm=new QPushButton(accept);
    confirm->setAutoDefault(false);
    confirm->setMinimumHeight(44);
    body->addWidget(confirm);
    QObject::connect(confirm,&QPushButton::clicked,&dialog,&QDialog::accept);
    cancel->setFocus();
    return dialog.exec()==QDialog::Accepted;
#else
    QMessageBox box(QMessageBox::Question,title,message,QMessageBox::Yes|QMessageBox::Cancel,parent);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Cancel);
    box.button(QMessageBox::Cancel)->setText("取消");
    box.button(QMessageBox::Yes)->setText(accept);
#ifdef QINGYIN_EMBEDDED
    for(auto *button:box.buttons()) button->setMinimumSize(76,44);
#endif
    return box.exec()==QMessageBox::Yes;
#endif
}

QVBoxLayout *dialogBody(QDialog *dialog,QSize preferred) {
#ifdef QINGYIN_EMBEDDED
    auto *frame=new QVBoxLayout(dialog);
    frame->setContentsMargins(0,0,0,0);
    auto *scroll=new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto *body=new QWidget;
    body->setObjectName("dialogBody");
    scroll->setWidget(body);
    frame->addWidget(scroll);
    QScroller::grabGesture(scroll->viewport(),QScroller::TouchGesture);
    const auto fit=[dialog,preferred] {
        if(!dialog->isWindow() && dialog->parentWidget()) {
            dialog->setGeometry(dialog->parentWidget()->rect());
            return;
        }
        auto available=dialog->screen()->availableGeometry().size();
        if(dialog->parentWidget()) available=available.boundedTo(dialog->parentWidget()->size());
        dialog->resize(preferred.boundedTo(available));
    };
    QObject::connect(dialog->screen(),&QScreen::availableGeometryChanged,dialog,fit,Qt::QueuedConnection);
    fit();
    auto *layout=new QVBoxLayout(body);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setContentsMargins(12,14,12,12);
    return layout;
#else
    Q_UNUSED(preferred)
    return new QVBoxLayout(dialog);
#endif
}

#ifdef QINGYIN_PHONE
void pinDismiss(QDialog *dialog,QPushButton *button) {
    auto *layout=static_cast<QVBoxLayout *>(dialog->layout());
    auto *line=new QHBoxLayout;
    line->setContentsMargins(10,3,10,0);
    line->addStretch();
    button->setObjectName("dismiss");
    button->setFixedSize(76,42);
    line->addWidget(button);
    layout->insertLayout(0,line);
}
#endif

Colors colors() {
    const bool dark=qApp->styleHints()->colorScheme()==Qt::ColorScheme::Dark ||
        (qApp->styleHints()->colorScheme()==Qt::ColorScheme::Unknown &&
         qApp->palette().color(QPalette::Window).lightness()<120);
    if(dark) return {"#171c1f","#20262a","#2d3438","#eff5f4","#b3c0c2","#95a4a8","#323c40",
                     "#252e32","#65d8b7","#1c3c35","#11816b","#ffca8a"};
    return {"#ffffff","#f4f6f7","#ffffff","#1c2a30","#4c606b","#708089","#e6eaeb",
            "#f3f7f7","#06745f","#e7f5f0","#087961","#ac4a1a"};
}

QString styleSheet(const Colors &c) {
    auto sheet=QString(R"(
        QWidget { color: @text; font-size: 14px; }
        QWidget#root, QDialog, QWidget#dialogBody, QScrollArea { background: @bg; }
        QLabel { background: transparent; }
        QLabel#brand { font-size: 19px; font-weight: 700; }
        QLabel#heading { font-size: 17px; font-weight: 650; }
        QLabel#hero { font-weight: 600; font-size: 18px; }
        QLabel#title { font-weight: 600; }
        QLabel#fine { color: @second; font-size: 13px; }
        QLabel#muted { color: @muted; font-size: 12px; }
        QLabel#warn { color: @warning; background: @panel; border-radius: 7px; padding: 6px 10px; font-size: 13px; }
        QWidget#line { background: @line; }
        QFrame#settingsGroup { background:@panel; border-radius:12px; }
        QPushButton#settingsAction {text-align:left; color:@text; font-size:14px; padding:0 4px;}
        QPushButton#settingsAction:disabled {color:@muted;}
        QFrame#settingsGroup QSpinBox {background:@inner; border-radius:8px; padding:0 8px;}
        QFrame#settingsGroup QComboBox {background:@inner;}
        QFrame#tabs { background: @panel; border: 1px solid @line; border-radius: 10px; }
        QPushButton { border:none; background:transparent; color:@second; border-radius:7px;
                      padding:0 9px; min-height:30px; font-size:13px; }
        QPushButton:hover {background:@hover; color:@text;}
        QPushButton:pressed {background:@line;}
        QPushButton:focus {border: 1px solid @accent;}
        QPushButton#tab { padding:0 12px; font-size:14px; min-height:30px; }
        QPushButton#tab:checked {background:@inner; color:@accent; font-weight:600; }
        QPushButton#tab:checked:hover {background:@selected;}
        QPushButton#soft:disabled {background:@panel;color:@muted;}
        QPushButton#primary:disabled {background:@panel;color:@muted;}
        QComboBox {background:@panel; border:1px solid @line; border-radius:9px;
                   padding:0 10px; min-height:34px; color:@accent; font-weight:600;}
        QComboBox:hover, QComboBox:focus {border-color:@accent;}
        QComboBox::drop-down {border:0; width:23px; padding-right:4px;}
        QComboBox::down-arrow {image:url(:/dropdown.svg); width:16px; height:16px;}
        QComboBox QAbstractItemView {background:@bg; color:@text; border:1px solid @line;
                                     selection-background-color:@selected; selection-color:@accent; outline:0;}
        QComboBox QAbstractItemView::item {min-height:32px; padding:0 6px;}
        QPushButton#primary {background:@active; color:#ffffff; font-weight:600; padding:0 22px; min-height:36px;}
        QPushButton#primary:hover, QPushButton#play:hover {background:#11967a;}
        QPushButton#play {background:@active; border-radius:21px; padding:0; min-height:42px;}
        QPushButton#icon {padding:0; min-height:32px;}
        QPushButton#icon[touch="true"] {min-height:40px;}
        QPushButton#nowPlaying {padding:0; min-height:42px; text-align:left;}
        QPushButton#nowPlaying:checked {background:@selected;}
        QPushButton#icon:checked { background:@selected; color:@accent; }
        QPushButton#soft {background:@selected; color:@accent; padding:0 12px;}
        QPushButton:disabled { color:@muted; }
        QLineEdit { background:@panel; border:1px solid @line; border-radius:9px;
                    padding:0 9px; min-height:36px; selection-background-color:@active; }
        QLineEdit:focus {border:1px solid @accent; background:@bg;}
        QPlainTextEdit {background:@panel; border:1px solid @line; border-radius:9px;
                        selection-background-color:@active; padding:6px;}
        QPlainTextEdit:focus {border-color:@accent; background:@bg;}
        QProgressBar {background:@line; border:none; border-radius:2px;}
        QProgressBar::chunk {background:@accent; border-radius:2px;}
        QListWidget#importPreview::item {padding:6px 4px; border-radius:5px;}
        QListWidget#importPreview::item:selected {background:@selected; color:@accent;}
        QListWidget#touchChoices::item {min-height:32px; padding:9px 10px; border-radius:8px;}
        QListWidget#touchChoices::item:selected {background:@selected; color:@accent; font-weight:600;}
        QListWidget {background:@bg; border:none; outline:0; }
        QListWidget#lyricLines {font-size:16px;}
        QListWidget#lyricLines::item {padding:7px 0; border-radius:7px;}
        QListWidget#lyricLines::item:hover {background:@hover;}
        QListWidget#sourceChoices::item {padding:0 6px; border-radius:6px;}
        QListWidget#sourceChoices::item:selected {background:@selected; color:@accent;}
        QScrollBar:vertical {background:transparent;width:7px;margin:0;}
        QScrollBar::handle:vertical {background:@line;min-height:36px;border-radius:3px;}
        QScrollBar::handle:vertical:hover {background:@muted;}
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {height:0;}
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {background:none;}
        QSlider::groove:horizontal { height:4px; background:@line; border-radius:2px; }
        QSlider::sub-page:horizontal { background:@accent; border-radius:2px; }
        QSlider::handle:horizontal {width:10px; margin:-3px 0; border-radius:5px; background:@accent;}
        QSlider::handle:horizontal:disabled {background:@line;}
        QMenu {background:@bg; color:@text; padding:5px; border:1px solid @line;}
        QMenu::item {padding:7px 16px; border-radius:5px;}
        QMenu::item:selected {background:@selected; color:@accent;}
        QMenu::separator {height:1px; background:@line; margin:4px;}
        QCheckBox {font-size:13px;}
        QToolTip {color:@text; background-color:@bg; border:1px solid @line; padding:5px;}
    )").replace("@bg",c.bg).replace("@text",c.text).replace("@second",c.second).replace("@muted",c.muted)
      .replace("@line",c.line).replace("@hover",c.hover).replace("@panel",c.panel).replace("@inner",c.inner)
      .replace("@accent",c.accent).replace("@active",c.active).replace("@selected",c.selected).replace("@warning",c.warning);
#ifdef QINGYIN_EMBEDDED
    sheet+="QMenu::item {padding:11px 16px;}";
#endif
    return sheet;
}

QIcon glyph(const QString &name,const QString &color,int size) {
    static const QHash<QString,QString> paths{
        {"play","M7 4L20 12 7 20Z"},{"pause","M6 4H9V20H6Z M15 4H18V20H15Z"},
        {"prev","M6 5V19 M18 5L8 12 18 19Z"},{"next","M18 5V19 M6 5L16 12 6 19Z"},
        {"search","M17 10.5 A6.5 6.5 0 1 1 4 10.5 A6.5 6.5 0 1 1 17 10.5 M15.5 15.5L21 21"},
        {"user","M16 8A4 4 0 1 1 8 8A4 4 0 1 1 16 8 M5 20C5 13 19 13 19 20"},
        {"folder","M3 8V5Q3 4 4 4H9L12 7H20Q21 7 21 8V18Q21 20 19 20H5Q3 20 3 18Z M3 10H21"},
        {"back","M14 5L7 12 14 19"},{"forward","M9 6L15 12 9 18"},
        {"plus","M5 12H19M12 5V19"},{"remove","M6 6L18 18M18 6L6 18"},
        {"menu","M4 6H20M4 12H20M4 18H20"},
        {"list","M3 5H20M3 11H13M3 17H10 M19 8V18A3 2.4 0 1 1 16 15.6H19M19 8L22 9"},
        {"music","M9 17V5L20 3V15M9 17A3 2.5 0 1 1 6 14.5H9M20 15A3 2.5 0 1 1 17 12.5H20M9 9L20 7"},
        {"bars","M4 10V15M9 5V20M14 8V17M19 4V13"},
        {"volume","M3 9H7L12 5V19L7 15H3Z M16 9Q19 12 16 15 M19 6Q24 12 19 18"},
        {"mute","M3 9H7L12 5V19L7 15H3Z M16 9L22 15 M22 9L16 15"},
        {"order","M3 6H20M3 12H20M3 18H20M17 15L20 18 17 21"},
        {"loop","M4 11V9Q4 6 7 6H20L17 3M20 6L17 9M20 13V15Q20 18 17 18H4L7 21M4 18L7 15"},
        {"single","M3 11V8Q3 5 7 5H20L17 2M21 13V16Q21 19 17 19H4L7 22M10 10L12 9V15"},
        {"random","M3 6H5C10 6 13 18 18 18H21L18 15M21 18L18 21M3 18H5Q7 18 10 15M14 9Q16 6 18 6H21L18 3M21 6L18 9"},
        {"refresh","M20 5V10H15M20 10A8 8 0 1 0 19 16"}
    };
    static QCache<QString,QIcon> cache(128);
    const QString key=name+color+QString::number(size);
    if(auto *g=cache.object(key)) return *g;
    const auto fill=(name=="play" || name=="pause" || name=="prev" || name=="next") ? color : QString("none");
    QString src=QString("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='%1' stroke='%2' "
                        "stroke-width='1.85' fill='%3' stroke-linecap='round' stroke-linejoin='round'/></svg>")
                        .arg(paths.value(name),color,fill);
    QSvgRenderer r(src.toUtf8());
    QPixmap px(size*2,size*2);
    px.fill(Qt::transparent);
    QPainter p(&px); r.render(&p); p.end(); px.setDevicePixelRatio(2);
    QIcon icon(px);cache.insert(key,new QIcon(icon));
    return icon;
}
namespace {
struct Provider {QString id, name, site; bool login;};
const QList<Provider> providers{
    {"kg","酷狗概念版","https://www.kugou.com/",true},
    {"bd","波点音乐","https://bodian.kuwo.cn/",true},
    {"tx","QQ 音乐","https://y.qq.com/",true},
    {"kugou","酷狗音乐","https://www.kugou.com/",true},
    {"bili","哔哩哔哩音乐","https://www.bilibili.com/v/music/",true},
    {"wy","网易云音乐","https://music.163.com/",true},
    {"kw","酷我音乐","https://www.kuwo.cn/",false},
    {"mg","咪咕音乐","https://music.migu.cn/v5/",false},
    {"lx","LX Music","https://lxmusic.toside.cn/desktop/custom-source",false}
};
}
QStringList providerIds() {
    QStringList ids;
    for(const auto &p:providers) ids.append(p.id);
    return ids;
}
QString nameOf(const QString &id) {
    for(const auto &p:providers) if(p.id==id) return p.name;
    return "本地";
}
QString siteOf(const QString &id) {
    for(const auto &p:providers) if(p.id==id) return p.site;
    return {};
}
bool webLoginAvailable(const QString &id) {
#ifdef Q_OS_ANDROID
    return id=="bili" || id=="wy" || id=="tx" || id=="mg" || id=="kw" || id=="kg" || id=="kugou";
#elif defined(QINGYIN_WEB_LOGIN)
    if(id=="bili" || id=="wy" || id=="tx" || id=="mg" || id=="kw" || id=="kg" || id=="kugou")
        return QFileInfo(QCoreApplication::applicationDirPath()+"/qingyin-login").isExecutable();
#else
    Q_UNUSED(id);
#endif
    return false;
}
bool supportsLogin(const QString &id) {
    if(id=="mg") return webLoginAvailable(id);
    for(const auto &p:providers) if(p.id==id) return p.login;
    return false;
}
QString stamp(qint64 ms) {
    auto seconds=qMax<qint64>(0,ms/1000);
    return QString("%1:%2").arg(seconds/60).arg(seconds%60,2,10,QChar('0'));
}
QString infoOf(const Obj &v) {
    if (v["kind"]=="playlist") {
        const auto tag=v.contains("saved")?nameOf(v["provider"].toString())+" · 本机 · ":QString();
        return tag+(v["count"].toInt()>0 ? QString("%1 首").arg(v["count"].toInt()) : QString("歌单"));
    }
    QStringList parts;
    for(const auto &field : {"artist","album"}) {
        const auto val=v[field].toString();
        if (!val.isEmpty()) parts<<val;
    }
    return parts.isEmpty() ? nameOf(v["provider"].toString()) : parts.join("  ·  ");
}
QString rowKey(const Obj &v) {
    // Anonymous LX entries must not merge with an account's queue or cursor.
    const auto key=v["provider"].toString()+"/"+v["id"].toString();
    return v["viaLx"].toBool()?"lx/"+key:key;
}

void Seek::mousePressEvent(QMouseEvent *e) {
    if(e->button()==Qt::LeftButton) {
        const int pos=QStyle::sliderValueFromPosition(minimum(),maximum(),qRound(e->position().x())-5,qMax(1,width()-10));
        setValue(pos);
        emit sliderMoved(pos);
    }
    QSlider::mousePressEvent(e);
}

void paintCover(QPainter &p,const QRect &box,const QPixmap &photo) {
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath mask;
    const int radius=qBound(5,box.width()/10,16);
    mask.addRoundedRect(box,radius,radius);
    p.setClipPath(mask,Qt::IntersectClip);
    p.drawPixmap(box,photo);
    p.restore();
}

void SongDelegate::paint(QPainter *p,const QStyleOptionViewItem &opt,const QModelIndex &idx) const {
    const auto c=colors();
    const Obj item=idx.data(Qt::UserRole).toJsonObject();
    const bool current=rowKey(item)==active && !item.isEmpty();
    const bool hover=opt.state.testFlag(QStyle::State_MouseOver);
    const bool selected=opt.state.testFlag(QStyle::State_Selected);
    const bool playlist=item["kind"]=="playlist";
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    const QRect r=opt.rect;
    const int y=r.center().y(),right=r.right();
    if(current || selected || hover) {
        p->setPen(Qt::NoPen); p->setBrush(QColor(current?c.selected:c.hover));
        p->drawRoundedRect(r.adjusted(0,1,0,-1),8,8);
    }
    auto label=[&](QString value,int x,int top,int w,int h,int size,QString fg,bool bold=false,Qt::Alignment alignment=Qt::AlignLeft) {
        auto f=opt.font; f.setPixelSize(size+(television?3:0)); f.setWeight(bold?QFont::DemiBold:QFont::Normal);
        p->setFont(f);p->setPen(QColor(fg));
        p->drawText(QRect(x,top,w,h),alignment|Qt::AlignVCenter,QFontMetrics(f).elidedText(value,Qt::ElideRight,w));
    };
    const auto art=cover?cover(item):QPixmap{};
    if(!art.isNull()) {
        const QRect square(4,y-18,36,36);
        paintCover(*p,square,art);
        if(current || hover) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0,0,0,120));
            p->drawRoundedRect(square,5,5);
            glyph(current && playing?"bars":"play","#ffffff",19).paint(p,13,y-10,19,19);
        }
    } else if (playlist || current || hover)
        glyph(playlist?"list":current && playing?"bars":"play",c.accent,19).paint(p,13,y-10,19,19);
    else label(QString::number(idx.row()+1),2,y-10,40,20,12,c.muted,false,Qt::AlignHCenter);
    const bool compact=right<460;
    const int textWidth=right-46-(compact?48:isQueue?202:128);
    label(item["title"].toString(),46,y-(television?26:21),textWidth,television?27:23,14,current?c.accent:c.text,true);
    label(infoOf(item),46,y+1,textWidth,television?25:21,12,c.second);
    if(isQueue && !compact) label(nameOf(item["provider"].toString()),right-198,y-10,84,20,12,c.muted);
    if(!compact && item["seconds"].toInt()>0)
        label(stamp(item["seconds"].toInteger()*1000),right-108,y-10,54,20,12,c.muted,false,Qt::AlignRight);
    glyph(playlist?"forward":isQueue?"remove":"plus",hover?c.accent:c.muted,17).paint(p,right-33,y-9,17,17);
    p->restore();
}
