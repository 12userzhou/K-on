#include "websession.hpp"
#include <QApplication>
#include <QFileInfo>
#include <sys/stat.h>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QNetworkCookie>
#include <QPushButton>
#include <QScreen>
#include <QSocketNotifier>
#include <QTimer>
#include <QVBoxLayout>
#include <QWebEngineCookieStore>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineView>
#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>

namespace {
class LoginRequests final : public QWebEngineUrlRequestInterceptor {
    const WebSession policy;
public:
    explicit LoginRequests(const QString &id):policy(id){}
    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        const auto url=info.requestUrl();
        if(info.resourceType()==QWebEngineUrlRequestInfo::ResourceTypeMainFrame) {
            if(!policy.permits(url) && url.toString()!="about:blank") info.block(true);
            return;
        }
        // Site-only windows never return any login fields.
        if((!policy.siteOnly() && info.resourceType()==QWebEngineUrlRequestInfo::ResourceTypeMedia) ||
           (url.scheme()!="https" && url.scheme()!="data" && url.scheme()!="about" &&
            url.scheme()!="blob" && url.scheme()!="wss")) info.block(true);
    }
};
class SignInPage final : public QWebEnginePage {
public:
    using QWebEnginePage::QWebEnginePage;
protected:
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel,const QString &,int,const QString &) override {}
    QStringList chooseFiles(FileSelectionMode,const QStringList &,const QStringList &) override {return {};}
};
}

int main(int argc,char **argv) {
    const rlimit noCore{0,0};
    setrlimit(RLIMIT_CORE,&noCore);
    if(argc!=2 && argc!=3) return 2;
    const QString id=QString::fromLatin1(argv[1]);
    const QString method=argc==3?QString::fromLatin1(argv[2]):QStringLiteral("web");
    WebSession login(id);
    if(!login.acceptsMethod(method)) return 2;
    struct stat channel{};
    if(!login.siteOnly() && (fstat(fileno(stdout),&channel)!=0 || !S_ISFIFO(channel.st_mode))) return 2;
    qunsetenv("QTWEBENGINE_REMOTE_DEBUGGING");
    qunsetenv("QTWEBENGINE_DISABLE_SANDBOX");
    qunsetenv("QTWEBENGINE_CHROMIUM_FLAGS");
    QApplication app(argc,argv);
    // The parent holds the write end until cancellation or shutdown. EOF
    // also closes temporary website windows if the player goes away.
    if(fstat(STDIN_FILENO,&channel)==0 && S_ISFIFO(channel.st_mode)) {
        auto *pipe=new QSocketNotifier(STDIN_FILENO,QSocketNotifier::Read,&app);
        QObject::connect(pipe,&QSocketNotifier::activated,&app,[&app,pipe]{
            pipe->setEnabled(false);
            app.quit();
        });
    }
    app.setApplicationName("qingyin-login");
    app.setDesktopFileName("qingyin");
    LoginRequests interceptor(id);
    QWebEngineProfile profile;
    if(!profile.isOffTheRecord()) return 2;
    profile.setHttpCacheType(QWebEngineProfile::MemoryHttpCache);
    profile.setPersistentCookiesPolicy(QWebEngineProfile::NoPersistentCookies);
    profile.setUrlRequestInterceptor(&interceptor);
    QWidget window;
    window.resize(QSize(1040,760).boundedTo(app.primaryScreen()->availableGeometry().size()));
    window.setWindowTitle(login.siteOnly()?"轻音 · 平台官网":"轻音 · 平台网页登录");
    auto *layout=new QVBoxLayout(&window);
    auto *bar=new QHBoxLayout;
    auto *origin=new QLabel;
    origin->setTextFormat(Qt::PlainText);
    auto *refresh=new QPushButton("重新打开");
    auto *cancel=new QPushButton("取消");
    auto *confirm=new QPushButton("授权轻音使用本次登录");
    confirm->setEnabled(false);
    confirm->setVisible(!login.siteOnly());
    if(login.siteOnly()) cancel->setText("关闭官网");
    bar->addWidget(origin,1);
    bar->addWidget(refresh);
    bar->addWidget(cancel);
    bar->addWidget(confirm);
    layout->addLayout(bar);
    auto *notice=new QLabel("请在下方官网完成登录，再点右上角授权。仅本次登录会传给轻音，请勿输入其他网站的凭据。");
    if(login.siteOnly()) notice->setText("这是独立的临时官网窗口。登录和播放由平台提供，账号不会传给轻音。关闭窗口即结束会话。");
    notice->setWordWrap(true);
    layout->addWidget(notice);
    const QString instructions=notice->text();
    bool submitted=false, expired=false, openPanel=true;
    auto policy=[&](QWebEnginePage *page) {
        auto *s=page->settings();
        s->setAttribute(QWebEngineSettings::FullScreenSupportEnabled,false);
        s->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard,false);
        s->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls,false);
        s->setAttribute(QWebEngineSettings::AllowRunningInsecureContent,false);
        s->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture,true);
        page->setAudioMuted(!login.siteOnly());
    };
    auto *view=new QWebEngineView;
    auto *page=new SignInPage(&profile,view);
    view->setPage(page);
    policy(page);
    view->setContextMenuPolicy(Qt::NoContextMenu);
    layout->addWidget(view,1);
    QObject::connect(page,&QWebEnginePage::urlChanged,&window,[origin](const QUrl &url){
        origin->setText("登录网站  "+url.host());
    });
    QObject::connect(page,&QWebEnginePage::loadFinished,&window,[&](bool success){
        if(!success) {
            if(login.session().isEmpty()) notice->setText("网页未能载入。请检查网络或返回轻音使用其他登录方式。");
            return;
        }
        if(login.session().isEmpty()) notice->setText(instructions);
        if(!openPanel || page->url().host()!=login.entry().host() || page->url().path()!=login.entry().path()) return;
        openPanel=false;
        const auto panel=login.panelScript(method);
        if(!panel.isEmpty()) page->runJavaScript(panel,QWebEngineScript::ApplicationWorld);
    });
    QObject::connect(page,&QWebEnginePage::newWindowRequested,&window,[&](QWebEngineNewWindowRequest &r){
        if(!r.isUserInitiated() || (!r.requestedUrl().isEmpty() && r.requestedUrl()!=QUrl("about:blank")
                                   && !login.permits(r.requestedUrl()))) return;
        auto *child=new QWebEngineView(&window);
        child->setWindowFlag(Qt::Window);
        child->setAttribute(Qt::WA_DeleteOnClose);
        child->resize(QSize(760,620).boundedTo(window.size()));
        child->setContextMenuPolicy(Qt::NoContextMenu);
        auto *authPage=new SignInPage(&profile,child);
        policy(authPage);
        child->setPage(authPage);
        QObject::connect(authPage,&QWebEnginePage::urlChanged,child,[child](const QUrl &url){
            child->setWindowTitle("轻音 · 登录网站  "+url.host());
        });
        QObject::connect(authPage,&QWebEnginePage::windowCloseRequested,child,&QWidget::close);
        r.openIn(authPage);
        child->show();
    });
    auto update=[&](const QNetworkCookie &cookie,bool removed) {
        if(!login.update(cookie.domain(),QString::fromLatin1(cookie.name()),QString::fromLatin1(cookie.value()),removed)) return;
        const bool available=!login.session().isEmpty();
        confirm->setEnabled(available);
        if(available) notice->setText("已收到本站的登录信息。确认账号无误后，点右上角授权，或取消并丢弃。");
        else notice->setText("等待平台登录完成。若授权按钮一直不可用，请尝试其他登录方式。");
    };
    if(!login.siteOnly()) {
        auto *cookies=profile.cookieStore();
        QObject::connect(cookies,&QWebEngineCookieStore::cookieAdded,&window,[&](const auto &c){update(c,false);});
        QObject::connect(cookies,&QWebEngineCookieStore::cookieRemoved,&window,[&](const auto &c){update(c,true);});
    }
    QObject::connect(cancel,&QPushButton::clicked,&app,&QApplication::quit);
    QObject::connect(refresh,&QPushButton::clicked,&window,[&]{openPanel=true;view->load(login.entry());});
    QObject::connect(confirm,&QPushButton::clicked,&window,[&]{
        if(login.session().isEmpty()) return;
        submitted=true;
        app.quit();
    });
    if(!login.siteOnly()) QTimer::singleShot(300000,&window,[&]{expired=true;app.quit();});
    view->load(login.entry());
    window.show();
    app.exec();
    if(login.siteOnly()) return 0;
    const auto result=submitted?QJsonObject{{"ok",true},{"session",login.session()}}:
        QJsonObject{{"ok",false},{"code",expired?"web-expired":"cancelled"}};
    const auto json=QJsonDocument(result).toJson(QJsonDocument::Compact)+'\n';
    std::fwrite(json.constData(),1,size_t(json.size()),stdout);
    std::fflush(stdout);
    return 0;
}
