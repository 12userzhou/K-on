#include "window.hpp"
#include <QApplication>
#include <QMenu>
#include <QShortcut>
#include <QSystemTrayIcon>

bool Window::backgroundAvailable() const {
#if QT_CONFIG(sessionmanager)
    if(qApp->isSavingSession()) return false;
#endif
    return tray && tray->isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

void Window::quitPlayer() {
    quitting=true;
    close();
    // The last visible window may already have been hidden for hours.
    QCoreApplication::quit();
}

void Window::addExitActions(QMenu &menu) {
    menu.addSeparator();
    auto *resident=menu.addAction("关闭窗口时保留在托盘");
    resident->setCheckable(true);
    resident->setChecked(settings.value("closeToTray",true).toBool());
    connect(resident,&QAction::triggered,this,[this](bool checked){
        settings.setValue("closeToTray",checked);
    });
    connect(&menu,&QMenu::aboutToShow,resident,[this,resident]{
        resident->setEnabled(backgroundAvailable());
        resident->setChecked(settings.value("closeToTray",true).toBool());
    });
    menu.addAction("退出轻音\tCtrl+Q",this,&Window::quitPlayer);
}

void Window::setupTray() {
    if(tray) return;
    new QShortcut(QKeySequence("Ctrl+Q"),this,[this]{quitPlayer();});
    tray=new QSystemTrayIcon(windowIcon(),this);
    tray->setToolTip("轻音");
    auto *menu=new QMenu(this);
    menu->addAction("显示轻音",this,&Window::raisePlayer);
    menu->addSeparator();
    auto *prevAction=menu->addAction("上一首",[this]{changeTrack(-1,Advance::Remote);});
    auto *toggleAction=menu->addAction("播放 / 暂停",this,&Window::toggle);
    auto *nextAction=menu->addAction("下一首",[this]{changeTrack(1,Advance::Remote);});
    auto refreshMenu=[this,prevAction,toggleAction,nextAction]{
        toggleAction->setText(stream.recovering?"暂停":playJob?"取消加载":status()=="Playing"?"暂停":"播放");
        toggleAction->setEnabled(!queue.rows.isEmpty());
        prevAction->setEnabled(!queue.rows.isEmpty());
        nextAction->setEnabled(!queue.rows.isEmpty());
    };
    refreshMenu();
    connect(this,&Window::playerChanged,menu,refreshMenu);
    addExitActions(*menu);
    tray->setContextMenu(menu);
    connect(tray,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason reason){
        if(reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick)
            raisePlayer();
        else if(reason==QSystemTrayIcon::MiddleClick && !queue.rows.isEmpty()) toggle();
    });
    // Qt also registers when a tray host arrives after the app has started.
    tray->show();
}
