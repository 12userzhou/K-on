#pragma once
#include "bridge.hpp"
#include <QDialog>
#include <QTimer>

class QLineEdit;
class QPushButton;
class QLabel;

// Standalone identity verification. The media player never receives this profile.
class SpotifyLogin final : public QDialog {
public:
    explicit SpotifyLogin(QWidget *parent=nullptr);
    ~SpotifyLogin() override;
protected:
    void done(int result) override;
private:
    friend class GuiTests;
    Bridge bridge;
    RequestJob *job=nullptr;
    QTimer expiry;
    QLineEdit *client=nullptr;
    QPushButton *action=nullptr,*official=nullptr;
    QLabel *status=nullptr;
    bool launched=false;
    void reset(const QString &message={});
    void authorize();
    void signedIn(const Obj &response);
    void renew();
    void signOut();
    Obj session;
};
