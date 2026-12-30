#include "window.hpp"
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#ifdef QINGYIN_EMBEDDED
#include <QScroller>
#include <QApplication>
#include <QStackedWidget>
#include "tvfiles.hpp"
#endif
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {
constexpr int maxSize = 1024 * 1024;
QString sourceDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/sources";
}
QString sourcePath(const QString &id) {
    return sourceDir()+"/"+id+".js";
}
QString digest(const QByteArray &script) {
    return QString::fromLatin1(QCryptographicHash::hash(script,QCryptographicHash::Sha256).toHex());
}
bool validId(const QString &id) {
    static const QRegularExpression hex("^[0-9a-f]{64}$");
    return hex.match(id).hasMatch();
}
QString sourceName(const Obj &meta) {
    const auto info=meta["info"].toObject();
    return (info["name"].toString()+"  "+info["version"].toString()).trimmed();
}
}

Obj Window::scriptInfo(const QString &id) const {
    if(!validId(id)) return {};
    return QJsonDocument::fromJson(settings.value("sources/"+id).toByteArray()).object();
}

// A null string uses the original provider. A missing or changed script must fail closed.
QString Window::selectedScript(const QString &provider,bool viaLx) const {
    if(!viaLx && !settings.value("useSourceForPlatforms",true).toBool()) return {};
    const auto id=settings.value("activeSource").toString();
    const auto key=provider=="kugou"?QString("kg"):provider;
    if(!scriptInfo(id)["abilities"].toObject().contains(key)) return {};
    QFile file(sourcePath(id));
    if(!QFileInfo(file).isFile() || QFileInfo(file).isSymLink()) return QStringLiteral("");
    if(!file.open(QIODevice::ReadOnly) || file.size()>maxSize) return QStringLiteral("");
    const auto script=file.read(maxSize+1);
    if(digest(script)!=id) return QStringLiteral("");
    return QString::fromUtf8(script);
}

bool Window::saveScript(const QByteArray &script,const Obj &result) {
    if(script.isEmpty() || script.size()>maxSize || !script.isValidUtf8() ||
       result["abilities"].toObject().isEmpty() || !QDir().mkpath(sourceDir())) return false;
    const auto id=digest(script);
    QSaveFile file(sourcePath(id));
    if(!file.open(QIODevice::WriteOnly)) return false;
#ifndef Q_OS_WIN
    if(!file.setPermissions(QFile::ReadOwner|QFile::WriteOwner)) return false;
#endif
    if(file.write(script)!=script.size() || !file.commit()) return false;
    // Never put the download link, script, or arbitrary worker fields in QSettings.
    const auto info=result["info"].toObject();
    Obj label;
    for(const auto &field:{"name","version"}) {
        const auto value=info[field].toString();
        if(!value.contains("://")) label[field]=value.left(128);
    }
    if(label["name"].toString().isEmpty()) label["name"]="LX Music 音源";
    Obj saved{{"info",label},{"abilities",result["abilities"]}};
    for(auto key:{"downloads","caches"}) {
        QJsonArray ids;
        for(const auto &entry:result[key].toArray())
            if(result["abilities"].toObject().contains(entry.toString())) ids.append(entry);
        if(result.contains(key)) saved[key]=ids;
    }
    settings.setValue("sources/"+id,QJsonDocument(saved).toJson(QJsonDocument::Compact));
    settings.sync();
    return settings.status()==QSettings::NoError;
}

void Window::updateSourceButton() {
    const auto info=scriptInfo(settings.value("activeSource").toString());
    const auto key=source=="kugou"?QString("kg"):source;
    const bool enabled=source=="lx"?!info.isEmpty():
        settings.value("useSourceForPlatforms",true).toBool() && info["abilities"].toObject().contains(key);
    menuButton->setIcon(glyph("menu",enabled?colors().accent:colors().second,20));
#ifdef QINGYIN_PHONE
    if(!television) {
        menuButton->setAccessibleName("设置");
        menuButton->setToolTip("设置");
        return;
    }
#endif
    menuButton->setToolTip(enabled?"正在使用 LX 音源 · "+sourceName(info).toHtmlEscaped():"更多 · 本地文件与音源");
}

void Window::refreshSources() {
    updateSourceButton();
    lxCatalog->clear();
    if(source!="lx") return;
    const auto abilities=scriptInfo(settings.value("activeSource").toString())["abilities"].toObject();
    for(const auto &id:{"kg","kugou","kw","tx","wy","mg"}) {
        const QString p=id;
        if(abilities.contains(p=="kugou"?QString("kg"):p)) lxCatalog->addItem(nameOf(p),p);
    }
    const int chosen=lxCatalog->findData(settings.value("lxCatalog"));
    if(chosen>=0) lxCatalog->setCurrentIndex(chosen);
}

void Window::showSourceHome() {
    const auto info=scriptInfo(settings.value("activeSource").toString());
    if(!lxCatalog->count()) {
        setEmpty("music","添加 LX Music 音源","从本地文件或 HTTPS 链接导入可信的桌面版音源，再选择启用。","管理音源","sources");
        return;
    }
    auto name=emptyTitle->fontMetrics().elidedText(sourceName(info),Qt::ElideRight,qMax(180,width()-96));
    setEmpty("search",name,"已启用 · 选择右上方曲库，输入歌名或歌手搜索。播放时会使用此音源。","切换或管理音源","sources");
}

void Window::sourceDialog() {
    if(sourceManager) {sourceManager->raise();return;}
    auto *dialog=new QDialog(this);
    sourceManager=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
#ifdef QINGYIN_EMBEDDED
    const bool embedded=!television && !QApplication::activeModalWidget();
    if(embedded) {
        dialog->setWindowFlags(Qt::Widget);
        dialog->setAutoFillBackground(true);
    }
#endif
    dialog->setWindowTitle("LX Music 音源");
    auto layout=dialogBody(dialog,{532,540});
#ifndef QINGYIN_EMBEDDED
    dialog->resize(532,462);
    layout->setContentsMargins(20,18,20,16);
#endif
    layout->setSpacing(10);
    auto intro=new QLabel("仅导入可信且获授权的桌面版 .js 音源。播放时脚本能获取曲目信息和音质，可访问公网 HTTPS 服务。轻音不会向脚本发送登录凭据。");
    intro->setWordWrap(true);
    intro->setObjectName("fine");
    layout->addWidget(intro);
    auto imports=new QHBoxLayout;
    auto add=new QPushButton("导入 .js…");
    auto link=new QLineEdit;
    link->setObjectName("sourceLink");
    link->setMaxLength(4097);
    link->setPlaceholderText("https://…  音源直链");
    link->setAccessibleName("LX Music 音源 HTTPS 链接");
    link->setInputMethodHints(Qt::ImhSensitiveData|Qt::ImhNoPredictiveText|Qt::ImhUrlCharactersOnly);
    auto fetch=new QPushButton("从链接导入");
    fetch->setObjectName("soft");
#ifdef QINGYIN_EMBEDDED
    layout->addWidget(link);
    imports->addWidget(add);
    imports->addStretch();
#else
    imports->addWidget(add);
    imports->addWidget(link,1);
#endif
    imports->addWidget(fetch);
    layout->addLayout(imports);
    auto choices=new QListWidget;
    choices->setObjectName("sourceChoices");
    choices->setAccessibleName("音源列表");
#ifdef QINGYIN_EMBEDDED
    constexpr int sourceRowHeight=46;
    choices->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(choices->viewport(),QScroller::TouchGesture);
#else
    constexpr int sourceRowHeight=36;
#endif
    layout->addWidget(choices,1);
    auto detail=new QLabel;
    detail->setWordWrap(true);
    detail->setTextFormat(Qt::PlainText);
    detail->setObjectName("fine");
    layout->addWidget(detail);
    auto *shared=new QCheckBox("在音源支持的其他平台也使用它播放");
    shared->setObjectName("shareLxSource");
    // Keep an existing pre-channel selection working. New LX channel imports
    // are private to that channel unless the user explicitly opts in.
    const auto wasShared=settings.value("useSourceForPlatforms",
        source!="lx" || !settings.value("activeSource").toString().isEmpty()).toBool();
    shared->setChecked(wasShared);
    layout->addWidget(shared);
    auto actions=new QHBoxLayout;
    auto remove=new QPushButton("删除");
    auto select=new QPushButton("使用所选音源");
    auto close=new QPushButton("关闭");
    select->setObjectName("primary");
    for(auto b:{add,fetch,remove,select,close}) {
        b->setAutoDefault(false);
#ifdef QINGYIN_EMBEDDED
        b->setMinimumHeight(42);
#endif
    }
    actions->addWidget(remove);
    actions->addStretch();
#ifdef QINGYIN_PHONE
    pinDismiss(dialog,close);
#else
    actions->addWidget(close);
#endif
    actions->addWidget(select);
    layout->addLayout(actions);
    auto current=[choices]{
        return choices->currentItem()?choices->currentItem()->data(Qt::UserRole).toString():QString();
    };
    const auto updateActions=[=]{
        const auto id=current();
        remove->setEnabled(!id.isEmpty() && !sourceJob);
        shared->setEnabled(!id.isEmpty() && !sourceJob);
        select->setEnabled(!sourceJob && (id!=settings.value("activeSource").toString() ||
            (!id.isEmpty() && shared->isChecked()!=wasShared)));
    };
    connect(shared,&QCheckBox::toggled,dialog,updateActions);
    connect(choices,&QListWidget::currentRowChanged,dialog,[=]{
        const auto id=current();
        updateActions();
        if(id.isEmpty()) {detail->setText("使用平台本身提供的播放地址。");return;}
        const auto meta=scriptInfo(id);
        const auto abilities=meta["abilities"].toObject();
        QStringList names;
        for(auto it=abilities.constBegin();it!=abilities.constEnd();++it) {
            QStringList q;
            for(const auto &v:it.value().toArray()) q<<v.toString();
            names<<(it.key()=="kg"?"酷狗两版":nameOf(it.key()))+" ("+q.join(" / ")+")"+
                (meta["downloads"].toArray().contains(it.key())?" · 支持下载":" · 仅播放");
        }
        detail->setText(names.join("  ·  ")+"    ·    "+id.left(10));
    });
    auto populate=[=](const QString &preferred){
        const auto active=settings.value("activeSource").toString();
        choices->clear();
        auto append=[&](QString name,QString id){
            auto row=new QListWidgetItem((active==id?"✓  ":"    ")+name,choices);
            row->setData(Qt::UserRole,id);
            row->setSizeHint(QSize(160,sourceRowHeight));
            if(id==preferred) choices->setCurrentItem(row);
        };
        append("平台默认",{});
        settings.beginGroup("sources");
        const auto ids=settings.childKeys();
        settings.endGroup();
        for(const auto &id:ids) if(validId(id)) append(sourceName(scriptInfo(id)),id);
        if(!choices->currentItem()) choices->setCurrentRow(0);
    };
    populate(settings.value("activeSource").toString());
    const auto startImport=[=](const Obj &request,const QByteArray &local=QByteArray()){
        if(sourceJob) return;
        choices->setEnabled(false);
        link->setEnabled(false);
        for(auto b:{add,fetch,select,remove}) b->setEnabled(false);
        shared->setEnabled(false);
        detail->setText(local.isEmpty()?"正在下载并离线检查音源…":"正在离线检查音源…");
        sourceJob=bridge.request(request,[=,guard=QPointer<QDialog>(dialog)](const Obj &r){
            if(!guard || sourceManager!=guard) return;
            sourceJob=nullptr;
            choices->setEnabled(true);
            link->setEnabled(true);
            add->setEnabled(true);
            fetch->setEnabled(true);
            const auto script=local.isEmpty()?QByteArray::fromBase64(r["scriptBase64"].toString().toLatin1()):local;
            const auto id=digest(script);
            const bool known=settings.contains("sources/"+id);
            if(r["ok"].toBool() && saveScript(script,r)) {
                populate(id);
                detail->setText((known?"已更新已有副本 · ":"已导入 · ")+detail->text());
            } else {
                populate(current());
                detail->setText(r["ok"].toBool()?"无法保存音源文件。":Bridge::errorText(r,"lx"));
            }
        });
    };
    connect(link,&QLineEdit::returnPressed,fetch,&QPushButton::click);
    connect(fetch,&QPushButton::clicked,dialog,[=]{
        const auto input=link->text().trimmed();
        const QUrl url(input,QUrl::StrictMode);
        if(input.size()>4096 || !url.isValid() || url.scheme()!="https" || url.host().isEmpty()
            || !url.userInfo().isEmpty() || url.hasFragment() || url.port(443)!=443) {
            detail->setText("请输入不带账号、密码或片段的公网 HTTPS 音源直链。");
            return;
        }
        link->setText({}); // Drop the undo history along with the URL.
        startImport({{"provider","lx"},{"op","lx-import"},{"link",input}});
    });
    const auto readScript=[=](const QString &path){
        if(path.isEmpty()) return;
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)) {detail->setText("无法读取音源文件。");return;}
        const auto script=file.read(maxSize+1);
        if(file.error()!=QFileDevice::NoError || script.isEmpty() || script.size()>maxSize || !script.isValidUtf8()) {
            detail->setText("请选择不超过 1 MiB 的 UTF-8 JavaScript 文件。");return;
        }
        startImport({{"provider","lx"},{"op","lx-info"},{"script",QString::fromUtf8(script)}},script);
    };
    connect(add,&QPushButton::clicked,dialog,[=]{
#ifdef QINGYIN_EMBEDDED
        if(television && !TvFiles::hasDocumentPicker()) {
            TvFiles::choose(dialog,"导入 LX Music 音源",{"*.js"},readScript);
            return;
        }
#endif
        auto *f=new QFileDialog(dialog,"导入 LX Music 音源");
        f->setAttribute(Qt::WA_DeleteOnClose);
        f->setFileMode(QFileDialog::ExistingFile);
#ifdef Q_OS_ANDROID
        f->setSupportedSchemes({"file","content"});
#else
        f->setNameFilter("LX Music 音源 (*.js)");
#endif
        connect(f,&QDialog::accepted,dialog,[f,readScript]{
            const auto url=f->selectedUrls().value(0);
            if(url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) readScript(url.toLocalFile());
#ifdef Q_OS_ANDROID
            else if(url.scheme()=="content") readScript(url.toString(QUrl::FullyEncoded));
#endif
        });
        f->open();
    });
    const auto changed=[this]{
        refreshSources();
        if(source!="lx") return;
        updateAccount();
        // The backing page can be hidden behind the queue or a local file.
        // Discard obsolete catalog results without interrupting playback.
        history.clear();
        if(page.op=="local") {search->clear();return;}
        const bool showingQueue=queueView;
        home();
        if(showingQueue) showQueue(true);
    };
    connect(remove,&QPushButton::clicked,dialog,[=]{
        const auto id=current();
        if(!validId(id) || !confirmAction(dialog,"删除音源","删除轻音保存的这份音源副本？原文件会保留。")) return;
        if(QFile::exists(sourcePath(id)) && !QFile::remove(sourcePath(id))) {
            detail->setText("未能删除音源文件。");return;
        }
        settings.remove("sources/"+id);
        settings.remove("offlineRights/"+id);
        if(id==settings.value("activeSource").toString()) settings.remove("activeSource");
        populate(settings.value("activeSource").toString());
        changed();
    });
    connect(select,&QPushButton::clicked,dialog,[=]{
        settings.setValue("activeSource",current());
        if(!current().isEmpty()) settings.setValue("useSourceForPlatforms",shared->isChecked());
        changed();
        showNotice("音源选择已保存，下次播放生效。",3000);
        dialog->accept();
    });
    connect(close,&QPushButton::clicked,dialog,&QDialog::reject);
    connect(dialog,&QDialog::finished,this,[this,dialog]{
        if(sourceManager!=dialog) return;
        bridge.abort(sourceJob);
        sourceManager.clear();
    });
#ifdef QINGYIN_EMBEDDED
    if(embedded) {
        pages->setEnabled(false);
        connect(dialog,&QDialog::finished,this,[this]{
            pages->setEnabled(true);
            loginButton->setFocus();
        });
        dialog->show();
        dialog->raise();
        return;
    }
#endif
    dialog->open();
}
