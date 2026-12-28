#include "tvfiles.hpp"
#include "widgets.hpp"
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace TvFiles {
bool hasDocumentPicker() {
#ifdef Q_OS_ANDROID
    const QJniObject context=QNativeInterface::QAndroidApplication::context();
    if(!context.isValid()) return false;
    const auto packages=context.callObjectMethod("getPackageManager","()Landroid/content/pm/PackageManager;");
    if(!packages.isValid()) return false;
    const auto action=QJniObject::fromString("android.intent.action.OPEN_DOCUMENT");
    const auto openable=QJniObject::fromString("android.intent.category.OPENABLE");
    const auto mime=QJniObject::fromString("*/*");
    QJniObject intent("android/content/Intent","(Ljava/lang/String;)V",action.object<jstring>());
    intent.callObjectMethod("addCategory","(Ljava/lang/String;)Landroid/content/Intent;",openable.object<jstring>());
    intent.callObjectMethod("setType","(Ljava/lang/String;)Landroid/content/Intent;",mime.object<jstring>());
    return intent.callObjectMethod("resolveActivity",
        "(Landroid/content/pm/PackageManager;)Landroid/content/ComponentName;",packages.object()).isValid();
#else
    return false;
#endif
}

static QString directory() {
#ifdef Q_OS_ANDROID
    const QJniObject context=QNativeInterface::QAndroidApplication::context();
    if(!context.isValid()) return {};
    const auto music=QJniObject::fromString("Music");
    const auto dir=context.callObjectMethod("getExternalFilesDir","(Ljava/lang/String;)Ljava/io/File;",
                                             music.object<jstring>());
    if(!dir.isValid()) return {};
    return dir.callObjectMethod("getAbsolutePath","()Ljava/lang/String;").toString();
#else
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/Music";
#endif
}

QString instructions() {
    return "请将文件复制到电视的 Android/data/org.qingyin.player/files/Music 目录后重新打开。卸载应用会清除此目录，请保留原件。";
}

QStringList paths(const QStringList &patterns) {
    // Only app-specific external storage, no media library or filesystem permission.
    const auto path=directory();
    if(path.isEmpty() || !QDir::isAbsolutePath(path) || QFileInfo(path).isSymLink()) return {};
    const QDir dir(path);
    const auto entries=dir.entryInfoList(patterns,QDir::Files|QDir::Readable|QDir::NoSymLinks,
                                         QDir::Name|QDir::IgnoreCase);
    QStringList files;
    for(const auto &entry:entries)
        if(entry.isFile() && !entry.isSymLink()) files.append(entry.absoluteFilePath());
    return files;
}

void choose(QWidget *parent,const QString &title,const QStringList &patterns,
            std::function<void(QString)> selected) {
    auto *dialog=new QDialog(parent);
    dialog->setWindowTitle(title);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto *layout=dialogBody(dialog,{560,440});
    auto *headline=new QLabel(title);
    headline->setObjectName("heading");
    layout->addWidget(headline);
    auto *list=new QListWidget;
    list->setObjectName("touchChoices");
    list->setAccessibleName(title);
    const auto files=paths(patterns);
    for(const auto &path:files) list->addItem(QFileInfo(path).fileName());
    list->setVisible(!files.isEmpty());
    layout->addWidget(list,1);
    auto *help=new QLabel(instructions());
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *cancel=new QPushButton("返回");
    cancel->setAutoDefault(false);
    layout->addWidget(cancel,0,Qt::AlignRight);
    QObject::connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
    auto accept=[dialog,list,files,selected](QListWidgetItem *item){
        const auto path=files.value(list->row(item));
        if(path.isEmpty() || !dialog->isVisible() || QFileInfo(path).isSymLink()) return;
        dialog->accept();
        selected(path);
    };
    QObject::connect(list,&QListWidget::itemClicked,dialog,accept);
    QObject::connect(list,&QListWidget::itemActivated,dialog,accept);
    dialog->open();
    if(!files.isEmpty()) {list->setCurrentRow(0);list->setFocus();}
}
}
