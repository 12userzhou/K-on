#pragma once
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QUrl>

// Accept only first-party authentication fields from a new, in-memory sign-in.
class WebSession {
    QString id, domain, start;
    QSet<QString> keys;
    QMap<QString,QString> jar;
public:
    explicit WebSession(QString provider):id(provider) {
        if(id=="bili") {
            domain="bilibili.com"; start="https://passport.bilibili.com/login";
            keys={"SESSDATA","DedeUserID","DedeUserID__ckMd5","bili_jct","sid"};
        } else if(id=="wy") {
            domain="music.163.com";start="https://music.163.com/";
            keys={"MUSIC_U","__csrf"};
        } else if(id=="tx") {
            domain="y.qq.com"; start="https://y.qq.com/";
            keys={"uin","qqmusic_uin","qqmusic_key","qm_keyst","wxuin","wxunionid","login_type","tmeLoginType","musicid"};
        } else if(id=="mg") {
            domain="migu.cn";start="https://music.migu.cn/v5/";
            keys={"pacmtoken","pacmToken"};
        } else if(id=="kg-site" || id=="kugou-site") {
            domain="kugou.com";start="https://www.kugou.com/";
        } else if(id=="kw-site") {
            domain="kuwo.cn";start="https://www.kuwo.cn/";
        } else if(id=="mg-site") {
            domain="migu.cn";start="https://music.migu.cn/v5/";
        }
    }
    bool siteOnly() const {return id=="kw-site" || id=="mg-site" || id=="kg-site" || id=="kugou-site";}
    QUrl entry() const {return QUrl(start);}
    bool acceptsMethod(const QString &method) const {
        if(start.isEmpty()) return false;
        if(method=="web") return true;
        if(id=="wy") return method=="web-sms";
        return id=="bili" && (method=="web-sms" || method=="web-qq" || method=="web-wx");
    }
    // Use the site's own controls, only to open a login panel. Do not fill
    // inputs, click agreements, request verification codes or submit forms.
    QString panelScript(const QString &method) const {
        if(!acceptsMethod(method)) return {};
        QString selector,caption;
        if(id=="bili") {
            if(method=="web") return {};
            selector=method=="web-sms"?".tabs_wp > div":".sns__item .sns__name";
            caption=method=="web-sms"?"短信登录":method=="web-qq"?"QQ登录":"微信登录";
        } else if(id=="tx") selector="a.top_login__link";
        else if(id=="wy") selector=".m-tophead a.link";
        else if(id=="mg" || id=="mg-site") selector=".right-login .login";
        else if(id=="kg-site" || id=="kugou-site") selector="div._login";
        else if(id=="kw-site") selector=".reg_text > span";
        if(selector.isEmpty()) return {};
        if(caption.isEmpty()) caption="登录";
        // All substitutions are constants from this file. On a layout change,
        // leave the normal website available for manual navigation.
        return QString(R"JS(
          (() => {
            if (location.origin !== 'https://%1' || location.pathname !== '%2') return;
            const find=(selector, label)=>Array.from(document.querySelectorAll(selector))
                .find(el=>el.offsetWidth && el.textContent.trim()===label);
            let attempts=0, opened=false;
            const show=()=>{
              if (++attempts>24) return;
              if (!opened) {
                const action=find('%3','%4');
                if (!action) return setTimeout(show,200);
                opened=true;
                action.click();
              }
              if (location.host==='music.163.com') {
                const other=find('a','选择其他登录模式');
                if (!other) return setTimeout(show,200);
                other.click();
                if ('%5'==='web-sms') {
                  let tries=0;
                  const phone=()=>{
                    const tab=find('a,button[type=button]','手机号登录');
                    if (tab && !tab.closest('form')) tab.click();
                    else if (++tries<16) setTimeout(phone,200);
                  };
                  phone();
                }
              }
            };
            show();
          })();
        )JS").arg(entry().host(),entry().path(),selector,caption,method);
    }
    bool permits(const QUrl &url) const {
        if(!url.isValid() || url.scheme()!="https" || !url.userInfo().isEmpty() || url.port(443)!=443 || domain.isEmpty()) return false;
        const auto h=url.host();
        if(h==domain || h.endsWith("."+domain)) return true;
        // Only destinations used for the providers' interactive sign-in.
        static const QStringList trusted={"open.weixin.qq.com","graph.qq.com","openmobile.qq.com",
            "xui.ptlogin2.qq.com","ssl.ptlogin2.qq.com","ui.ptlogin2.qq.com","passport.weibo.com",
            "api.weibo.com","passport.weibo.cn","ptlogin2.qq.com","connect.qq.com","open.work.weixin.qq.com"};
        return trusted.contains(h);
    }
    bool update(QString origin,QString key,QString value,bool remove=false) {
        if(origin.startsWith('.')) origin.remove(0,1);
        if(!keys.contains(key) || !(origin==domain || origin.endsWith("."+domain))) return false;
        if(remove) {
            if(value.isEmpty() || jar.value(key)==value) jar.remove(key);
            return true;
        }
        if(value.size()>8192 || value.contains(';')) return false;
        for(const auto ch:value) if(ch.unicode()<33 || ch.unicode()>126) return false;
        if(value.isEmpty() || value=="deleted") jar.remove(key);
        else jar[key]=value;
        return true;
    }
    QJsonObject session() const {
        if(id=="bili" && (!jar.contains("SESSDATA") || !jar.contains("DedeUserID"))) return {};
        if(id=="wy" && !jar.contains("MUSIC_U")) return {};
        if(id=="tx" && !jar.contains("qm_keyst") && !jar.contains("qqmusic_key")) return {};
        if(id=="mg") {
            auto token=jar.value("pacmtoken",jar.value("pacmToken"));
            if(token.isEmpty()) return {};
            return {{"pacmtoken",token}};
        }
        if(siteOnly()) return {};
        if(jar.isEmpty()) return {};
        QStringList fields;
        for(auto it=jar.cbegin();it!=jar.cend();++it) fields<<it.key()+"="+it.value();
        QJsonObject data{{"cookie",fields.join("; ")}};
        if(id=="bili") data["uid"]=jar.value("DedeUserID");
        if(id=="tx") {
            for(const auto &k:{"qqmusic_uin","uin","musicid","wxuin"})
                if(jar.contains(k)) {data["uin"]=jar.value(k);break;}
            if(!data.contains("uin")) return {};
        }
        return data;
    }
};
