#include "window.hpp"
#include "phone.hpp"
#include <QFileDialog>
#include <QHBoxLayout>
#include <QNetworkProxy>
#include <QSaveFile>
#include <QSpinBox>
#include <QTcpSocket>
#include "readahead.hpp"

namespace {
QString summary(const Obj &v) {
    const auto q=v["quality"].toString();
    const QStringList modes={"顺序播放","列表循环","单曲循环","随机播放"};
    return QString("%1 · %2 · 缓存 %3 MiB").arg(q=="high"?"高品质":q=="standard"?"标准":"无损",
        modes.at(v["mode"].toInt())).arg(v["cacheMiB"].toInt());
}
QString document(const QUrl &url) {
#ifdef Q_OS_ANDROID
    if(url.scheme()=="content" && !url.host().isEmpty()) return url.toString(QUrl::FullyEncoded);
#endif
    return url.isLocalFile()?url.toLocalFile():QString();
}
bool exportFile(const QString &path,const QByteArray &bytes) {
#ifdef Q_OS_ANDROID
    if(path.startsWith("content://")) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly|QIODevice::Truncate) && file.write(bytes)==bytes.size() && file.flush();
    }
#endif
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
}

int Window::cacheLimit() const {
    return qBound(0,settings.value("cacheMiB",16).toInt(),2048);
}
void Window::setCacheLimit(int limit,bool clear) {
    const int previous=cacheLimit();
    limit=qBound(0,limit,2048);
    settings.setValue("cacheMiB",limit);
    if(ahead && (clear || previous!=limit)) ahead->resizeBuffer(limit*Phone::MiB);
    if(clear || !limit) Phone::clearLegacyCache();
    settings.sync();
}
void Window::phoneSettings() {
    auto *dialog=new QDialog(this);
    dialog->setWindowTitle("缓存与同步");
    dialog->setObjectName("syncDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto *body=dialogBody(dialog,{440,610});
    auto *close=new QPushButton("关闭");
    close->setAutoDefault(false);
    connect(close,&QPushButton::clicked,dialog,&QDialog::reject);
#ifdef QINGYIN_PHONE
    pinDismiss(dialog,close);
#else
    dialog->resize(440,540);
    body->addWidget(close,0,Qt::AlignRight);
#endif
    auto label=[body](QString text) {
        auto *l=new QLabel(text);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        body->addWidget(l);
        return l;
    };
    auto row=[body] {
        auto *line=new QHBoxLayout;
        body->addLayout(line);
        return line;
    };
    auto button=[](QHBoxLayout *line,QString name) {
        auto *b=new QPushButton(name);
        b->setAutoDefault(false);
        b->setMinimumHeight(38);
        line->addWidget(b);
        return b;
    };
    auto *usage=label("");
    auto *cache=row();
    auto *limit=new QSpinBox;
    limit->setRange(0,2048);
    limit->setSuffix(" MiB");
    limit->setValue(cacheLimit());
    cache->addWidget(limit,1);
    auto *save=button(cache,"保存");
    auto *clear=button(cache,"清理");
    limit->setAccessibleName("播放预缓存容量");
    label("播放在线歌曲时自动预读，网络短暂中断时可继续播放。切歌或停止后释放，设为 0 关闭。下载文件不受影响。");
    auto meter=[this,usage]{
        const auto used=ahead?ahead->available():0;
        usage->setText(QString("播放预缓存   %1 / %2 MiB").arg(double(used)/Phone::MiB,0,'f',1).arg(cacheLimit()));
    };
    auto *timer=new QTimer(dialog);
    connect(timer,&QTimer::timeout,dialog,meter);
    timer->start(500);
    auto refresh=[this,limit,meter]{limit->setValue(cacheLimit());meter();};
    refresh();
    label("只同步已保存的音质、播放顺序和缓存容量。");
    auto *files=row();
    auto *write=button(files,"导出配置");
    auto *read=button(files,"导入配置");
    label("可信局域网 · 明文传输。发送端先开启共享，接收端输入对方 IP 并确认请求。");
    auto *send=row();
    auto *address=choiceBox();
    address->setAccessibleName("本机 IP");
    for(const auto &ip:Phone::interfaces()) address->addItem(ip.toString());
    if(!address->count()) address->addItem("无可用地址");
    send->addWidget(address,1);
    auto *share=button(send,"开启共享");
    auto *receive=row();
    auto *ip=new QLineEdit;
    ip->setPlaceholderText("对方 IPv4 地址");
    ip->setMaxLength(15);
    ip->setInputMethodHints(Qt::ImhFormattedNumbersOnly);
    receive->addWidget(ip,1);
    auto *request=button(receive,"确认接收");
    auto *status=label("");
    status->setAccessibleName("同步状态");
    status->setMinimumHeight(52);
    auto *actions=row();
    auto *confirm=button(actions,"确认发送");
    auto *cancel=button(actions,"取消");
#ifdef QINGYIN_PHONE
    // Keep the same top-right control during pending operations.
    cancel->hide();
    disconnect(close,&QPushButton::clicked,dialog,&QDialog::reject);
    connect(close,&QPushButton::clicked,dialog,[=]{
        if(cancel->isEnabled()) cancel->click();
        else dialog->reject();
    });
#endif
    body->addStretch();
    auto *server=new Phone::Share(dialog);
    auto *socket=new QTcpSocket(dialog);
    socket->setProxy(QNetworkProxy::NoProxy);
    socket->setReadBufferSize(1025);
    auto *timeout=new QTimer(dialog);
    timeout->setSingleShot(true);
    auto snapshot=[this]{return Phone::encode(quality,playMode,cacheLimit());};
    auto reset=[=](QString message){
        timeout->stop();
        server->close();
        socket->abort();
        disconnect(confirm,&QPushButton::clicked,dialog,nullptr);
        confirm->setEnabled(false);
        cancel->setEnabled(false);
        close->setText("关闭");
        confirm->setText("确认发送");
        for(auto *b:{request,share,read,write,save,clear}) b->setEnabled(true);
        address->setEnabled(true);
        ip->setEnabled(true);
        status->setText(message);
    };
    auto busy=[=](QString message){
        for(auto *b:{request,share,read,write,save,clear}) b->setEnabled(false);
        address->setEnabled(false);
        ip->setEnabled(false);
        cancel->setEnabled(true);
#ifdef QINGYIN_PHONE
        close->setText("取消");
#endif
        status->setText(message);
    };
    reset("等待操作");
    connect(cancel,&QPushButton::clicked,dialog,[=]{reset("已取消");});
    connect(dialog,&QDialog::finished,dialog,[=]{reset({});});
    connect(save,&QPushButton::clicked,dialog,[=]{
        setCacheLimit(limit->value());refresh();reset("已保存缓存容量");
    });
    connect(clear,&QPushButton::clicked,dialog,[=]{
        setCacheLimit(cacheLimit(),true);refresh();reset("已清理可释放的缓存，播放时会继续预读");
    });
    auto preview=[=](QByteArray bytes){
        const auto v=Phone::decode(bytes);
        if(v.isEmpty()) {reset("不是有效的轻音配置，未更改设置。");return;}
        busy("即将应用 "+summary(v)+"。播放时自动预读。");
        confirm->setText("确认应用");
        confirm->setEnabled(true);
        connect(confirm,&QPushButton::clicked,dialog,[=]{
            quality=v["quality"].toString();
            settings.setValue("quality",quality);
            setMode(v["mode"].toInt());
            settings.setValue("mode",playMode);
            setCacheLimit(v["cacheMiB"].toInt());
            updatePlayer();refresh();
            reset(settings.status()==QSettings::NoError?"设置已应用":"已应用，但未能保存到本机");
        });
    };
    for(auto *b:{read,write}) connect(b,&QPushButton::clicked,dialog,[=]{
        const bool exporting=b==write;
        auto *picker=new QFileDialog(dialog,b->text());
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setSupportedSchemes({"file","content"});
        picker->setNameFilter("轻音配置 (*.json)");
        if(exporting) {
            picker->setAcceptMode(QFileDialog::AcceptSave);
            picker->setDefaultSuffix("json");
            picker->selectFile("qingyin.json");
        } else picker->setFileMode(QFileDialog::ExistingFile);
        connect(picker,&QDialog::accepted,dialog,[=]{
            const auto path=document(picker->selectedUrls().value(0));
            if(path.isEmpty()) {reset("无法使用此位置");return;}
            if(exporting) reset(exportFile(path,snapshot())?"配置已导出":"写入失败");
            else {
                QFile file(path);
                if(!file.open(QIODevice::ReadOnly)) {reset("无法读取配置");return;}
                preview(file.read(1025));
            }
        });
        picker->open();
    });
    server->expired=[=]{reset("共享已超时或对方已断开");};
    server->requested=[=](QString peer){
        const auto bytes=snapshot();
        status->setText(peer+" 请求接收 "+summary(Phone::decode(bytes))+"。请核对设备。");
        confirm->setText("确认发送");
        confirm->setEnabled(true);
        connect(confirm,&QPushButton::clicked,dialog,[=]{
            reset(server->approve(bytes)?"已发送，请在对方设备确认应用":"连接已失效");
        });
    };
    connect(share,&QPushButton::clicked,dialog,[=]{
        if(!server->listen(QHostAddress(address->currentText()))) {reset("无法开启共享，请检查局域网连接或端口占用。");return;}
        busy("共享已开启，60 秒内等待对方请求。确认前不会发送设置。");
    });
    connect(request,&QPushButton::clicked,dialog,[=]{
        const QHostAddress peer(ip->text());
        if(peer.toString()!=ip->text() || Phone::interfaces(peer).isEmpty()) {
            reset("请填写同一局域网内的私有 IPv4 地址。");return;
        }
        busy("等待对方确认发送…");
        timeout->start(65000);
        socket->connectToHost(peer,39671);
    });
    connect(timeout,&QTimer::timeout,dialog,[=]{reset("请求已超时");});
    connect(socket,&QTcpSocket::connected,dialog,[=]{socket->write("QINGYIN/1\n");});
    connect(socket,&QTcpSocket::readyRead,dialog,[=]{
        if(socket->bytesAvailable()>1024) reset("配置过大，已拒绝");
    });
    connect(socket,&QTcpSocket::errorOccurred,dialog,[=](auto error){
        if(timeout->isActive() && error!=QAbstractSocket::RemoteHostClosedError) reset("连接失败，请检查对方是否已开启共享。");
    });
    connect(socket,&QTcpSocket::disconnected,dialog,[=]{
        if(!timeout->isActive()) return;
        timeout->stop();
        if(socket->bytesAvailable()) preview(socket->readAll());
        else reset("对方取消或连接已关闭");
    });
    dialog->open();
}
