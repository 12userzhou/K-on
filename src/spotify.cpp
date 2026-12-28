#include "spotify.hpp"
#include "widgets.hpp"
#include <QDesktopServices>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {
const QString redirect="http://127.0.0.1/callback";
const QRegularExpression clientId("^[A-Za-z0-9]{32}$");

bool validAuthorization(const QUrl &url,const QString &id) {
    if(!url.isValid() || url.adjusted(QUrl::RemoveQuery)!=QUrl("https://accounts.spotify.com/authorize")) return false;
    QUrlQuery query(url);
    const auto value=[&](const QString &key){return query.queryItemValue(key,QUrl::FullyDecoded);};
    static const QRegularExpression opaque("^[A-Za-z0-9_-]{43}$");
    const auto callback=value("redirect_uri");
    const int port=QUrl(callback,QUrl::StrictMode).port();
    QUrl expected(redirect);
    if(port<1024 || port>65535) return false;
    expected.setPort(port);
    return query.queryItems().size()==7 && value("client_id")==id && value("response_type")=="code" &&
           callback==expected.toString() && value("show_dialog")=="true" && value("code_challenge_method")=="S256" &&
           opaque.match(value("state")).hasMatch() && opaque.match(value("code_challenge")).hasMatch();
}
}

SpotifyLogin::SpotifyLogin(QWidget *parent) : QDialog(parent),bridge(this) {
    setWindowTitle("Spotify 登录");
    setStyleSheet(::styleSheet(colors()));
    auto *layout=dialogBody(this,{430,502});
#ifndef QINGYIN_EMBEDDED
    setFixedWidth(430);
    layout->setContentsMargins(24,22,24,20);
#endif
    layout->setSpacing(12);
    auto label=[layout](QString text,QString style="fine"){
        auto *l=new QLabel(text);
        l->setObjectName(style);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        layout->addWidget(l);
        return l;
    };
    label("登录 Spotify","hero");
    label("在系统浏览器中授权。这里只显示账号名称，关闭窗口即清除。歌单和播放请使用 Spotify 官方服务。");
    label("在开发者面板登记以下回调地址，端口由系统临时分配。");
    auto *setup=new QBoxLayout(QBoxLayout::LeftToRight);
#ifdef QINGYIN_EMBEDDED
    setup->setDirection(QBoxLayout::TopToBottom);
#endif
    auto *uri=new QLabel(redirect);
    uri->setObjectName("title");
    uri->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
    auto *dashboard=new QPushButton("开发者面板");
    dashboard->setObjectName("soft");
    dashboard->setAutoDefault(false);
    setup->addWidget(uri,1);
    setup->addWidget(dashboard);
    layout->addLayout(setup);
    client=new QLineEdit;
    client->setPlaceholderText("应用 Client ID（请勿输入 Client Secret）");
    client->setAccessibleName("Spotify Client ID");
    const auto preset=qEnvironmentVariable("QINGYIN_SPOTIFY_CLIENT_ID").trimmed();
    if(clientId.match(preset).hasMatch()) client->setText(preset);
    layout->addWidget(client);
    status=label("");
    auto *row=new QHBoxLayout;
    layout->addLayout(row);
    official=new QPushButton("打开 Spotify 网页版");
    row->addWidget(official);
    row->addStretch();
    action=new QPushButton;
    action->setObjectName("primary");
    row->addWidget(action);
#ifdef QINGYIN_EMBEDDED
    row->setDirection(QBoxLayout::TopToBottom);
    auto *close=new QPushButton("关闭");
    close->setAutoDefault(false);
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    row->addWidget(close);
#endif
    for(auto *b:{action,official,dashboard}) b->setCursor(Qt::PointingHandCursor);
    action->setDefault(true);
    official->setAutoDefault(false);
    connect(dashboard,&QPushButton::clicked,this,[this]{
        if(!QDesktopServices::openUrl(QUrl("https://developer.spotify.com/dashboard"))) status->setText("无法打开系统浏览器。");
    });
    connect(official,&QPushButton::clicked,this,[this]{
        if(!QDesktopServices::openUrl(QUrl("https://open.spotify.com/"))) status->setText("无法打开系统浏览器。");
    });
    connect(action,&QPushButton::clicked,this,[this]{
        if(job || expiry.isActive()) reset();
        else authorize();
    });
    expiry.setSingleShot(true);
    connect(&expiry,&QTimer::timeout,this,[this]{reset("本次登录已过期。");});
    reset();
}
SpotifyLogin::~SpotifyLogin() {bridge.abort(job);}
void SpotifyLogin::done(int result) {
    reset();
    QDialog::done(result);
}
void SpotifyLogin::reset(const QString &message) {
    bridge.abort(job);
    expiry.stop();
    launched=false;
    client->setEnabled(true);
    status->setText(message.isEmpty()?"需要有权使用该应用的 Spotify 账号。":message);
    action->setText("在浏览器中授权");
}
void SpotifyLogin::authorize() {
    const auto id=client->text().trimmed();
    if(!clientId.match(id).hasMatch()) {
        reset("请填写开发者面板上的 32 位 Client ID。");
        client->setFocus();
        return;
    }
    action->setText("取消授权");
    client->setEnabled(false);
    status->setText("正在启动授权…");
    job=bridge.request({{"op","spotify-login"},{"provider","spotify"},{"clientId",id}},[this,id](const Obj &r){
        if(r.contains("event")) {
            const QUrl url(r["url"].toString(),QUrl::StrictMode);
            if(launched || r["event"]!="authorize" || !validAuthorization(url,id)) {
                reset("授权地址无效，已停止登录。");
                return;
            }
            launched=true;
            status->setText("请在五分钟内完成浏览器授权，随后回到这里。");
            if(!QDesktopServices::openUrl(url)) reset("无法打开系统浏览器。");
            return;
        }
        job=nullptr;
        if(!r["ok"].toBool()) {reset(Bridge::errorText(r,"spotify"));return;}
        const auto name=r["name"].toString().trimmed();
        const int seconds=r["expiresIn"].toInt();
        if(!launched || name.isEmpty() || seconds<1 || seconds>3600) {reset("无法确认账号，请重试。");return;}
        status->setText("已登录  ·  "+name.left(80));
        action->setText("退出本次登录");
        expiry.start(seconds*1000);
    });
}
