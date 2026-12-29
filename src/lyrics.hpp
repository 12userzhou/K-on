#pragma once
#include <QWidget>

class QBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;

struct LyricLine {
    qint64 time=-1;
    QString text;
};
QList<LyricLine> parseLyrics(QString text);

class LyricsPage final : public QWidget {
    Q_OBJECT
public:
    explicit LyricsPage(QWidget *parent=nullptr);
    void setCover(const QPixmap &image);
    void setTrack(const QString &title,const QString &detail);
    void message(const QString &text,bool canRetry=false);
    void setLyrics(const QString &text,qint64 position);
    void sync(qint64 position);
signals:
    void backRequested();
    void retryRequested();
    void seekRequested(qint64 time);
protected:
    void resizeEvent(QResizeEvent *e) override;
private:
    void layoutInfo();
    QBoxLayout *body,*info;
    QWidget *art;
    QLabel *title,*detail,*empty,*caption;
    QPushButton *retry;
    QListWidget *lines;
    QString fullTitle,fullDetail;
    QList<LyricLine> lyrics;
    int active=-1;
};
