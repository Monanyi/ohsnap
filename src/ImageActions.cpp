#include "ImageActions.h"

#include "settings/Settings.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QSaveFile>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ImageActions", text);
}

} // namespace

namespace ImageActions {

bool copyToClipboard(const QImage &image)
{
    if (image.isNull())
        return false;
    QClipboard *clipboard = QGuiApplication::clipboard();
    clipboard->setImage(image);
    return clipboard->ownsClipboard();
}

bool saveImage(const QImage &image, const QString &path)
{
    if (image.isNull())
        return false;
    const QByteArray format = QFileInfo(path).suffix().toLower().toLatin1();
    const bool jpeg = format == "jpg" || format == "jpeg";
    if (!jpeg && format != "png" && format != "bmp")
        return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && image.save(&file, format.constData(), jpeg ? 95 : -1)
           && file.commit();
}

bool saveWithDialog(const QImage &image, QWidget *parent)
{
    Settings &settings = Settings::instance();
    const QString dir = settings.saveDir();
    const QString name = QStringLiteral("ohsnap_%1")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));

    const QString png = tr("PNG 图片 (*.png)");
    const QString jpeg = tr("JPEG 图片 (*.jpg *.jpeg)");
    const QString bmp = tr("BMP 图片 (*.bmp)");
    QString chosenFilter = png;
    QString path = QFileDialog::getSaveFileName(parent, tr("保存截图"), QDir(dir).filePath(name),
                                                QStringList{png, jpeg, bmp}.join(QStringLiteral(";;")),
                                                &chosenFilter);
    if (path.isEmpty())
        return false;

    // A name typed without an extension gets the one of the type chosen in the dialog.
    if (QFileInfo(path).suffix().isEmpty()) {
        path += chosenFilter == jpeg ? QStringLiteral(".jpg")
                : chosenFilter == bmp ? QStringLiteral(".bmp")
                                      : QStringLiteral(".png");
        // The dialog could only confirm the name it returned, not the
        // different name we just constructed by appending a suffix.
        if (QFileInfo::exists(path)
            && QMessageBox::question(parent, tr("替换文件"),
                                     tr("文件已经存在，是否替换？\n%1").arg(QDir::toNativeSeparators(path)),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return false;
    }

    if (!saveImage(image, path)) {
        QMessageBox::warning(parent, QStringLiteral("ohsnap"),
                             tr("无法保存图片。请检查文件名、目录权限和剩余空间。\n%1")
                                 .arg(QDir::toNativeSeparators(path)));
        return false;
    }
    if (settings.get(Setting::RememberSaveDir).toBool())
        settings.set(Setting::SaveDir, QFileInfo(path).absolutePath());
    return true;
}

} // namespace ImageActions
