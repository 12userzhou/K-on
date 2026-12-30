#include "window.hpp"
#include "appconfirmation.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QRegularExpressionValidator>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
struct Method {
    QString id,label,scanner;
    bool web() const {return id.startsWith("web");}
};

QList<Method> methodsFor(const QString &p) {
    if(p=="mg") return {{"web","手机号登录",{}}};
    const QString scanner=p=="bili"?"哔哩哔哩":p=="kg"?"酷狗音乐概念版":p=="kugou"?"酷狗音乐或概念版":nameOf(p);
    QList<Method> methods{{"qr","扫码登录",scanner}};
    if(p=="tx") methods={{"qq","QQ 扫码","手机 QQ"},{"wx","微信","微信"},
                         {"mobile","QQ 音乐","QQ 音乐 App"}};
    if(p=="kugou" || p=="wy") methods.append(Method{"sms","手机号登录",{}});
    if(p=="kg" || p=="kugou") methods.append(Method{"qq","QQ 登录","手机 QQ"});
    if(p=="kg") methods.append(Method{"kg-wechat","微信账号 · 概念版扫码","酷狗音乐概念版"});
    if(webLoginAvailable(p)) {
        if(p=="bili") methods.append({{"web-sms","手机号登录",{}},{"web-qq","QQ 登录",{}},{"web-wx","微信登录",{}}});
        else if(p=="tx") methods.append(Method{"web","QQ 账号",{}});
        else if(p=="wy") methods.append({{"web","QQ / 微信",{}},{"web-sms","官网短信",{}}});
    }
#ifdef QINGYIN_EMBEDDED
    methods.removeIf([](const Method &m){return m.id=="mobile";});
#ifdef Q_OS_ANDROID
    for(auto &m:methods) {
        if(m.id=="qr") m.label=p=="kg"?"概念版确认或扫码":"App 确认或扫码";
        if(m.id=="qq") m.label="QQ 扫码";
        if(m.id=="wx") m.label="微信扫码";
        if(p=="tx" && m.id=="web") m.label="官网 · QQ / 微信";
        if(p=="bili" && m.web()) m.label="官网 · "+m.label;
    }
#endif
#endif
    return methods;
}

QLabel *message(QString text={},QString style="fine") {
    auto *label=new QLabel(text);
    label->setObjectName(style);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignCenter);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QPushButton *action(QString text,QString id={}) {
    auto *b=new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    b->setObjectName(id);
    b->setAutoDefault(false);
    return b;
}

QLineEdit *digits(const QString &hint,QString expression,int length) {
    auto *input=new QLineEdit;
    input->setPlaceholderText(hint);
    input->setAccessibleName(hint);
    input->setMaxLength(length);
    input->setValidator(new QRegularExpressionValidator(QRegularExpression(expression),input));
    input->setInputMethodHints(Qt::ImhDigitsOnly|Qt::ImhSensitiveData|Qt::ImhNoPredictiveText);
    input->setClearButtonEnabled(true);
    return input;
}
}

void Window::login(QString p,std::function<void()> after) {
    if(p=="lx") {sourceDialog();return;}
    if(!supportsLogin(p)) {
        showNotice("请用右上角的官网入口登录"+nameOf(p)+"，或在「更多」中启用已授权的 LX 音源。");
        return;
    }
    if(loginDialog) {loginDialog->raise();return;}
    if(keyringBusy.contains(p)) {showNotice("系统密钥环正在处理登录，请稍候。");return;}

    const auto methods=methodsFor(p);
    auto *dialog=new QDialog(this);
    loginDialog=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(nameOf(p)+" · 登录");
#ifdef QINGYIN_EMBEDDED
    // Keep normal touch login on the existing surface. A transfer wizard or
    // a TV still needs a separate modal focus scope.
    const bool inlineLogin=!television && !QApplication::activeModalWidget();
    if(inlineLogin) {
        dialog->setWindowFlags(Qt::Widget);
        dialog->setAutoFillBackground(true);
        dialog->setObjectName("inlineLogin");
    } else dialog->setWindowModality(Qt::WindowModal);
#else
    dialog->setWindowModality(Qt::WindowModal);
#endif
    auto *lay=dialogBody(dialog,{424,533});
    lay->setSpacing(10);
#ifndef QINGYIN_EMBEDDED
    dialog->setFixedWidth(methods.size()>3?454:398);
    lay->setContentsMargins(24,22,24,18);
#endif
    lay->addWidget(message(p=="kg"?"酷狗音乐概念版":nameOf(p),"hero"));

    auto *tabs=new QFrame;
    tabs->setObjectName("tabs");
    auto *tabLayout=new QHBoxLayout(tabs);
    tabLayout->setContentsMargins(3,3,3,3);
    tabLayout->setSpacing(3);
    auto *group=new QButtonGroup(dialog);
    const bool kugou=p=="kg" || p=="kugou";
    QString defaultMethod=p=="kugou"?"sms":"qr";
#ifdef QINGYIN_EMBEDDED
    if(p=="wy") defaultMethod="sms";
    if(webLoginAvailable(p) && (p=="bili" || p=="tx")) defaultMethod=p=="bili"?"web-sms":"web";
    if(television) defaultMethod=methods.first().id;
#endif
    const auto saved=settings.value(p+"/method",defaultMethod).toString();
    int initial=0;
    for(int i=0;i<methods.size();++i) {
        auto *b=action(methods[i].label,"tab");
        b->setCheckable(true);
        b->setProperty("method",methods[i].id);
        tabLayout->addWidget(b,1);
        group->addButton(b,i);
        if(methods[i].id==saved || (p=="bili" && saved=="web" && methods[i].id=="web-sms")) initial=i;
    }
#ifdef QINGYIN_EMBEDDED
    tabs->setParent(dialog);
    tabs->hide();
    auto *picker=choiceBox();
    picker->setAccessibleName("登录方式");
    for(const auto &method:methods) picker->addItem(method.label,method.id);
    picker->setCurrentIndex(initial);
    picker->setVisible(methods.size()>1);
    lay->addWidget(picker);
    connect(picker,&QComboBox::currentIndexChanged,dialog,[group](int n){if(auto *b=group->button(n)) b->setChecked(true);});
#else
    tabs->setVisible(methods.size()>1);
    lay->addWidget(tabs);
#endif

    auto *pages=new QStackedWidget;
    auto *qrPage=new QWidget;
    auto *qrLayout=new QVBoxLayout(qrPage);
    qrLayout->setContentsMargins(0,2,0,0);
    auto *pic=message();
    pic->setFixedSize(236,236);
    pic->setStyleSheet("background:#ffffff;color:#31534c;border-radius:10px;");
    auto *openApp=action("打开"+nameOf(p)+"确认","primary");
    auto *showCode=action("改用扫码","soft");
    auto *instructions=message();
    for(auto *b:{openApp,showCode}) b->hide();
    instructions->hide();
    qrLayout->addStretch();
    qrLayout->addWidget(instructions);
    qrLayout->addWidget(openApp,0,Qt::AlignHCenter);
    qrLayout->addWidget(pic,0,Qt::AlignHCenter);
    qrLayout->addWidget(showCode,0,Qt::AlignHCenter);
    qrLayout->addStretch();
    pages->addWidget(qrPage);

    auto *smsPage=new QWidget;
    auto *smsLayout=new QVBoxLayout(smsPage);
    smsLayout->setContentsMargins(5,0,5,0);
    smsLayout->setSpacing(12);
    auto *phone=digits("中国大陆手机号","1[3-9][0-9]{9}",11);
    auto *code=digits("短信验证码","[0-9]{4,8}",8);
    code->setEchoMode(QLineEdit::Password);
    auto *accountsBox=choiceBox();
    accountsBox->setAccessibleName("选择酷狗账号");
    accountsBox->setPlaceholderText("请选择要登录的酷狗账号");
    accountsBox->hide();
    auto *manualId=digits("请输入要登录的酷狗 ID","[1-9][0-9]{0,18}",19);
    manualId->hide();
    const auto clearChoice=[accountsBox,manualId]{
        accountsBox->hide();
        accountsBox->clear();
        manualId->hide();
        manualId->clear();
    };
    auto *send=action("获取验证码","soft");
    send->setMinimumWidth(112);
    auto *submit=action("登录","primary");
    smsLayout->addStretch();
    auto *number=new QHBoxLayout;
    number->addWidget(message("+86"));
    number->addWidget(phone,1);
    smsLayout->addLayout(number);
    auto *verify=new QHBoxLayout;
    verify->addWidget(code,1);
    verify->addWidget(send);
    smsLayout->addLayout(verify);
    smsLayout->addWidget(accountsBox);
    smsLayout->addWidget(manualId);
    smsLayout->addWidget(submit);
    smsLayout->addWidget(message("手机号和验证码仅用于本次"+nameOf(p)+"登录，轻音不会保存。","muted"));
    smsLayout->addStretch();
    pages->addWidget(smsPage);
    auto *webPage=new QWidget;
    auto *webLayout=new QVBoxLayout(webPage);
    auto *launch=action("打开平台登录窗口","primary");
    webLayout->addStretch();
    auto *webTitle=message({},"heading");
    auto *webSteps=message();
    webLayout->addWidget(webTitle);
    webLayout->addSpacing(12);
    webLayout->addWidget(webSteps);
    webLayout->addSpacing(12);
    webLayout->addWidget(launch,0,Qt::AlignCenter);
    webLayout->addStretch();
    pages->addWidget(webPage);
    lay->addWidget(pages);

    auto *state=message();
    state->setMinimumHeight(36);
    lay->addWidget(state);
    auto *hint=message(p=="bd"?"波点播放需中国大陆网络。请在手机上核对账号。":
                             "请核对手机上的账号和设备提示，再确认登录。","muted");
    lay->addWidget(hint);
#ifdef QINGYIN_KEYRING
    lay->addWidget(message("登录状态保存在此设备，退出账号时清除。","muted"));
#else
    lay->addWidget(message("此构建未启用系统安全存储，退出后需重新登录。","muted"));
#endif
    auto *actions=new QHBoxLayout;
    auto *official=action(p=="mg"?"使用官网窗口":"浏览器打开官网 ↗");
    official->setToolTip(p=="mg"?"在独立窗口使用咪咕，账号仅在官网生效":"在系统浏览器使用平台提供的其他登录方式，网页登录仅在官网生效");
    if(kugou && webLoginAvailable(p)) {
        official->setText("酷狗官网");
        official->setToolTip("在酷狗官网使用其他登录方式，账号仅在官网生效");
    }
    auto *retry=action("刷新二维码","soft");
    auto *cancel=action("取消");
#ifdef QINGYIN_EMBEDDED
    official->setText("官网 ↗");
    retry->setText("刷新");
    retry->setMinimumHeight(36);
    cancel->setMinimumHeight(36);
    hint->setText(p=="bd"?"波点账号需要波点 App 确认。播放需中国大陆网络。":"请核对账号及设备提示后再授权。");
#endif
#ifdef Q_OS_ANDROID
    if(!television && !AppConfirmation::clientPackage(p).isEmpty()) {
        auto *client=action(p=="kg"?"打开概念版":"打开 App","soft");
        client->setAccessibleName("打开本机"+nameOf(p));
        connect(client,&QPushButton::clicked,dialog,[=]{
            if(AppConfirmation::launchClient(p))
                state->setText("在官方 App 内完成登录或验证后，请返回轻音继续授权。");
            else state->setText("无法启动"+nameOf(p)+"，请检查是否安装，或换用其他登录方式。");
        });
        actions->addWidget(client);
    }
#endif
    actions->addWidget(official);
    actions->addStretch();
    actions->addWidget(retry);
#ifdef QINGYIN_PHONE
    pinDismiss(dialog,cancel);
#else
    actions->addWidget(cancel);
#endif
    lay->addLayout(actions);
    connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
    auto confirmation=std::make_shared<AppConfirmation>();
    auto resetApp=[confirmation,openApp,showCode,pic,instructions]{
        *confirmation={};
        openApp->hide();showCode->hide();instructions->hide();
        pic->clear();pic->show();
    };
    connect(showCode,&QPushButton::clicked,dialog,[=]{
        pic->setVisible(pic->isHidden());
        openApp->setVisible(pic->isHidden());
        instructions->setVisible(pic->isHidden());
        showCode->setText(pic->isHidden()?"改用扫码":"改用本机 App");
        state->setText(pic->isHidden()?"在本机确认后返回轻音。":"请用另一台设备上的"+nameOf(p)+"扫码。");
    });
    connect(openApp,&QPushButton::clicked,dialog,[=]{
        if(confirmation->open()) {
            state->setText("请在"+nameOf(p)+"确认后返回。未出现确认页可改用扫码。");
        } else {
            showCode->click();
            if(AppConfirmation::launchClient(p))
                state->setText("仅打开了"+nameOf(p)+"，未能直达确认页。请用另一台设备扫码或换一种方式。");
            else state->setText("本机无法打开"+nameOf(p)+"，请用另一台设备扫码。");
        }
    });
    connect(official,&QPushButton::clicked,dialog,[this,p,dialog]{
        dialog->reject();
        if(p=="mg" || ((p=="kg" || p=="kugou") && webLoginAvailable(p))) {openSite(p);return;}
        if(QDesktopServices::openUrl(QUrl(siteOf(p))))
            showNotice("网页登录仅在官网生效。轻音不会读取浏览器的账号。");
        else showNotice("无法打开系统浏览器。");
    });
    connect(dialog,&QDialog::finished,this,[this,phone,code,clearChoice,pages]{
        bridge.abort(loginJob);
        loginDialog=nullptr;
        pages->setCurrentIndex(0);
        clearChoice();
        phone->clear();
        code->clear();
    });

    const auto updateSms=[this,p,pages,send,submit,phone,code,accountsBox,manualId]{
        if(pages->currentIndex()!=1) return;
        const auto seconds=(smsCooldown.value(p).remainingTime()+999)/1000;
        send->setText(seconds>0?QString("%1 秒后重发").arg(seconds):"获取验证码");
        send->setEnabled(!loginJob && seconds<=0 && phone->hasAcceptableInput());
        const bool selected=(accountsBox->isHidden() || accountsBox->currentIndex()>=0) &&
                            (manualId->isHidden() || manualId->hasAcceptableInput());
        submit->setEnabled(!loginJob && selected && phone->hasAcceptableInput() && code->hasAcceptableInput());
        accountsBox->setEnabled(!loginJob);
        manualId->setEnabled(!loginJob);
        phone->setEnabled(!loginJob);
        code->setEnabled(!loginJob);
    };
    auto *tick=new QTimer(dialog);
    tick->setInterval(1000);
    connect(tick,&QTimer::timeout,dialog,updateSms);
    connect(phone,&QLineEdit::textChanged,dialog,[code,clearChoice,updateSms]{clearChoice();code->clear();updateSms();});
    connect(accountsBox,&QComboBox::currentIndexChanged,dialog,updateSms);
    connect(manualId,&QLineEdit::textChanged,dialog,updateSms);
    connect(manualId,&QLineEdit::returnPressed,submit,&QPushButton::click);
    connect(code,&QLineEdit::textChanged,dialog,updateSms);

    const auto accept=[this,p,dialog,after](const Obj &auth,const QString &method){
        auto finish=[this,p,dialog,after,method,auth]{
            if(loginDialog!=dialog) return;
            settings.setValue(p+"/method",method);
            expiredAccounts.remove(p);
            accounts.insert(p,auth);
#ifdef QINGYIN_KEYRING
            saveAuth(p,auth);
#endif
            dialog->accept();
            updateAccount();
            if(source==p && page.op=="library") query();
            if(after) after();
        };
#if defined(Q_OS_ANDROID) || defined(Q_OS_HARMONY)
        // Do not tear down the login surface or start another page while the
        // external app owns the foreground. Rejecting the sheet cancels this.
        if(QGuiApplication::applicationState()!=Qt::ApplicationActive) {
            dialog->setEnabled(false);
            connect(qApp,&QGuiApplication::applicationStateChanged,dialog,[dialog,finish](Qt::ApplicationState state){
                if(state==Qt::ApplicationActive) QTimer::singleShot(0,dialog,finish);
            });
            return;
        }
#endif
        finish();
    };
    connect(launch,&QPushButton::clicked,dialog,[this,p,dialog,state,launch,accept,group,methods]{
        const auto method=methods.at(group->checkedId());
        if(loginJob || !method.web() || !webLoginAvailable(p)) return;
        launch->setEnabled(false);
        state->setText("等待官网授权，关闭登录窗口可取消。");
        loginJob=bridge.request({{"op","web-login"},{"provider",p},{"loginMethod",method.id}},
            [this,p,dialog,state,launch,accept,method](const Obj &r){
            if(loginDialog!=dialog) return;
            loginJob=nullptr;
            if(!r["ok"].toBool() || r["session"].toObject().isEmpty()) {
                state->setText(Bridge::errorText(r,p));
                launch->setEnabled(true);
                return;
            }
            auto params=args(p,"web-auth");
            params["session"]=r["session"];
            state->setText("正在确认平台登录状态…");
            loginJob=bridge.request(params,[this,p,dialog,state,launch,accept,method](const Obj &response){
                if(loginDialog!=dialog) return;
                loginJob=nullptr;
                launch->setEnabled(true);
                auto auth=response["auth"].toObject();
                if(!response["ok"].toBool() || auth["session"].toObject().isEmpty()) {
                    state->setText("未能同步登录。"+Bridge::errorText(response,p));
                    return;
                }
                accept(auth,method.id);
            });
        });
    });
    auto request=[this,p,dialog,pic,state,phone,code,submit,send,retry,group,
                  methods,updateSms,accept,accountsBox,manualId,clearChoice,confirmation,
                  resetApp,openApp,showCode,instructions](bool sending){
        const auto method=methods.at(group->checkedId());
        const bool sms=method.id=="sms";
        if(method.web() || (sending && !sms) || (sms && (loginJob || !(sending?send:submit)->isEnabled()))) return;
        bridge.abort(loginJob);
        resetApp();
        auto params=args(p,sending?"sms-send":"login");
        // A WeChat-linked account still needs approval in the official Concept app.
        params["loginMethod"]=method.id=="kg-wechat"?QString("qr"):method.id;
        if(sms) {
            params["phone"]=phone->text();
            if(sending) {
                // A cancelled request can already have reached the SMS service.
                smsCooldown.insert(p,QDeadlineTimer(60000));
                code->clear();
                clearChoice();
            } else {
                params["smsCode"]=code->text();
                if(!accountsBox->isHidden()) params["accountId"]=accountsBox->currentData().toString();
                if(!manualId->isHidden()) params["accountId"]=manualId->text();
            }
            state->setText(sending?"正在请求验证码…":"正在登录…");
        } else {
            pic->setText("正在获取二维码…");
            state->setText(method.id=="kg-wechat"?"先在酷狗音乐概念版用微信登录，再用概念版扫码确认。请勿用微信直接扫此码。":
                           "使用"+method.scanner+"扫码并确认");
            retry->setEnabled(false);
        }
        loginJob=bridge.request(params,[this,p,pic,state,retry,dialog,accept,
                code,sending,sms,method,updateSms,accountsBox,manualId,clearChoice,
                confirmation,resetApp,openApp,showCode,instructions](const Obj &r){
            if(loginDialog!=dialog) return;
            if(r["event"]=="qr") {
                QPixmap qr;
                const auto image=r["image"].toString();
                const auto bytes=QByteArray::fromBase64(image.section(',',1).toLatin1());
                const char *format=image.startsWith("data:image/jpeg;")?"JPEG":
                    image.startsWith("data:image/gif;")?"GIF":"PNG";
                if(!qr.loadFromData(bytes,format)) {
                    bridge.abort(loginJob);pic->setText("二维码无效");
                } else pic->setPixmap(qr.scaled(220,220,Qt::KeepAspectRatio,Qt::FastTransformation));
#ifdef Q_OS_ANDROID
                if(loginJob && !television && method.id!="kg-wechat") *confirmation=AppConfirmation::parse(p,r["confirmation"].toString());
                if(!confirmation->package.isEmpty()) {
                    pic->hide();openApp->show();showCode->show();
                    showCode->setText(p=="bd"?"本机不装波点，用另一台设备扫码":"改用扫码");
                    instructions->setText(p=="bd"?"可先在波点 App 选择手机号、微信或 QQ 等可用方式登录，再回来确认。":
                        "在已登录的"+nameOf(p)+"里核对并确认本次请求。");
                    instructions->show();
                    state->setText("确认后请返回轻音。未出现确认页可改用扫码。");
                }
#endif
                retry->setEnabled(true);
                return;
            }
            if(r["event"]=="scanned") {state->setText("请在手机上确认登录。");return;}
            loginJob=nullptr;
            resetApp();
            if(sms && (r["code"]=="rate-limited" || r["code"]=="sms-limit"))
                smsCooldown.insert(p,QDeadlineTimer(60000));
            if(sending) {
                if(r["ok"].toBool() && r["sent"].toBool()) {
                    smsCooldown.insert(p,QDeadlineTimer(60000));
                    state->setText("验证码已发送，请查看手机短信。");
                } else {
                    if(r["code"]=="phone-invalid" || r["code"]=="verify" || r["code"]=="sms-failed")
                        smsCooldown.remove(p);
                    state->setText(Bridge::errorText(r,p));
                }
                updateSms();
                code->setFocus();
                return;
            }
            const auto auth=r["auth"].toObject();
            if(!r["ok"].toBool() || auth["session"].toObject().isEmpty()) {
                if(sms && r["code"]=="multi-account" && p=="kugou") {
                    clearChoice();
                    for(const auto &entry:r["choices"].toArray()) {
                        const auto id=entry.toString();
                        if(!id.isEmpty()) accountsBox->addItem("酷狗 ID  "+id,id);
                    }
                    accountsBox->setCurrentIndex(-1);
                    const bool choices=accountsBox->count()>0;
                    accountsBox->setVisible(choices);
                    manualId->setVisible(!choices);
                    updateSms();
                    if(choices) accountsBox->setFocus(); else manualId->setFocus();
                    state->setText(Bridge::errorText(r,p));
                    return;
                }
                if(sms) {code->clear();updateSms();code->setFocus();}
                else {pic->setText("暂未登录");retry->setEnabled(true);}
                state->setText(Bridge::errorText(r,p));
                return;
            }
            accept(auth,method.id);
        });
        updateSms();
    };
    auto chooseMethod=[this,p,methods,pages,hint,retry,state,phone,code,tick,request,updateSms,launch,official,
                       clearChoice,webTitle,webSteps,resetApp](int index){
        bridge.abort(loginJob);
        resetApp();
        const auto method=methods.at(index);
        const bool sms=method.id=="sms";
        const bool web=method.web();
        pages->setCurrentIndex(web?2:sms?1:0);
        hint->setVisible(!sms && !web);
        retry->setVisible(!sms && !web);
#ifdef QINGYIN_EMBEDDED
        // Bodian's public website is a download page and cannot log the user in.
        official->setVisible(p!="bd" && (!web || p=="mg"));
#ifdef Q_OS_ANDROID
        // On narrow screens the website remains available in the main menu.
        if(!television && !sms && !web && width()<400) official->hide();
#endif
#else
        official->setVisible(!web || p=="mg");
#endif
        launch->setEnabled(true);
        clearChoice();
        code->clear();
        if(web) {
            tick->stop();
            phone->clear();
            webTitle->setText(nameOf(p)+" · "+method.label);
            QString steps;
            if(p=="bili") {
                steps=method.id=="web-qq"?"在 QQ 官网选择账号登录并授权哔哩哔哩。":
                      method.id=="web-wx"?"在微信授权页确认登录哔哩哔哩。":
                      "在哔哩哔哩官网选择短信登录。未注册的手机号可能自动注册。";
            } else if(p=="wy") steps=method.id=="web-sms"?
                "在网易云官网选择手机号和验证码登录。请自行阅读协议并完成验证。":
                "请阅读网易云的登录协议，自行选择 QQ、微信或其他方式。";
            else if(p=="tx") steps="在 QQ 音乐登录框点「账密登录」，也可以切换到微信。";
            else steps="在咪咕官网登录框选择短信、密码或 SIM 登录。";
#ifdef Q_OS_ANDROID
            if(p=="tx") steps="无需安装 QQ 音乐。在官网选择 QQ 或微信登录。";
            webSteps->setText(steps+"官网提供跳转时，可在本机确认。完成后点「授权轻音」。");
#else
            webSteps->setText(steps+"完成后，点窗口右上角「授权轻音使用本次登录」。");
#endif
            launch->setText("打开"+(p=="bili"?method.label:QString("官网登录"))+"窗口");
            state->setText("登录窗口将在 5 分钟后关闭。授权后轻音会验证账号。");
            launch->setFocus();
        } else if(sms) {
            state->setText("请输入已绑定账号的手机号。");
            updateSms();
            tick->start();
            phone->setFocus();
        } else {
            tick->stop();
            phone->clear();
            request(false);
        }
    };
    connect(group,&QButtonGroup::idToggled,dialog,[chooseMethod](int id,bool checked){
        if(checked) chooseMethod(id);
    });
    connect(retry,&QPushButton::clicked,dialog,[request]{request(false);});
    connect(send,&QPushButton::clicked,dialog,[request]{request(true);});
    connect(submit,&QPushButton::clicked,dialog,[request]{request(false);});
    connect(phone,&QLineEdit::returnPressed,code,[code]{code->setFocus();});
    connect(code,&QLineEdit::returnPressed,submit,&QPushButton::click);
    group->button(initial)->setChecked(true);
#ifdef QINGYIN_EMBEDDED
    if(inlineLogin) {
        this->pages->setEnabled(false);
        dialog->setGeometry(rect());
        dialog->raise();
        connect(dialog,&QDialog::finished,this,[this]{
            this->pages->setEnabled(true);
            loginButton->setFocus();
        });
    }
#endif
    dialog->show();
}
