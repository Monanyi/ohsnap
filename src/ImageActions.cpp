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

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ImageActions", text);
}

} // namespace

namespace ImageActions {

void copyToClipboard(const QImage &image)
{
    QGuiApplication::clipboard()->setImage(image);
}

bool saveWithDialog(const QImage &image, QWidget *parent)
{
    Settings &settings = Settings::instance();
    const QString dir = settings.saveDir();
    const QString name = QStringLiteral("ohsnap_%1.png")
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
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    const int quality = (suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")) ? 95 : -1;

    if (!image.save(path, nullptr, quality)) {
        QMessageBox::warning(parent, QStringLiteral("ohsnap"),
                             tr("无法保存到：\n%1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    if (settings.get(Setting::RememberSaveDir).toBool())
        settings.set(Setting::SaveDir, QFileInfo(path).absolutePath());
    return true;
}

} // namespace ImageActions
