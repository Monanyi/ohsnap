#pragma once

class QImage;
class QString;
class QWidget;

// What every screenshot can do with its image, wherever it is shown.
namespace ImageActions {

bool copyToClipboard(const QImage &image);
// Replace the destination only after a complete, successful image write.
bool saveImage(const QImage &image, const QString &path);

// Asks for a file name and saves there. Returns true once the file is written;
// false when the user cancels or saving fails (the user has been told why).
bool saveWithDialog(const QImage &image, QWidget *parent = nullptr);

} // namespace ImageActions
