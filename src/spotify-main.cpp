#include "spotify.hpp"
#include "startup.hpp"
#include <QApplication>
#include <QIcon>

int main(int argc,char **argv) {
    prepareDesktop();
    QApplication app(argc,argv);
    QCoreApplication::setOrganizationName("qingyin");
    QCoreApplication::setApplicationName("qingyin");
    QApplication::setApplicationDisplayName("轻音");
    QApplication::setStyle("Fusion");
    QApplication::setWindowIcon(QIcon(":/qingyin.svg"));
    SpotifyLogin dialog;
    dialog.show();
    return app.exec();
}
