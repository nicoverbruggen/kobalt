#pragma once
#include <QPointer>
#include "app/reader/settings/sleep_gallery.h"
#include "platform/api/reader_host_services.h"

namespace kobalt::ui {
class ChoiceModal;
}

namespace kobalt::reader {
class SleepEditor;
}

namespace kobalt::library {
class LibrarySleep final : public QObject
{
public:
    LibrarySleep(QWidget &surface, const ReaderHostServices &host, QJsonObject &preferences,
                 std::function<void()> changed);
    void open();
    void resize();
    void turn(int direction);

    bool visible() const { return gallery; }

    bool dismiss();

private:
    QWidget &surface;
    const ReaderHostServices &host;
    QJsonObject &preferences;
    std::function<void()> changed;
    QPointer<reader::SleepGallery> gallery;
    QPointer<reader::SleepEditor> editor;
    QPointer<ui::ChoiceModal> greeting;
    std::unique_ptr<KeyboardController> keyboard;
    QImage cover, page, overlay;
    quint64 generation = 0;
    sleep::Snapshot sample() const;
    QHash<int, sleep::Place> places() const;
    void customize(sleep::Design design);
    void closeGallery();
    void loadImages();
    void wallpaper(const QString &name, QSize size);
    void help(const QString &name, const QString &title, const QString &message);
};
} // namespace kobalt::library
