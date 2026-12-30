#pragma once
class QDialog;
class QPushButton;
#ifdef QINGYIN_PHONE
void pinDismiss(QDialog *dialog,QPushButton *button);
#endif
#include "bridge.hpp"
#include <QIcon>
#include <functional>
#include <QListWidget>
#include <QSlider>
#include <QStyledItemDelegate>

struct Colors {
    QString bg,panel,inner,text,second,muted,line,hover,accent,selected,active,warning;
};
class QComboBox;
class QVBoxLayout;
QComboBox *choiceBox();
#ifdef QINGYIN_PHONE
void setupLyricTouch(QListWidget *lines);
#endif
bool confirmAction(QWidget *parent,const QString &title,const QString &message,const QString &accept="删除");
QVBoxLayout *dialogBody(QDialog *dialog,QSize preferred={});
Colors colors();
QString styleSheet(const Colors &c);
QIcon glyph(const QString &name,const QString &color, int dimension=20);
QString stamp(qint64 ms);
QStringList providerIds();
QString nameOf(const QString &provider);
QString siteOf(const QString &provider);
bool webLoginAvailable(const QString &provider);
bool supportsLogin(const QString &provider);
QString infoOf(const Obj &item);
void paintCover(QPainter &p,const QRect &box,const QPixmap &photo);
QString rowKey(const Obj &item);

class Seek final : public QSlider {
public:
    explicit Seek(QWidget *parent=nullptr) : QSlider(Qt::Horizontal,parent) {setCursor(Qt::PointingHandCursor);}
protected:
    void mousePressEvent(QMouseEvent *e) override;
};
class SongDelegate final : public QStyledItemDelegate {
public:
    explicit SongDelegate(QObject *parent):QStyledItemDelegate(parent){}
    std::function<QPixmap(const Obj &)> cover;
    QString active;
    bool isQueue=false, playing=false, television=false;
    QSize sizeHint(const QStyleOptionViewItem &,const QModelIndex &) const override {return {220,television?64:53};}
    void paint(QPainter *,const QStyleOptionViewItem &,const QModelIndex &) const override;
};
