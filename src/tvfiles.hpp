#pragma once
#include <QStringList>
#include <functional>

class QWidget;

namespace TvFiles {
bool hasDocumentPicker();
QStringList paths(const QStringList &patterns);
void choose(QWidget *parent,const QString &title,const QStringList &patterns,
            std::function<void(QString)> selected);
QString instructions();
}
