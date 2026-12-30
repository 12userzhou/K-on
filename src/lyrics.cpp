#include "lyrics.hpp"
#include "widgets.hpp"
#include <QBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScroller>
#include <algorithm>
#include <utility>

namespace {
constexpr int maxLines=4096;
constexpr int maxText=256*1024;
QLabel *plain(const QString &style) {
    auto *l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(style);
    l->setAlignment(Qt::AlignCenter);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}

// Static vinyl fallback for tracks without artwork.
class Record final : public QWidget {
public:
    QPixmap image;
    QSize sizeHint() const override {return {168,168};}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto c=colors();
        const int diameter=qMin(176,qMin(width(),height()));
        if(!image.isNull()) {
            paintCover(p,QRect((width()-diameter)/2,(height()-diameter)/2,diameter,diameter),image);
            return;
        }
        p.translate(width()/2.,height()/2.);
        p.scale(diameter/180.,diameter/180.);
        auto disc=[&](int radius,const QString &fill){
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(fill));
            p.drawEllipse(QPoint(0,0),radius,radius);
        };
        disc(90,c.selected);
        disc(81,"#203c3c");
        p.setBrush(Qt::NoBrush);
        p.setPen(QColor("#325250"));
        for(int radius=43;radius<80;radius+=6) p.drawEllipse(QPoint(),radius,radius);
        disc(35,c.active);
        glyph("music","#ffffff",32).paint(&p,-16,-16,32,32);
    }
};
}

QList<LyricLine> parseLyrics(QString text) {
    if(text.size()>maxText || text.contains(QChar::Null)) return {};
    text.remove(QChar::ByteOrderMark);
    text.replace('\r','\n');
    static const QRegularExpression stamp(R"(\[(\d{1,4}):([0-5]?\d)(?:[.:](\d{1,3}))?\])");
    static const QRegularExpression offset(R"(^\[offset:\s*([+-]?\d{1,8})\s*\]$)",QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression metadata(R"(^\[[a-zA-Z][a-zA-Z0-9_-]*:.*\]$)");
    QList<LyricLine> timed,plainLines;
    int shift=0,expanded=0;
    for(const auto &raw:QStringView(text).tokenize(u'\n',Qt::SkipEmptyParts)) {
        const auto line=raw.trimmed();
        if(line.isEmpty()) continue;
        if(line.size()>4096) return {};
        const auto delta=offset.matchView(line);
        if(delta.hasMatch()) {shift=delta.captured(1).toInt();continue;}
        if(metadata.matchView(line).hasMatch()) continue;
        qsizetype pos=0;
        QList<qint64> times;
        while(pos<line.size() && line.at(pos)=='[') {
            const auto m=stamp.matchView(line,pos,QRegularExpression::NormalMatch,QRegularExpression::AnchorAtOffsetMatchOption);
            if(!m.hasMatch()) break;
            times.append((m.captured(1).toInt()*60+m.captured(2).toInt())*1000LL+
                         m.captured(3).leftJustified(3,'0').toInt());
            pos=m.capturedEnd();
            while(pos<line.size() && line.at(pos).isSpace()) ++pos;
        }
        const auto words=line.mid(pos).trimmed().toString();
        if(words.isEmpty()) continue;
        if(times.isEmpty()) plainLines.append({-1,words});
        for(auto t:times) {
            expanded+=words.size();
            if(expanded>maxText) return {};
            timed.append({t,words});
        }
        if(timed.size()+plainLines.size()>maxLines) return {};
    }
    if(timed.isEmpty()) return plainLines;
    std::stable_sort(timed.begin(),timed.end(),[](const auto &a,const auto &b){return a.time<b.time;});
    QList<LyricLine> result;
    for(const auto &line:std::as_const(timed)) {
        const auto t=qMax<qint64>(0,line.time-shift);
        if(!result.isEmpty() && result.last().time==t) {
            auto &previous=result.last().text;
            if(previous!=line.text && previous.size()+line.text.size()<4096) previous+='\n'+line.text;
        } else result.append({t,line.text});
    }
    return result;
}

LyricsPage::LyricsPage(QWidget *parent):QWidget(parent) {
    setObjectName("lyricsPage");
    const auto c=colors();
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(16,12,16,8);
    auto *top=new QHBoxLayout;
    auto *back=new QPushButton("返回");
    back->setIcon(glyph("back",c.second,16));
    back->setAccessibleName("返回列表");
    connect(back,&QPushButton::clicked,this,&LyricsPage::backRequested);
    caption=plain("muted");
    top->addWidget(back);
    top->addWidget(caption,1);
    layout->addLayout(top);
    body=new QBoxLayout(QBoxLayout::LeftToRight);
    body->setSpacing(14);
    info=new QBoxLayout(QBoxLayout::TopToBottom);
    art=new Record;
    art->setObjectName("lyricCover");
    art->setAccessibleName("歌曲封面");
    info->addWidget(art,1);
    auto *meta=new QVBoxLayout;
    title=plain("hero");
    detail=plain("fine");
    title->setFixedHeight(26);
    detail->setFixedHeight(21);
    meta->setSpacing(3);
    meta->addWidget(title);
    meta->addWidget(detail);
    info->addLayout(meta);
    body->addLayout(info,2);
    auto *right=new QVBoxLayout;
    lines=new QListWidget;
    lines->setAccessibleName("歌词");
    lines->setObjectName("lyricLines");
    lines->setSelectionMode(QAbstractItemView::NoSelection);
#ifdef QINGYIN_EMBEDDED
    lines->setFocusPolicy(Qt::TabFocus);
#else
    lines->setFocusPolicy(Qt::NoFocus);
#endif
    lines->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lines->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
#ifdef QINGYIN_PHONE
    setupLyricTouch(lines);
#else
    QScroller::grabGesture(lines->viewport(),QScroller::TouchGesture);
#endif
    lines->setWordWrap(true);
    lines->setResizeMode(QListView::Adjust);
    lines->setSpacing(3);
    connect(lines,&QListWidget::itemClicked,this,[this](QListWidgetItem *item){
        const int i=lines->row(item);
        if(i>=0 && i<lyrics.size() && lyrics[i].time>=0) emit seekRequested(lyrics[i].time);
    });
    right->addWidget(lines,1);
    empty=plain("fine");
    empty->setWordWrap(true);
    right->addWidget(empty,1);
    retry=new QPushButton("重新加载");
    retry->setObjectName("soft");
    connect(retry,&QPushButton::clicked,this,&LyricsPage::retryRequested);
    right->addWidget(retry,0,Qt::AlignCenter);
    body->addLayout(right,3);
    layout->addLayout(body,1);
    for(auto b:{back,retry}) b->setCursor(Qt::PointingHandCursor);
    message({});
}

void LyricsPage::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    layoutInfo();
}
void LyricsPage::layoutInfo() {
    const bool compact=width()<550;
    body->setDirection(compact?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
    info->setDirection(compact?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
    body->setStretch(0,compact?0:2);
    info->setStretch(0,compact?0:1);
    info->setStretch(1,compact?1:0);
    art->setMaximumSize(compact?QSize(50,50):QSize(QWIDGETSIZE_MAX,194));
    info->setAlignment(Qt::AlignVCenter);
    info->setSpacing(compact?10:17);
    const int space=qMax(80,compact?width()-100:(width()-52)*2/5);
    title->setText(title->fontMetrics().elidedText(fullTitle,Qt::ElideRight,space));
    detail->setText(detail->fontMetrics().elidedText(fullDetail,Qt::ElideRight,space));
    if(active>=0) lines->scrollToItem(lines->item(active),QAbstractItemView::PositionAtCenter);
}
void LyricsPage::setCover(const QPixmap &image) {
    auto *record=static_cast<Record *>(art);
    if(record->image.cacheKey()==image.cacheKey()) return;
    record->image=image;
    record->update();
}
void LyricsPage::setTrack(const QString &name,const QString &sub) {
    if(name==fullTitle && sub==fullDetail) return;
    fullTitle=name;fullDetail=sub;
    title->setToolTip(name.toHtmlEscaped());
    detail->setToolTip(sub.toHtmlEscaped());
    layoutInfo();
}
void LyricsPage::message(const QString &text,bool canRetry) {
    lyrics.clear();
    active=-1;
    lines->clear();
    lines->hide();
    empty->setText(text);
    empty->show();
    retry->setVisible(canRetry);
    caption->setText("正在播放");
}
void LyricsPage::setLyrics(const QString &text,qint64 position) {
    message("暂无歌词，可打开本地 .lrc 文件。",true);
    lyrics=parseLyrics(text);
    if(lyrics.isEmpty()) return;
    const bool timed=lyrics.first().time>=0;
    caption->setText(!timed?"文本歌词":window()->property("television").toBool()?"上下选择歌词 · 确定定位":"点击歌词定位");
    retry->hide();
    empty->hide();
    lines->setUpdatesEnabled(false);
    lines->setCursor(timed?Qt::PointingHandCursor:Qt::ArrowCursor);
    const QColor muted(colors().second);
    for(const auto &line:std::as_const(lyrics)) {
        auto *item=new QListWidgetItem(line.text,lines);
        item->setTextAlignment(Qt::AlignCenter);
        item->setForeground(muted);
    }
    lines->show();
    lines->doItemsLayout();
    lines->setUpdatesEnabled(true);
    sync(position);
}
void LyricsPage::sync(qint64 position) {
    if(lyrics.isEmpty() || lyrics.first().time<0) return;
    auto next=std::upper_bound(lyrics.cbegin(),lyrics.cend(),position,[](qint64 time,const LyricLine &l){
        return time<l.time;
    });
    const int current=int(next-lyrics.cbegin())-1;
    if(active==current) return;
    const bool following=!lines->hasFocus() || lines->currentRow()==qMax(0,active);
    const auto c=colors();
    if(active>=0) {
        auto *old=lines->item(active);
        old->setForeground(QColor(c.second));
        old->setFont(lines->font());
    }
    active=current;
    if(active<0) {lines->scrollToTop();return;}
    auto *item=lines->item(active);
    item->setForeground(QColor(c.accent));
    auto font=lines->font();
    font.setWeight(QFont::Bold);
    item->setFont(font);
    // Let a remote browse other lines without the playback tick stealing focus.
    if(following) {
#ifdef QINGYIN_EMBEDDED
        if(window()->property("television").toBool()) lines->setCurrentRow(active);
#endif
        lines->scrollToItem(item,QAbstractItemView::PositionAtCenter);
    }
}
