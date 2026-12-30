#include "window.hpp"
#include "phone.hpp"
#include <QFileDialog>
#include <QJsonArray>
#include <QRegularExpression>
#include <QProgressBar>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QVBoxLayout>

namespace {
// A private bridge keeps cancellation independent of playback and login jobs.
class AudioTask final:public QObject {
    Bridge bridge{this};
    RequestJob *job=nullptr;
public:
    Phone::Transfer transfer{this};
    explicit AudioTask(QObject *parent):QObject(parent){}
    ~AudioTask() override {bridge.abort(job);}
    void run(Obj request,QString path,qint64 size,std::function<void(QString)> done) {
        job=bridge.request(request,[=](const Obj &r){
            job=nullptr;
            const auto pin=r["pin"].toString();
            if(!r["ok"].toBool() || QHostAddress(pin).isNull()) {done({});return;}
            transfer.fetch(QUrl(r["url"].toString(),QUrl::StrictMode),path,size,done,pin);
        });
    }
};

bool saveAudio(const QString &source,const QUrl &dest) {
    QFile input(source);
    if(!input.open(QIODevice::ReadOnly)) return false;
    auto copy=[&](QFileDevice &file) {
        while(!input.atEnd()) {
            const auto bytes=input.read(128*1024);
            if(bytes.isEmpty() || file.write(bytes)!=bytes.size()) return false;
        }
        return input.error()==QFileDevice::NoError && file.flush();
    };
#ifdef Q_OS_ANDROID
    if(dest.scheme()=="content" && !dest.host().isEmpty()) {
        QFile file(dest.toString(QUrl::FullyEncoded));
        return file.open(QIODevice::WriteOnly|QIODevice::Truncate) && copy(file);
    }
#endif
    if(!dest.isLocalFile()) return false;
    QSaveFile file(dest.toLocalFile());
    return file.open(QIODevice::WriteOnly) && copy(file) && file.commit();
}
}

Obj Window::lxRequest(const Obj &item,const QString &script,const QString &op) const {
    Obj song;
    for(const auto field:{"provider","id","title","artist","album","albumId","seconds",
                          "audioId","songId","mediaId","contentId"}) {
        const auto value=item.value(field);
        if(value.isString() || value.isDouble()) song[field]=value;
    }
    Obj request{{"op",op},{"provider",item["provider"]},{"script",script},{"item",song},{"quality",quality}};
    return request;
}
bool Window::downloadable(const Obj &item) const {
    if(item["id"].toString().isEmpty() || item["kind"]=="playlist") return false;
    if(!item["viaLx"].toBool() && !settings.value("useSourceForPlatforms",true).toBool()) return false;
    const auto provider=item["provider"].toString();
    const auto id=settings.value("activeSource").toString();
    const auto meta=scriptInfo(id);
    const auto key=provider=="kugou"?QString("kg"):provider;
    if(!meta["abilities"].toObject().contains(key)) return false;
    return meta["downloads"].toArray().contains(key);
}
void Window::downloadTrack(Obj item) {
    if(item.isEmpty()) {showNotice("请先选择歌曲，或长按列表中的一首歌。");return;}
    if(item["provider"]=="local") {showNotice("这首歌已在本地。");return;}
    const auto script=selectedScript(item["provider"].toString(),item["viaLx"].toBool());
    if(script.isEmpty() || !downloadable(item)) {
        showNotice(script.isEmpty()?"请先选择支持此曲库的授权 LX 音源。平台会员播放不含离线权限。":
            "此音源不支持下载。请选择标有「支持下载」的曲库。",10000);
        return;
    }
    auto dir=std::make_shared<QTemporaryDir>();
    if(!dir->isValid()) {showNotice("无法创建下载临时文件。");return;}
    const auto path=dir->filePath("track");
    auto *dialog=new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("下载歌曲");
    dialog->setObjectName("audioTransfer");
    auto *body=dialogBody(dialog,{380,220});
    auto *cancel=new QPushButton("取消");
#ifdef QINGYIN_PHONE
    pinDismiss(dialog,cancel);
#else
    body->addWidget(cancel,0,Qt::AlignRight);
#endif
    auto *titleLabel=new QLabel(item["title"].toString().left(80));
    titleLabel->setTextFormat(Qt::PlainText);
    titleLabel->setWordWrap(true);
    body->addWidget(titleLabel);
    auto *progress=new QProgressBar;
    progress->setRange(0,0);
    body->addWidget(progress);
    auto *status=new QLabel("正在请求下载…");
    status->setWordWrap(true);
    body->addWidget(status);
    connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
    auto *task=new AudioTask(dialog);
    task->transfer.progress=[progress,status](qint64 received,qint64 total) {
        if(total>0) {progress->setRange(0,100);progress->setValue(int(received*100/total));}
        status->setText(QString("已接收 %1 MiB").arg(double(received)/Phone::MiB,0,'f',1));
    };
    dialog->open();
    const auto size=512*Phone::MiB;
    auto request=lxRequest(item,script,"lx-download");
    task->run(request,path,size,[=](QString type){
        progress->hide();
        if(type.isEmpty()) {
            status->setText("下载失败，请检查音源授权、网络和可用空间。");
            cancel->setText("关闭");
            return;
        }
        status->setText("请选择保存位置。");
        auto *picker=new QFileDialog(dialog,"保存歌曲");
        picker->setAcceptMode(QFileDialog::AcceptSave);
        picker->setSupportedSchemes({"file","content"});
        auto title=item["title"].toString().left(80);
        title.replace(QRegularExpression(R"rx([\\/:*?"<>|\x00-\x1f])rx"),"_");
        picker->selectFile((title.isEmpty()?QString("轻音"):title)+"."+type);
        connect(picker,&QDialog::accepted,dialog,[=]{
            const bool ok=saveAudio(dir->filePath("track"),picker->selectedUrls().value(0));
            dialog->accept();
            showNotice(ok?"歌曲已保存":"写入失败，请检查保存位置。");
        });
        connect(picker,&QDialog::rejected,dialog,&QDialog::reject);
        picker->open();
    });
}
