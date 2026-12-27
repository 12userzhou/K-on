#pragma once
#include <QtGlobal>
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(Q_OS_HARMONY)
#include <sys/resource.h>
#endif

inline void prepareDesktop() {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(Q_OS_HARMONY)
    const rlimit noCore{0,0};
    setrlimit(RLIMIT_CORE,&noCore);
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORMTHEME") && qEnvironmentVariableIsSet("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORMTHEME","xdgdesktopportal");
#endif
}
