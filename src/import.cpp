#include "window.hpp"
#ifdef QINGYIN_EMBEDDED
#include "tvfiles.hpp"
#endif
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QListView>
#include <QScroller>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QSaveFile>
#include <QScreen>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QUuid>
#include <QVBoxLayout>

namespace {
constexpr int MaxSongs=2000;
constexpr int MaxBytes=8*1024*1024;
const QStringList createProviders={"tx","wy","kg","kugou","mg"};
QString listsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/playlists";
}
QString diskPath(const QString &id) {
    if(id.size()!=32 || QUuid::fromString(id.left(8)+"-"+id.mid(8,4)+"-"+id.mid(12,4)+"-"+
        id.mid(16,4)+"-"+id.right(12)).toString(QUuid::Id128)!=id) return {};
    return listsPath()+"/"+id+".json";
}
Obj fields(const Obj &track,std::initializer_list<const char *> keys) {
    Obj out;
    for(const auto key:keys) {
        const auto v=track.value(key);
        if(v.isString() || v.isDouble()) out[key]=v;
    }
    return out;
}
Obj savedTrack(const Obj &item) {
    // Never persist a response, account, file path, lyric, freeSign or playback URL.
    auto song=fields(item,{"provider","id","title","artist","album","seconds","songId","songType",
                           "audioId","albumId","contentId","mediaId","aid","cid"});
    const auto p=song["provider"].toString();
    if(!providerIds().contains(p) || p=="lx" || song["title"].toString().isEmpty()) return {};
    for(auto it=song.constBegin();it!=song.constEnd();++it) {
        const auto s=it.value().toString();
        if(s.size()>512 || s.contains("://") || s.contains(QChar::Null)) return {};
    }
    const auto id=song["id"].toString();
    if(id.isEmpty() || id.size()>100 || id.contains('/') || id.contains('\\')) return {};
    return song;
}
Obj loadSaved(const QString &id,QList<Obj> *tracks=nullptr) {
    const auto path=diskPath(id);
    if(path.isEmpty()) return {};
    QFile file(path);
    if(QFileInfo(file).isSymLink() || !QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly) ||
       file.size()>MaxBytes) return {};
    const auto data=QJsonDocument::fromJson(file.read(MaxBytes+1)).object();
    const auto songs=data["songs"].toArray();
    const auto title=data["title"].toString();
    if(title.isEmpty() || title.size()>40 || songs.isEmpty() || songs.size()>MaxSongs) return {};
    const auto provider=songs.first().toObject()["provider"].toString();
    QList<Obj> result;
    for(const auto &entry:songs) {
        const auto track=savedTrack(entry.toObject());
        if(track.isEmpty() || track["provider"]!=provider) return {};
        result.append(track);
    }
    if(tracks) *tracks=std::move(result);
    return {{"saved",id},{"id",id},{"title",title},{"kind","playlist"},{"provider",provider},{"count",songs.size()}};
}
Obj saveList(const QString &name,const QList<Obj> &tracks) {
    if(!QDir().mkpath(listsPath()) || QFileInfo(listsPath()).isSymLink() ||
       tracks.isEmpty() || tracks.size()>MaxSongs || name.isEmpty() || name.size()>40) return {};
    QJsonArray songs;
    for(const auto &v:tracks) {
        const auto item=savedTrack(v);
        if(item.isEmpty()) return {};
        songs.append(item);
    }
    const auto id=QUuid::createUuid().toString(QUuid::Id128);
    const auto bytes=QJsonDocument(Obj{{"title",name},{"songs",songs}}).toJson(QJsonDocument::Compact);
    QSaveFile file(diskPath(id));
    if(bytes.size()>MaxBytes || !file.open(QIODevice::WriteOnly) ||
#ifndef Q_OS_WIN
       !file.setPermissions(QFile::ReadOwner|QFile::WriteOwner) ||
#endif
       file.write(bytes)!=bytes.size() || !file.commit()) return {};
    return loadSaved(id);
}
QString songText(const Obj &s) {
    auto name=s["title"].toString();
    const auto artist=s["artist"].toString();
    if(!artist.isEmpty()) name+=" - "+artist;
    return name;
}
QString identity(const Obj &s) {
    const auto provider=s["provider"].toString();
    if(provider=="tx" && !s["songId"].toString().isEmpty()) return s["songId"].toString();
    if(provider=="mg" && !s["contentId"].toString().isEmpty()) return s["contentId"].toString();
    return s["id"].toString();
}
QLabel *caption(const QString &s,const QString &style="fine") {
    auto *l=new QLabel(s);
    l->setObjectName(style);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}
QPushButton *action(const QString &s,const QString &style={}) {
    auto *b=new QPushButton(s);
    b->setObjectName(style);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
QComboBox *combo(const QString &id) {
    auto *b=choiceBox();
    b->setObjectName(id);
    b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    return b;
}
// Let Qt paint and hit-test the native checkbox. Elide the two lines
// independently so a long title can't obscure the matching result.
class PreviewDelegate final: public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &opt,const QModelIndex &) const override {
        return {1,qMax(52,opt.fontMetrics.height()*2+10)};
    }
    void paint(QPainter *painter,const QStyleOptionViewItem &option,const QModelIndex &index) const override {
        auto opt=option;
        initStyleOption(&opt,index);
        const auto lines=index.data(Qt::DisplayRole).toString().split('\n');
        auto *style=opt.widget?opt.widget->style():QApplication::style();
        const auto check=style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator,&opt,opt.widget);
        opt.text.clear();
        style->drawControl(QStyle::CE_ItemViewItem,&opt,painter,opt.widget);
        const auto c=colors();
        const auto area=opt.rect.adjusted(qMax(28,check.right()-opt.rect.left()+8),3,-8,-3);
        painter->save();
        painter->setClipRect(area);
        for(int i=0;i<2;++i) {
            auto font=opt.font;
            if(i) {
                if(font.pixelSize()>0) font.setPixelSize(qMax(11,font.pixelSize()-1));
                else font.setPointSizeF(qMax(8.,font.pointSizeF()-1));
            }
            painter->setFont(font);
            painter->setPen(QColor(i?c.second:opt.state&QStyle::State_Selected?c.accent:c.text));
            const int h=area.height()/2;
            painter->drawText(QRect(area.x(),area.y()+h*i,area.width(),h),Qt::AlignVCenter|Qt::AlignLeft,
                painter->fontMetrics().elidedText(lines.value(i),Qt::ElideRight,area.width()));
        }
        painter->restore();
    }
};
}

void Window::showImported() {
    Page dest;
    dest.op="imports";
    dest.title="本机歌单";
    const auto files=QDir(listsPath()).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time);
    for(const auto &f:files) {
        auto entry=loadSaved(f.completeBaseName());
        if(!entry.isEmpty()) dest.rows.append(entry);
    }
    const bool same=page.op=="imports";
    navigate(dest,!same);
}
void Window::openImported(const Obj &entry) {
    Page dest;
    dest.item=loadSaved(entry["saved"].toString(),&dest.rows);
    if(dest.item.isEmpty()) {showNotice("无法读取这份本机歌单。");return;}
    dest.provider=dest.item["provider"].toString();
    dest.op="imported";
    dest.title=dest.item["title"].toString();
    navigate(dest);
}
void Window::removeImported(const Obj &entry) {
    const auto path=diskPath(entry["saved"].toString());
    if(path.isEmpty() || QFileInfo(path).isSymLink()) return;
    if(!confirmAction(this,"删除本机歌单","仅从轻音移除此歌单，平台账号和播放队列会保留。确认删除？")) return;
    if(!QFile::remove(path)) {showNotice("无法删除本机歌单。");return;}
    history.clear();
    showImported();
}

class PlaylistTransfer final : public QDialog {
    struct Match {
        Obj from;
        QList<Obj> choices;
        int selected=0;
        bool attempted=false, automatic=false, checked=false;
        Obj song() const {return choices.value(selected);}
    };
    Window *w;
    Obj current,sourceList,account,destination;
    QString target,device,originalTitle,warning;
    RequestJob *job=nullptr;
    QList<Match> tracks;
    QList<Obj> selected,pending;
    QSet<QString> seen,existing;
    int cursor=0,expected=0,accepted=0,skipped=0;
    bool running=false,writing=false,stopRequested=false;
    QTimer nextSearch;
    QStackedWidget *steps=new QStackedWidget;
    QComboBox *mode=combo("importMode"),*platform=combo("importPlatform"),
              *candidate=combo("importCandidate"),*saveTo=combo("importDestination");
    QPlainTextEdit *input=new QPlainTextEdit;
    QLineEdit *title=new QLineEdit,*keywords=new QLineEdit;
    QListWidget *preview=new QListWidget;
    QProgressBar *progress=new QProgressBar;
    QLabel *status=caption(""),*header=caption("导入歌单","heading"),*summary=caption(""),
           *destinationInfo=caption(""),*matchDetails=caption("");
    QPushButton *chooseFile=action("读取文件…"),*start=action("开始匹配","primary"),
                *back=action("上一步"),*cancel=action("取消"),*library=action("选择已有歌单…"),
                *copy=action("复制未选曲目"),*retry=action("重搜"),*resume=action("继续匹配","soft"),
                *acceptAll=action("选中准确匹配");
    QCheckBox *issues=new QCheckBox("仅看待核对");
    QString format() const {return mode->currentData().toString();}
    void request(Obj q,std::function<void(const Obj &)> done) {
        const auto auth=q.value("auth").toObject();
        const auto p=q.value("provider").toString();
        job=w->bridge.request(q,[this,self=QPointer<PlaylistTransfer>(this),p,auth,done](const Obj &r){
            if(!self) return;
            if(r.contains("event")) return;
            job=nullptr;
            if(!r["ok"].toBool()) {
                w->expireLogin(p,r,auth);
                const auto error=Bridge::errorText(r,p);
                if(writing) finishWrite(error+" 请核对目标歌单后再操作。");
                else {
                    busy(false);
                    status->setText(error);
                }
                return;
            }
            done(r);
        });
    }
    void busy(bool yes) {
        running=yes;
        if(!yes) nextSearch.stop();
        resume->setVisible(!yes && steps->currentIndex()==1 && cursor<tracks.size());
        progress->setVisible(yes);
        steps->setEnabled(!yes);
        cancel->setText(yes?"停止":"取消");
        back->setVisible(!yes && steps->currentIndex()>0);
        start->setEnabled(!yes);
        if(!yes && steps->currentIndex()==1) {
            updateSummary();
            if(preview->currentRow()<0 && preview->count()) preview->setCurrentRow(0);
            selectRow(preview->currentRow());
        }
    }
    void step(int n) {
        steps->setCurrentIndex(n);
        status->clear();
        header->setText(n==0?"导入歌单":n==1?"核对匹配 · "+nameOf(target):"保存歌单");
        start->setText(n==0?"开始匹配":n==1?"下一步":"保存到本机");
        busy(false);
    }
    void reject() override {
        if(writing) {
            stopRequested=true;
            cancel->setEnabled(false);
            status->setText("正在等待本批结果，之后停止。已写入的歌曲会保留。");
        } else if(running) {
            w->bridge.abort(job);
            busy(false);
            if(steps->currentIndex()==0) status->setText("已停止读取。");
            else status->setText("已停止。尚未写入账号。");
        } else QDialog::reject();
    }
    void updateInput() {
        const auto from=format();
        input->setVisible(from!="current");
        chooseFile->setVisible(from=="artist" || from=="title");
        input->setPlaceholderText(from=="link"?"粘贴歌单链接或 App 的分享文字\n例如 网易云音乐、QQ 音乐、酷狗、酷我、波点、咪咕、哔哩哔哩收藏夹":
            from=="title"?"每行一首，例如\n晴天 - 周杰伦\n支持 UTF-8 TXT、CSV、M3U 的曲目信息":
                          "每行一首，例如\n周杰伦 - 晴天");
        input->setAccessibleName(from=="link"?"歌单链接":"曲目清单");
        status->clear();
    }
    void readFile() {
#ifdef QINGYIN_EMBEDDED
        if(w->television && !TvFiles::hasDocumentPicker()) {
            TvFiles::choose(this,"选择曲目清单",{"*.txt","*.csv","*.tsv","*.m3u","*.m3u8"},
                            [this](QString path){readTrackList(path);});
            return;
        }
#endif
        auto *f=new QFileDialog(this,"选择曲目清单");
        f->setAttribute(Qt::WA_DeleteOnClose);
        f->setFileMode(QFileDialog::ExistingFile);
#ifdef Q_OS_ANDROID
        f->setSupportedSchemes({"file","content"});
#else
        f->setNameFilter("曲目清单 (*.txt *.csv *.tsv *.m3u *.m3u8)");
#endif
        connect(f,&QDialog::accepted,this,[this,f]{
            const auto url=f->selectedUrls().value(0);
            QString path;
            if(url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) path=url.toLocalFile();
#ifdef Q_OS_ANDROID
            if(url.scheme()=="content") path=url.toString(QUrl::FullyEncoded);
#endif
            readTrackList(path);
        });
        f->open();
    }
    void readTrackList(const QString &path) {
        QFile file(path);
        if(path.isEmpty() || !file.open(QIODevice::ReadOnly)) {status->setText("无法读取所选文件。");return;}
        const auto data=file.read(512*1024+1);
        if(!data.isValidUtf8() || data.size()>512*1024 || data.contains('\0') || file.error()!=QFile::NoError) {
            status->setText("请选择不超过 512 KiB 的 UTF-8 文本。");return;
        }
        input->setPlainText(QString::fromUtf8(data));
        status->clear();
    }
    void begin() {
        warning.clear();seen.clear();sourceList={};originalTitle.clear();expected=0;
        tracks.clear();
        preview->clear();
        target=platform->currentData().toString();
        device=QUuid::createUuid().toString(QUuid::Id128);
        busy(true);
        progress->setRange(0,0);
        status->setText("正在读取歌单…");
        if(format()=="current") {
            sourceList=current;
            if(current.contains("saved")) {
                QList<Obj> rows;
                if(loadSaved(current["saved"].toString(),&rows).isEmpty()) {
                    busy(false);status->setText("本机歌单无法读取。");return;
                }
                originalTitle=current["title"].toString();
                for(const auto &v:rows) addTrack(v);
                matchAll();
            } else readPage(0);
            return;
        }
        const auto data=input->toPlainText().trimmed();
        if(data.isEmpty() || data.toUtf8().size()>512*1024) {
            busy(false);status->setText("请先填入歌单，文本限 512 KiB。");return;
        }
        request({{"op","playlist-input"},{"input",data},{"format",format()}},[this](const Obj &r){
            if(r.contains("item")) {
                sourceList=r["item"].toObject();
                readPage(0);
            } else {
                for(const auto &v:r["items"].toArray()) addTrack(v.toObject());
                matchAll();
            }
        });
    }
    void addTrack(const Obj &song) {
        if(song["title"].toString().isEmpty() || tracks.size()>=MaxSongs) return;
        const auto id=song["id"].toString().isEmpty()?songText(song)+"\n"+song["album"].toString():rowKey(song);
        if(seen.contains(id)) return;
        seen.insert(id);
        Match m;m.from=song;tracks.append(m);
    }
    void readPage(int offset) {
        const auto p=sourceList["provider"].toString();
        if(!providerIds().contains(p) || p=="lx") {busy(false);status->setText("不支持此歌单。");return;}
        Obj q=sourceList["publicList"].toBool()?
            Obj{{"op","tracks"},{"provider",p},{"device",device}}:w->args(p,"tracks");
        q["item"]=sourceList;q["offset"]=offset;
        request(q,[this,p,offset](const Obj &r){
            if(!offset) originalTitle=sourceList["title"].toString(r["listTitle"].toString());
            expected=qMax(expected,qMax(r["total"].toInt(),sourceList["count"].toInt()));
            const auto before=tracks.size();
            const auto rows=r["items"].toArray();
            for(const auto &v:rows) if(v.toObject()["provider"]==p) addTrack(v.toObject());
            const int next=r["next"].toInt(-1);
            status->setText(QString("正在读取%1 · 已读取 %2 首").arg(nameOf(p)).arg(tracks.size()));
            if(next>offset && next<=1000000 && tracks.size()>before && tracks.size()<MaxSongs) {
                readPage(next);return;
            }
            if(expected>tracks.size() || next>0 || before+rows.size()>MaxSongs)
                warning=expected>tracks.size()?QString("原单共 %1 首，仅取得 %2 首不同曲目。").arg(expected).arg(tracks.size()):
                    QString("已截取 %1 首，未能完整读取。").arg(tracks.size());
            matchAll();
        });
    }
    void matchAll() {
        if(tracks.isEmpty()) {busy(false);status->setText("未读到可用曲目。请检查歌单和访问权限。");return;}
        step(1);
        busy(true);
        cursor=0;
        progress->setRange(0,tracks.size());
        progress->setValue(0);
        QSignalBlocker lock(preview);
        for(const auto &m:std::as_const(tracks)) {
            auto *row=new QListWidgetItem(songText(m.from)+"\n等待匹配",preview);
            row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
        }
        matchNext();
    }
    void matchNext() {
        if(!running) return;
        while(cursor<tracks.size()) {
            auto &m=tracks[cursor];
            if(m.attempted) {++cursor;continue;}
            if(m.from["provider"]!=target) break;
            m.choices={m.from};m.attempted=m.automatic=m.checked=true;updateRow(cursor++);
        }
        progress->setValue(cursor);
        if(cursor==tracks.size()) {
            busy(false);
            status->setText(warning);
            return;
        }
        progress->setMaximum(tracks.size());
        status->setText(QString("正在匹配 %1 / %2").arg(cursor+1).arg(tracks.size()));
        matchOne(cursor,true);
    }
    void matchOne(int i,bool batch) {
        if(i<0 || i>=tracks.size()) return;
        const auto song=fields(tracks.at(i).from,{"title","artist","album","seconds"});
        if(!batch) {busy(true);progress->setRange(0,0);status->setText("正在重新搜索…");}
        Obj q{{"op","playlist-match"},{"provider",target},{"device",device},{"song",song}};
        if(!batch && !keywords->text().trimmed().isEmpty()) q["term"]=keywords->text().trimmed();
        request(q,
          [this,i,batch](const Obj &r){
            auto &m=tracks[i];
            m.attempted=true;m.choices.clear();m.selected=0;
            for(const auto &v:r["items"].toArray()) {
                const auto item=v.toObject();
                if(item["provider"]==target && !item["id"].toString().isEmpty()) m.choices.append(item);
            }
            m.automatic=m.checked=!m.choices.isEmpty() && r["auto"].toBool();
            updateRow(i);
            if(batch) {
                cursor++;
                updateSummary();
                nextSearch.start(180);
            } else {
                while(cursor<tracks.size() && tracks.at(cursor).attempted) ++cursor;
                busy(false);status->setText(warning);selectRow(i);
            }
        });
    }
    void updateRow(int i) {
        const QSignalBlocker blocker(preview);
        const auto &m=tracks.at(i);
        auto *row=preview->item(i);
        const auto song=m.song();
        QString hint=!m.attempted?"等待匹配":song.isEmpty()?"未匹配":m.automatic?"准确匹配":"请核对";
        row->setText(songText(m.from)+"\n"+hint+(song.isEmpty()?QString():" · "+songText(song)));
        row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|(song.isEmpty()?Qt::NoItemFlags:Qt::ItemIsUserCheckable));
        if(!song.isEmpty()) row->setCheckState(m.checked?Qt::Checked:Qt::Unchecked);
        else row->setData(Qt::CheckStateRole,{});
        row->setHidden(issues->isChecked() && m.checked);
        row->setToolTip(row->text().toHtmlEscaped());
    }
    void selectRow(int i) {
        QSignalBlocker block(candidate);
        candidate->clear();
        matchDetails->clear();
        keywords->clear();
        keywords->setEnabled(i>=0 && i<tracks.size());
        retry->setEnabled(i>=0 && i<tracks.size());
        if(!retry->isEnabled()) {candidate->setEnabled(false);return;}
        const auto &m=tracks.at(i);
        keywords->setText((m.from["title"].toString()+" "+m.from["artist"].toString()).trimmed());
        for(const auto &c:m.choices) {
            const auto duration=c["seconds"].toInt();
            auto s=songText(c);
            if(!c["album"].toString().isEmpty()) s+=" · "+c["album"].toString();
            if(duration) s+=" · "+stamp(duration*1000LL);
            candidate->addItem(s);
        }
        candidate->setCurrentIndex(m.selected);
        candidate->setEnabled(!m.choices.isEmpty());
        matchDetails->setText(!m.attempted?"尚未匹配。可继续匹配或单独搜索。":m.choices.isEmpty()?"没有可用候选，可重新搜索。":
          candidate->fontMetrics().elidedText(candidate->currentText(),Qt::ElideRight,qMax(200,width()-54)));
        matchDetails->setToolTip(candidate->currentText().toHtmlEscaped());
    }
    void updateSummary() {
        int count=0,unmatched=0,waiting=0;
        QSet<QString> ids;
        for(const auto &m:std::as_const(tracks)) {
            if(m.choices.isEmpty()) {
                if(!m.attempted) ++waiting;
                else ++unmatched;
            }
            if(!m.checked || m.choices.isEmpty()) continue;
            ++count;ids.insert(identity(m.song()));
        }
        summary->setText(QString("共 %1 首 · 选中 %2 · 未匹配 %3").arg(tracks.size()).arg(ids.size()).arg(unmatched)+
                         (waiting?QString(" · 待处理 %1").arg(waiting):QString())+
                         (count>ids.size()?QString(" · 重复 %1").arg(count-ids.size()):QString()));
        start->setEnabled(!running && !ids.isEmpty());
        copy->setEnabled(count<tracks.size());
    }
    void chooseDestination() {
        selected.clear();
        QSet<QString> ids;
        for(const auto &m:std::as_const(tracks)) {
            if(!m.checked || m.choices.isEmpty()) continue;
            const auto song=m.song();
            const auto id=identity(song);
            if(ids.contains(id)) continue;
            ids.insert(id); selected.append(song);
        }
        if(selected.isEmpty()) return;
        step(2);
        if(title->text().trimmed().isEmpty())
            title->setText(originalTitle.isEmpty()?QString("导入歌单"):originalTitle.left(40));
        refreshDestinations();
    }
    void refreshDestinations() {
        account=w->accounts.value(target);
        const QSignalBlocker block(saveTo);
        saveTo->clear();
        if(!account.isEmpty() && createProviders.contains(target))
            saveTo->addItem("在"+nameOf(target)+"新建歌单","create");
        saveTo->addItem("保存在轻音 · 仅本机","local");
        library->setVisible(supportsLogin(target));
        library->setText(account.isEmpty()?"登录"+nameOf(target)+"后写入账号…":"加载我的歌单…");
        showTarget();
    }
    void showTarget() {
        const auto id=saveTo->currentData().toString();
        const bool local=id=="local",create=id=="create";
        title->setVisible(local || create);
        start->setText(local?"保存到本机":create?"确认新建并导入":"确认追加");
        start->setEnabled(!running && (!(local || create) || !title->text().trimmed().isEmpty()));
        QString text=QString("已选 %1 首 · %2\n").arg(selected.size()).arg(nameOf(target));
        if(cursor<tracks.size()) text+="尚未匹配的曲目将跳过，可返回继续匹配。\n";
        if(local) text+="曲目信息会保存在这台设备，可在「更多 → 已导入的本机歌单」中打开。";
        else {
            text+="将写入账号「"+account["name"].toString().left(40)+"」。";
            text+=create?(target=="wy"?"创建私密歌单。":"可见性由平台决定，可能公开。"):
                         "仅追加未收录的歌曲，原有歌曲会保留。";
        }
        destinationInfo->setText(text);
    }
    void listDestinations(int offset=0,int pages=0) {
        if(account.isEmpty()) {
            QPointer<PlaylistTransfer> self(this);
            w->login(target,[self]{
                if(self && self->isVisible()) {
                    self->refreshDestinations();
                    self->listDestinations();
                }
            });
            return;
        }
        if(w->accounts.value(target)!=account) {refreshDestinations();return;}
        if(offset==0) refreshDestinations();
        busy(true);
        status->setText("正在读取可写入的歌单…");
        progress->setRange(0,0);
        auto q=w->args(target,"library");q["offset"]=offset;
        request(q,[this,offset,pages](const Obj &r){
            for(const auto &v:r["items"].toArray()) {
                const auto item=v.toObject();
                if(item["provider"]!=target || item["kind"]!="playlist" || !item["owned"].toBool()) continue;
                const auto id=item[target=="kg" || target=="kugou"?"lid":"id"].toString();
                if(id.isEmpty() || saveTo->findData(id)>=0) continue;
                saveTo->addItem("追加到 · "+item["title"].toString(),id);
                saveTo->setItemData(saveTo->count()-1,item,Qt::UserRole+1);
            }
            const int next=r["next"].toInt(-1);
            if(next>offset && pages<39) {listDestinations(next,pages+1);return;}
            busy(false);
            const int first=saveTo->findData("local")+1;
            if(saveTo->count()>first) {
                saveTo->setCurrentIndex(first);
                status->setText(next>0?"已显示前 40 页可写入的歌单。":"请选择目标歌单，确认后再写入。");
            } else status->setText("没有找到可追加的自建歌单。");
            showTarget();
        });
    }
    void save() {
        const auto id=saveTo->currentData().toString();
        const auto name=title->text().trimmed();
        if(id=="local") {
            const auto entry=saveList(name,selected);
            if(entry.isEmpty()) {status->setText("保存失败，请检查名称和设备空间。");return;}
            accept();
            w->showImported();
            w->openImported(entry);
            w->showNotice(QString("已保存 %1 首至本机歌单。").arg(selected.size()));
            return;
        }
        if(account.isEmpty() || w->accounts.value(target)!=account) {
            refreshDestinations();status->setText("登录状态已变化，请重新确认。");return;
        }
        pending=selected;
        accepted=skipped=0;stopRequested=false;writing=true;
        existing.clear();
        busy(true);
        progress->setRange(0,selected.size());progress->setValue(0);
        if(id=="create") {
            status->setText("正在新建歌单…");
            auto q=w->args(target,"playlist-create");q["name"]=name;q["confirmed"]=true;
            request(q,[this](const Obj &r){
                destination=r["destination"].toObject();
                if(destination["provider"]!=target || destination["id"].toString().isEmpty()) {
                    finishWrite("未能确认歌单编号，请在平台内核对。");return;
                }
                writeBatch();
            });
        } else {
            const auto item=saveTo->currentData(Qt::UserRole+1).toJsonObject();
            destination=fields(item,{"provider","dirId"});destination["id"]=id;
            checkDestination(0,false);
        }
    }
    bool canContinue() {
        if(stopRequested) {finishWrite("已停止。");return false;}
        if(w->accounts.value(target)!=account) {finishWrite("账号已变化，已停止。");return false;}
        return true;
    }
    void checkDestination(int offset,bool verify,int pages=0) {
        if(!canContinue()) return;
        status->setText(verify?"正在回读目标歌单…":"正在检查已有歌曲…");
        auto q=w->args(target,"tracks");
        Obj item=destination;
        item["kind"]="playlist";
        if(target=="kg" || target=="kugou") item["lid"]=item["id"];
        if(target=="bd") item["source"]=saveTo->currentData(Qt::UserRole+1).toJsonObject()["source"].toInt(5);
        if(target=="mg") item["owned"]=true;
        q["item"]=item;q["offset"]=offset;
        request(q,[this,offset,verify,pages](const Obj &r){
            const auto before=existing.size();
            for(const auto &v:r["items"].toArray()) existing.insert(identity(v.toObject()));
            const int next=r["next"].toInt(-1);
            if(next>0) {
                if(next<=offset || pages>=200 || existing.size()==before) {
                    finishWrite("目标列表未读完，已停止。请在平台内核对。");return;
                }
                checkDestination(next,verify,pages+1);return;
            }
            if(verify) {
                int found=0;
                for(const auto &v:std::as_const(selected)) if(existing.contains(identity(v))) ++found;
                finishWrite(QString("回读确认 %1 / %2 首在目标歌单中。").arg(found).arg(selected.size())+
                    (found<selected.size()?"部分歌曲未确认，请稍后在平台内检查。":""));
            } else {
                pending.removeIf([this](const Obj &v){return existing.contains(identity(v));});
                skipped=selected.size()-pending.size();
                if(pending.isEmpty()) {finishWrite("所选歌曲已全部收录。");return;}
                writeBatch();
            }
        });
    }
    void writeBatch() {
        if(!canContinue()) return;
        progress->setValue(accepted+skipped);
        if(accepted==pending.size()) {
            existing.clear();checkDestination(0,true);return;
        }
        const int count=qMin(target=="bili"?1:50,static_cast<int>(pending.size())-accepted);
        status->setText(QString("正在写入 %1 · %2 / %3").arg(nameOf(target)).arg(accepted).arg(pending.size()));
        QJsonArray rows;
        for(int i=0;i<count;++i) rows.append(fields(pending.at(accepted+i),
            {"provider","id","title","artist","albumId","audioId","songId","songType","contentId","aid"}));
        auto q=w->args(target,"playlist-add");
        q["confirmed"]=true;q["destination"]=destination;q["songs"]=rows;
        request(q,[this,count](const Obj &r){
            if(r["accepted"].toInt()!=count) {finishWrite("未能确认本批结果，请在平台内核对。");return;}
            accepted+=count;
            QTimer::singleShot(target=="bili"?500:250,this,[this]{writeBatch();});
        });
    }
    void finishWrite(const QString &message) {
        writing=false;running=false;
        cancel->setEnabled(true);cancel->setText("完成");
        progress->hide();back->hide();start->hide();
        header->setText(nameOf(target)+" · 导入结果");
        status->setText(QString("平台已接收 %1 首，跳过已收录 %2 首。\n").arg(accepted).arg(skipped)+message);
        if(w->source==target && !w->queueView && w->page.op=="library" && w->accounts.value(target)==account)
            w->query();
    }
    QVBoxLayout *pane() {
        auto *page=new QWidget;
        auto *l=new QVBoxLayout(page);
        l->setContentsMargins(0,0,0,0);l->setSpacing(8);
        steps->addWidget(page);
        return l;
    }
public:
    explicit PlaylistTransfer(Window *player,const Obj &source):QDialog(player),w(player),current(source) {
        setObjectName("importDialog");
        setWindowTitle("导入歌单");
        setAttribute(Qt::WA_DeleteOnClose);
        auto *layout=dialogBody(this,{560,570});
        layout->setContentsMargins(16,14,16,12);layout->setSpacing(8);
        layout->addWidget(header);
        layout->addWidget(steps,1);
        auto *entry=pane();
        mode->setAccessibleName("歌单来源");
        platform->setAccessibleName("目标曲库");
        candidate->setAccessibleName("选择匹配曲目");
        saveTo->setAccessibleName("保存位置");
        if(!current.isEmpty()) mode->addItem("当前歌单 · "+current["title"].toString(),"current");
        mode->addItem("歌单链接或分享文字","link");
        mode->addItem("曲目清单 · 歌名 - 歌手","title");
        mode->addItem("曲目清单 · 歌手 - 歌名","artist");
        entry->addWidget(mode);
        input->setObjectName("importInput");
        input->setMinimumHeight(68);
        input->setInputMethodHints(Qt::ImhSensitiveData|Qt::ImhNoPredictiveText);
        entry->addWidget(input,1);
        entry->addWidget(chooseFile,0,Qt::AlignLeft);
        entry->addWidget(caption("目标曲库","title"));
        for(const auto &id:providerIds()) if(id!="lx") platform->addItem(nameOf(id),id);
        const QString preferred=current.isEmpty() && w->source!="lx" &&
            !(w->source=="bd" && !w->accounts.contains("bd")) ? w->source :
            current["provider"]=="tx"?QString("wy"):QString("tx");
        platform->setCurrentIndex(qMax(0,platform->findData(preferred)));
        entry->addWidget(platform);
        entry->addWidget(caption("匹配时只向目标曲库搜索歌名与歌手。核对结果后，可保存在本机或确认写入支持的账号。"));
        connect(chooseFile,&QPushButton::clicked,this,&PlaylistTransfer::readFile);
        connect(mode,&QComboBox::currentIndexChanged,this,&PlaylistTransfer::updateInput);
        auto *review=pane();
        review->addWidget(summary);
        auto *filters=new QHBoxLayout;
        filters->addWidget(issues);filters->addStretch();filters->addWidget(acceptAll);
        review->addLayout(filters);
        preview->setObjectName("importPreview");
        preview->setAccessibleName("匹配结果，勾选要导入的歌曲");
        preview->setItemDelegate(new PreviewDelegate(preview));
        preview->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        preview->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        preview->setUniformItemSizes(true);
        preview->setMinimumHeight(70);
#ifdef QINGYIN_EMBEDDED
        preview->setMinimumHeight(120);
        QScroller::grabGesture(preview->viewport(),QScroller::TouchGesture);
#endif
        review->addWidget(preview,1);
        review->addWidget(matchDetails);
        review->addWidget(candidate);
        auto *searchRow=new QHBoxLayout;
        keywords->setObjectName("importKeywords");
        keywords->setAccessibleName("手动修改搜索词");
        keywords->setPlaceholderText("修改歌名或歌手重搜");
        keywords->setMaxLength(180);
        searchRow->addWidget(keywords,1);searchRow->addWidget(retry);
        review->addLayout(searchRow);
        auto *tools=new QHBoxLayout;
        tools->addWidget(resume);tools->addStretch();tools->addWidget(copy);
        review->addLayout(tools);
        connect(preview,&QListWidget::currentRowChanged,this,&PlaylistTransfer::selectRow);
        connect(preview,&QListWidget::itemChanged,this,[this](QListWidgetItem *row){
            const int i=preview->row(row);
            if(i<0 || i>=tracks.size() || running) return;
            tracks[i].checked=row->checkState()==Qt::Checked && !tracks.at(i).choices.isEmpty();
            updateRow(i);updateSummary();
        });
        connect(candidate,&QComboBox::activated,this,[this](int index){
            const int i=preview->currentRow();
            if(i<0 || i>=tracks.size() || index<0 || index>=tracks.at(i).choices.size()) return;
            auto &m=tracks[i];
            m.selected=index;m.automatic=false;m.checked=true;
            updateRow(i);updateSummary();selectRow(i);
        });
        connect(retry,&QPushButton::clicked,this,[this]{matchOne(preview->currentRow(),false);});
        connect(keywords,&QLineEdit::returnPressed,retry,&QPushButton::click);
        nextSearch.setSingleShot(true);
        connect(&nextSearch,&QTimer::timeout,this,[this]{
            if(running && !job && steps->currentIndex()==1) matchNext();
        });
        connect(resume,&QPushButton::clicked,this,[this]{
            busy(true);progress->setRange(0,tracks.size());matchNext();
        });
        connect(issues,&QCheckBox::toggled,this,[this]{
            int first=-1;
            for(int i=0;i<tracks.size();++i) {
                updateRow(i);
                if(first<0 && !preview->item(i)->isHidden()) first=i;
            }
            preview->setCurrentRow(first);
        });
        connect(acceptAll,&QPushButton::clicked,this,[this]{
            for(int i=0;i<tracks.size();++i) {
                if(tracks.at(i).automatic) tracks[i].checked=true;
                updateRow(i);
            }
            updateSummary();
        });
        connect(copy,&QPushButton::clicked,this,[this]{
            QStringList rows;
            for(const auto &m:std::as_const(tracks)) if(!m.checked) rows.append(songText(m.from));
            if(!rows.isEmpty()) {
                QApplication::clipboard()->setText(rows.join('\n'));
                status->setText(QString("已复制 %1 首未选曲目。").arg(rows.size()));
            }
        });
        auto *savePage=pane();
        savePage->addWidget(caption("保存位置","title"));
        savePage->addWidget(saveTo);
        savePage->addWidget(library,0,Qt::AlignLeft);
        title->setObjectName("importName");
        title->setAccessibleName("歌单名称"); title->setMaxLength(40);
        title->setPlaceholderText("歌单名称");
        savePage->addWidget(title);
        savePage->addWidget(destinationInfo);
        savePage->addStretch();
        connect(saveTo,&QComboBox::currentIndexChanged,this,&PlaylistTransfer::showTarget);
        connect(title,&QLineEdit::textChanged,this,&PlaylistTransfer::showTarget);
        connect(library,&QPushButton::clicked,this,[this]{listDestinations();});
        progress->setTextVisible(false);progress->setFixedHeight(5);
        layout->addWidget(progress);
        status->setAccessibleName("导入状态");
        status->setObjectName("importStatus");
        layout->addWidget(status);
        auto *buttons=new QHBoxLayout;
        buttons->addWidget(back);buttons->addStretch();
#ifdef QINGYIN_PHONE
        pinDismiss(this,cancel);
#else
        buttons->addWidget(cancel);
#endif
        buttons->addWidget(start);
        layout->addLayout(buttons);
        connect(cancel,&QPushButton::clicked,this,&PlaylistTransfer::reject);
        connect(back,&QPushButton::clicked,this,[this]{
            if(steps->currentIndex()==1) {issues->setChecked(false);title->clear();step(0);}
            else {step(1);status->setText(warning);}
        });
        connect(start,&QPushButton::clicked,this,[this]{
            if(running) return;
            if(steps->currentIndex()==0) begin();
            else if(steps->currentIndex()==1) chooseDestination();
            else save();
        });
        updateInput();step(0);
#ifndef QINGYIN_EMBEDDED
        resize(QSize(560,508).boundedTo(screen()->availableGeometry().size()));
#endif
    }
};
void Window::importPlaylist(const Obj &from) {
    if(auto *d=findChild<QDialog *>("importDialog")) {d->raise();return;}
    const auto item=!from.isEmpty()?from:(!queueView && (page.op=="tracks" || page.op=="imported"))?page.item:Obj();
    auto *dialog=new PlaylistTransfer(this,item);
    dialog->open();
#ifdef QINGYIN_EMBEDDED
    if(television) dialog->findChild<QComboBox *>("importMode")->setFocus(Qt::TabFocusReason);
#endif
}
