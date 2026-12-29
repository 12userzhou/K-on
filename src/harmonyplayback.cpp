#include "window.hpp"
#include <QCoreApplication>
#include <QHarmonyAppJsContext>
#include <QPointer>

namespace {
QPointer<Window> player;
napi_value control(napi_env env,napi_callback_info info) {
    napi_value arg=nullptr;
    size_t count=1;
    char action[16]{};
    if(napi_get_cb_info(env,info,&count,&arg,nullptr,nullptr)==napi_ok && count==1 &&
       napi_get_value_string_utf8(env,arg,action,sizeof(action),nullptr)==napi_ok) {
        QNativeInterface::QHarmonyApplication::runOnQtThread([cmd=QByteArray(action)]{
            if(!player || player->now().isEmpty()) return;
            if((cmd=="play" && player->status()=="Paused") || (cmd=="pause" && player->status()=="Playing"))
                player->toggle();
            else if(cmd=="stop") player->stop();
            else if(cmd=="next") player->changeTrack(1,Window::Advance::Remote);
            else if(cmd=="previous") player->changeTrack(-1,Window::Advance::Remote);
        });
    }
    return nullptr;
}
}

void Window::setupHarmonyPlayback() {
    player=this;
    connect(this,&Window::playerChanged,this,[this,last=QString(),previousTitle=QString()]() mutable {
        const auto state=status();
        const auto title=now()["title"].toString().left(128);
        if(state==last && title==previousTitle) return;
        last=state;
        previousTitle=title;
        QNativeInterface::QHarmonyApplication::runOnJsThread([state,title](QHarmonyJsContext &js){
            const auto env=js.env();
            auto ability=QHarmonyAppJsContext::fromJsContext(js).defaultAbility();
            napi_value method,args[3];
            if(!ability || napi_get_named_property(env,ability,"updatePlayback",&method)!=napi_ok ||
               napi_create_string_utf8(env,state.toUtf8().constData(),NAPI_AUTO_LENGTH,&args[0])!=napi_ok ||
               napi_create_string_utf8(env,title.toUtf8().constData(),NAPI_AUTO_LENGTH,&args[1])!=napi_ok ||
               napi_create_function(env,"control",NAPI_AUTO_LENGTH,control,nullptr,&args[2])!=napi_ok) return;
            napi_call_function(env,ability,method,3,args,nullptr);
        });
    });
}
