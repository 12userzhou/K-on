#include "bridge.hpp"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QThread>
#include <memory>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincrypt.h>
#include <QDir>
#include <QSaveFile>
#include <QStandardPaths>
#else
#include <asset/asset_api.h>
#endif

namespace {
#ifdef Q_OS_WIN
// DPAPI protects the entire session with the current Windows user profile.
bool accessRecord(QString action,QByteArray alias,QByteArray &data) {
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(root.isEmpty()) return false;
    QFile file(QDir(root).filePath(QString::fromLatin1(alias)));
    if(action=="clear") return !file.exists() || file.remove();
    const bool store=action=="store";
    if(!store) {
        if(!file.open(QIODevice::ReadOnly) || file.size()>256*1024) return false;
        data=file.readAll();
    }
    DATA_BLOB input{DWORD(data.size()),reinterpret_cast<BYTE *>(data.data())};
    DATA_BLOB entropy{DWORD(alias.size()),reinterpret_cast<BYTE *>(alias.data())};
    DATA_BLOB output{};
    if(store) {
        if(!QDir().mkpath(root) || !CryptProtectData(&input,L"K-on",&entropy,nullptr,nullptr,
                                                    CRYPTPROTECT_UI_FORBIDDEN,&output)) return false;
    } else if(!CryptUnprotectData(&input,nullptr,&entropy,nullptr,nullptr,
                                  CRYPTPROTECT_UI_FORBIDDEN,&output)) return false;
    data=QByteArray(reinterpret_cast<char *>(output.pbData),output.cbData);
    SecureZeroMemory(output.pbData,output.cbData);
    LocalFree(output.pbData);
    if(!store) return true;
    QSaveFile out(file.fileName());
    return out.open(QIODevice::WriteOnly) && out.write(data)==data.size() && out.commit();
}
#else
bool accessRecord(QString action,QByteArray alias,QByteArray &data) {
    Asset_Attr attrs[5]{};
    attrs[0].tag=ASSET_TAG_ALIAS;
    attrs[0].value.blob={uint32_t(alias.size()),reinterpret_cast<uint8_t *>(alias.data())};
    if(action=="clear") {
        const auto code=OH_Asset_Remove(attrs,1);
        return code==ASSET_SUCCESS || code==ASSET_NOT_FOUND;
    }
    if(action=="store") {
        attrs[1].tag=ASSET_TAG_SECRET;
        attrs[1].value.blob={uint32_t(data.size()),reinterpret_cast<uint8_t *>(data.data())};
        attrs[2].tag=ASSET_TAG_CONFLICT_RESOLUTION;
        attrs[2].value.u32=ASSET_CONFLICT_OVERWRITE;
        attrs[3].tag=ASSET_TAG_SYNC_TYPE;
        attrs[3].value.u32=ASSET_SYNC_TYPE_NEVER;
        attrs[4].tag=ASSET_TAG_ACCESSIBILITY;
        attrs[4].value.u32=ASSET_ACCESSIBILITY_DEVICE_FIRST_UNLOCKED;
        return OH_Asset_Add(attrs,5)==ASSET_SUCCESS;
    }
    attrs[1].tag=ASSET_TAG_RETURN_TYPE;
    attrs[1].value.u32=ASSET_RETURN_ALL;
    Asset_ResultSet records{};
    if(OH_Asset_Query(attrs,2,&records)!=ASSET_SUCCESS) return false;
    auto *item=records.count==1 ? OH_Asset_ParseAttr(records.results,ASSET_TAG_SECRET) : nullptr;
    if(item && item->value.blob.size<=128*1024)
        data=QByteArray(reinterpret_cast<char *>(item->value.blob.data),item->value.blob.size);
    OH_Asset_FreeResultSet(&records);
    return !data.isEmpty();
}
#endif
}

void Bridge::keyring(QString action,QString provider,const Obj &auth,Reply reply) {
    auto result=std::make_shared<Obj>();
    auto *job=QThread::create([action,provider,auth,result]{
        if(!QStringList{"bd","bili","kg","kugou","mg","tx","wy","spotify"}.contains(provider)) return;
        const auto alias="org.qingyin.player.login.v1."+provider.toLatin1();
        QByteArray data;
        if(action=="store") {
            if(auth["session"].toObject().isEmpty()) return;
            data=QJsonDocument(Obj{{"name",auth["name"]},{"session",auth["session"]}}).toJson(QJsonDocument::Compact);
            if(data.size()>128*1024) return;
        } else if(action!="lookup" && action!="clear") return;
        if(!accessRecord(action,alias,data)) return;
        if(action=="lookup") {
            const auto saved=QJsonDocument::fromJson(data).object();
            data.fill(0);
            if(saved["session"].toObject().isEmpty()) return;
            result->insert("auth",saved);
        }
        result->insert("ok",true);
    });
    job->setParent(this);
    connect(job,&QThread::finished,this,[result,reply]{reply(*result);},Qt::QueuedConnection);
    connect(job,&QThread::finished,job,&QObject::deleteLater);
    job->start();
}
