#include "window.hpp"
#include "startup.hpp"
#ifdef QINGYIN_MPRIS
#include "mpris.hpp"
#endif
#include <QApplication>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStyleFactory>

namespace {
QLoggingCategory::CategoryFilter previousFilter=nullptr;
void protectPlaybackLogs(QLoggingCategory *category) {
    const QByteArrayView name(category->categoryName());
    if(name=="qt.multimedia" || name.startsWith("qt.multimedia.")) {
        for(auto level:{QtDebugMsg,QtInfoMsg,QtWarningMsg,QtCriticalMsg})
            category->setEnabled(level,false);
    } else if(previousFilter) previousFilter(category);
}
}

int main(int argc,char **argv) {
    prepareDesktop();
    // An inherited multimedia debug setting can make FFmpeg print the input
    // path or a complete signed URL. Environment rules override setFilterRules.
    qunsetenv("QT_FFMPEG_DEBUG");
    previousFilter=QLoggingCategory::installFilter(protectPlaybackLogs);
    QApplication app(argc,argv);
    QCoreApplication::setOrganizationName("qingyin");
    QCoreApplication::setApplicationName("qingyin");
    QApplication::setApplicationDisplayName("轻音");
    QApplication::setDesktopFileName("qingyin");
    QApplication::setWindowIcon(QIcon(":/qingyin.svg"));
    QApplication::setStyle("Fusion");
    Window w;
#ifdef QINGYIN_MPRIS
    PlayerBus bus(&w);
#endif
    QStringList files;
    for(const auto &file:app.arguments().mid(1))
        if(QFileInfo(file).isFile()) files<<file;
    w.show();
    if(!files.empty()) w.openFiles(files);
    return app.exec();
}
