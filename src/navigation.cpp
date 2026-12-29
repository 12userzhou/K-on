#include "window.hpp"
#include <QApplication>
#include <QFileDialog>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <limits>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {
bool isTelevision() {
#ifdef Q_OS_ANDROID
    const QJniObject context=QNativeInterface::QAndroidApplication::context();
    if(!context.isValid()) return false;
    const auto resources=context.callObjectMethod("getResources","()Landroid/content/res/Resources;");
    if(!resources.isValid()) return false;
    const auto config=resources.callObjectMethod("getConfiguration","()Landroid/content/res/Configuration;");
    // Configuration.UI_MODE_TYPE_MASK / UI_MODE_TYPE_TELEVISION
    return config.isValid() && (config.getField<jint>("uiMode")&15)==4;
#else
    return false;
#endif
}

// Painted inside the focused control so the outline never shifts its layout.
// In lists the outline follows one row, separate from the playing-song color.
class Outline final:public QWidget {
public:
    explicit Outline(QWidget *parent):QWidget(parent) {
        setObjectName("remoteOutline");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#053c37"),5));
        const QRectF box=QRectF(rect()).adjusted(2.5,2.5,-2.5,-2.5);
        const auto radius=parentWidget()->objectName()=="play"?box.height()/2:7;
        p.drawRoundedRect(box,radius,radius);
        p.setPen(QPen(QColor("#51f5c1"),2.5));
        p.drawRoundedRect(box,radius,radius);
    }
};

bool entry(QWidget *w) {
    return qobject_cast<QLineEdit *>(w) || qobject_cast<QPlainTextEdit *>(w);
}
bool interactive(QWidget *w) {
    if(!w || !w->isEnabled() || !w->isVisible() || w->focusPolicy()==Qt::NoFocus) return false;
    if(auto *list=qobject_cast<QListWidget *>(w)) return list->count()>0;
    if(qobject_cast<QAbstractButton *>(w)) return !entry(w->parentWidget());
    return qobject_cast<QComboBox *>(w) || qobject_cast<QSlider *>(w) || entry(w);
}
QRect bounds(QWidget *w) {
    return QRect(w->mapTo(w->window(),QPoint()),w->size());
}

// Compare directional gaps instead of centers. A wide list is immediately
// below the header even if its center is hundreds of pixels away.
QWidget *neighbor(QWidget *current,int key) {
    const bool side=key==Qt::Key_Left || key==Qt::Key_Right;
    const bool forward=key==Qt::Key_Right || key==Qt::Key_Down;
    auto project=[side](const QRect &r){return side?r:QRect(r.y(),r.x(),r.height(),r.width());};
    const auto from=project(bounds(current));
    QWidget *best=nullptr;
    int distance=std::numeric_limits<int>::max();
    for(auto *w:current->window()->findChildren<QWidget *>()) {
        if(w==current || w->window()!=current->window() || !interactive(w)) continue;
        const auto to=project(bounds(w));
        const int gap=forward?to.left()-from.right():from.left()-to.right();
        if(gap<0) continue;
        const int cross=qMax(0,qMax(to.top()-from.bottom(),from.top()-to.bottom()));
        if(side && cross>0) continue;
        const int score=gap*8+qMin(cross,110)*2+qAbs(to.center().y()-from.center().y())/5;
        if(score<distance) {distance=score;best=w;}
    }
    return best;
}
}

class RemoteNavigation final:public QObject {
    Window *player;
    QPointer<Outline> outline;
    QPointer<QWidget> editing;
    bool remote=false;

    bool owns(QWidget *w) const {
        for(auto *p=w;p;p=p->parentWidget()) {
            if(p==player) return true;
            if(qobject_cast<QFileDialog *>(p)) return false;
        }
        return false;
    }
    void highlight() {
        auto *w=qApp->focusWidget();
        if(!remote || !owns(w) || !interactive(w) || editing==w) {
            if(outline) outline->hide();
            return;
        }
        auto *parent=w;
        auto rect=w->rect();
        if(auto *list=qobject_cast<QListWidget *>(w)) {
            parent=list->viewport();
            rect=list->visualItemRect(list->currentItem());
        }
        if(!outline) outline=new Outline(parent);
        else if(outline->parentWidget()!=parent) outline->setParent(parent);
        outline->setGeometry(rect);
        outline->raise();
        outline->show();
    }
    void focus(QWidget *w,int key) {
        if(!interactive(w)) return;
        if(editing && editing!=w) editing.clear();
        w->setFocus(Qt::TabFocusReason);
        if(entry(w) && player->television) QGuiApplication::inputMethod()->hide();
        for(auto *p=w->parentWidget();p && p!=w->window();p=p->parentWidget())
            if(auto *scroll=qobject_cast<QScrollArea *>(p)) scroll->ensureWidgetVisible(w,8,12);
        if(auto *list=qobject_cast<QListWidget *>(w)) {
            if(!list->currentItem()) {
                int row=key==Qt::Key_Up?list->count()-1:0;
                if(list==player->list && player->queueView && player->track>=0) row=player->track;
                list->setCurrentRow(row);
            }
            if(list->currentItem()) list->scrollToItem(list->currentItem());
        }
        highlight();
    }
    void initial(QWidget *top) {
        if(top==player && interactive(player->platforms)) {focus(player->platforms,Qt::Key_Down);return;}
        for(auto *child:top->findChildren<QWidget *>())
            if(child->window()==top && interactive(child)) {focus(child,Qt::Key_Down);return;}
    }
    void move(QWidget *current,int key) {
        if(auto *list=qobject_cast<QListWidget *>(current)) {
            const auto index=list->currentRow();
            if((key==Qt::Key_Up && index>0) || (key==Qt::Key_Down && index<list->count()-1)) {
                list->setCurrentRow(index+(key==Qt::Key_Down?1:-1));
                focus(list,key);
                return;
            }
            if(key==Qt::Key_Right && list==player->list && list->currentItem()) {
                emit list->customContextMenuRequested(list->visualItemRect(list->currentItem()).center());
                return;
            }
            // Large catalogs should not require hundreds of key presses to leave.
            if(key==Qt::Key_Left && list==player->list) {focus(player->play,key);return;}
            if(key==Qt::Key_Left || key==Qt::Key_Right)
                key=key==Qt::Key_Left?Qt::Key_Up:Qt::Key_Down;
        }
        if(key==Qt::Key_Left || key==Qt::Key_Right) {
            const int sign=key==Qt::Key_Left?-1:1;
            if(current==player->progress) {player->seek(player->position()+sign*10000);return;}
            if(current==player->volume) {player->volume->setValue(player->volume->value()+sign*5);return;}
        }
        if(auto *next=neighbor(current,key)) focus(next,key);
    }
    void confirm(QWidget *w) {
        if(auto *combo=qobject_cast<QComboBox *>(w)) {combo->showPopup();return;}
        if(auto *button=qobject_cast<QAbstractButton *>(w)) {button->click();return;}
        if(auto *list=qobject_cast<QListWidget *>(w)) {
            auto *item=list->currentItem();
            if(!item || !item->flags().testFlag(Qt::ItemIsEnabled)) return;
            if(list==player->list) player->activate(list->currentRow());
            else if(list->objectName()=="importPreview") {
                if(item->flags().testFlag(Qt::ItemIsUserCheckable))
                    item->setCheckState(item->checkState()==Qt::Checked?Qt::Unchecked:Qt::Checked);
            } else emit list->itemClicked(item);
            return;
        }
        if(entry(w)) {
#ifdef Q_OS_ANDROID
            if(player->television && player->editWithRemote(w)) return;
#endif
            editing=w;
            highlight();
            // Some Android TV IMEs treat the key-up of DPAD_CENTER as Done.
            // Open after that pair has finished and Qt has committed focus.
            QTimer::singleShot(160,this,[this]{
                if(editing && editing->hasFocus()) QGuiApplication::inputMethod()->show();
            });
        } else if(w==player->progress || w==player->volume) focus(player->play,Qt::Key_Down);
    }

    bool eventFilter(QObject *target,QEvent *event) override {
        const auto type=event->type();
        if(type!=QEvent::KeyPress && type!=QEvent::MouseButtonPress && type!=QEvent::TouchBegin &&
           type!=QEvent::Show && type!=QEvent::Resize && type!=QEvent::Wheel) return false;
        auto *w=qobject_cast<QWidget *>(target);
        if(!w || !owns(w)) return false;
        if(type==QEvent::MouseButtonPress || type==QEvent::TouchBegin || type==QEvent::Wheel) {
            remote=false;
            editing.clear();
            if(outline) outline->hide();
            return false;
        }
        if(type==QEvent::Resize) {
            if(remote && outline && w==outline->parentWidget()) highlight();
            return false;
        }
        if(type==QEvent::Show) {
            if(!remote && !player->television) return false;
            if(w->objectName()=="lyricLines" && remote && player->nowPlaying->hasFocus()) {
                auto *list=qobject_cast<QListWidget *>(w);
                if(list && !list->property("navigationConnected").toBool()) {
                    list->setProperty("navigationConnected",true);
                    connect(list,&QListWidget::currentRowChanged,this,[this,list]{
                        if(remote && list->hasFocus()) highlight();
                    });
                    connect(list->verticalScrollBar(),&QScrollBar::valueChanged,this,[this,list]{
                        if(remote && list->hasFocus()) highlight();
                    });
                }
                // Lyrics can arrive after a lookup. Leave the user's new focus
                // alone if they moved to a different control in the meantime.
                QTimer::singleShot(0,this,[this,lines=QPointer<QWidget>(w)]{
                    if(remote && lines && lines->isVisible() && player->nowPlaying->hasFocus())
                        focus(lines,Qt::Key_Down);
                });
            } else if(auto *menu=qobject_cast<QMenu *>(w)) {
                for(auto *a:menu->actions()) {
                    if(a->isVisible() && a->isEnabled() && !a->isSeparator()) {menu->setActiveAction(a);break;}
                }
            } else if(w->isWindow()) {
                if(player->television) remote=true;
                QTimer::singleShot(0,this,[this,top=QPointer<QWidget>(w)]{
                    if(!top || !top->isActiveWindow()) return;
                    if(!remote) return;
                    auto *current=top->focusWidget();
                    if(!interactive(current)) initial(top);
                    else focus(current,Qt::Key_Down);
                });
            }
            return false;
        }
        const auto *press=static_cast<QKeyEvent *>(event);
        if(press->modifiers() & ~(Qt::KeypadModifier|Qt::GroupSwitchModifier)) return false;
        const int key=press->key();
        const bool ok=key==Qt::Key_Select || key==Qt::Key_Return || key==Qt::Key_Enter;
        const bool arrow=key==Qt::Key_Up || key==Qt::Key_Down || key==Qt::Key_Left || key==Qt::Key_Right;
        if(!arrow && !ok && key!=Qt::Key_Back) return false;
        if(auto *menu=qobject_cast<QMenu *>(w->window())) {
            if(key==Qt::Key_Back) {menu->close();return true;}
            if(key==Qt::Key_Select) {
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QCoreApplication::sendEvent(menu,&enter);
                return true;
            }
            return false;
        }
        auto *top=w->window();
        if(top!=player && !qobject_cast<QDialog *>(top)) return false;
        if(auto *modal=qApp->activeModalWidget();modal && modal!=top) return false;
        if(key==Qt::Key_Back) {
            if(press->isAutoRepeat()) return true;
            if(editing) {
                QGuiApplication::inputMethod()->hide();
                editing.clear();highlight();
                return true;
            }
            if(top==player) {
                // Raised children are last in the stacking order. Back dismisses
                // the method picker before its underlying login page.
                const auto sheets=player->findChildren<QDialog *>(QString(),Qt::FindDirectChildrenOnly);
                for(auto it=sheets.crbegin();it!=sheets.crend();++it) {
                    if((*it)->isWindow() || !(*it)->isVisible()) continue;
                    (*it)->reject();
                    return true;
                }
            }
            if(auto *dialog=qobject_cast<QDialog *>(top)) {dialog->reject();return true;}
            return false; // Window handles lyrics, history and background playback.
        }
        auto *current=top->focusWidget();
        if(entry(current)) {
            if(!player->television && key!=Qt::Key_Select && !remote) return false;
            if(editing==current) {
                if(arrow && (key==Qt::Key_Up || key==Qt::Key_Down) &&
                   !QGuiApplication::inputMethod()->isVisible()) editing.clear();
                else if(!ok || qobject_cast<QPlainTextEdit *>(current)) return false;
                else {
                    editing.clear();
                    QGuiApplication::inputMethod()->hide();
                    highlight();
                    if(key!=Qt::Key_Select) return false;
                    if(current==player->search) player->runSearch();
                    return true;
                }
            }
        }
        if(ok && press->isAutoRepeat()) return true;
        remote=true;
        if(!interactive(current)) {initial(top);return true;}
        highlight();
        if(arrow) move(current,key);
        else confirm(current);
        return true;
    }
public:
    explicit RemoteNavigation(Window *window):QObject(window),player(window) {
        qApp->installEventFilter(this);
        connect(player->list,&QListWidget::currentRowChanged,this,[this]{
            if(remote && player->list->hasFocus()) highlight();
        });
        connect(player->list->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{
            if(remote && player->list->hasFocus()) highlight();
        });
        connect(qApp,&QApplication::focusChanged,this,[this](QWidget *,QWidget *current){
            if(editing!=current) editing.clear();
            if(remote) highlight();
        });
    }
};

void Window::setupNavigation() {
    new RemoteNavigation(this);
    if(isTelevision()) enableTelevision();
}

void Window::enableTelevision() {
    if(television) return;
    television=true;
    setProperty("television",true);
    delegate->television=true;
    nowPlaying->setMinimumHeight(58);
    layout()->setContentsMargins(24,12,24,12);
    setStyleSheet(styleSheet()+QStringLiteral(R"(
        QWidget#root QPushButton, QWidget#root QComboBox, QWidget#root QLineEdit {font-size:16px;}
        QWidget#root QLabel#heading, QWidget#root QLabel#hero {font-size:21px;}
        QWidget#root QLabel#title, QWidget#root QLabel#fine {font-size:16px;}
        QWidget#root QLabel#muted {font-size:14px;}
        QMenu::item {font-size:16px; padding:11px 20px;}
        QListWidget#lyricLines {font-size:19px;}
        QListWidget#touchChoices {font-size:17px;}
    )"));
    layoutCatalogHeader();
    platforms->setFocus(Qt::TabFocusReason);
}
