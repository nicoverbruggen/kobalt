#include "hosts/kobo/common/native_tile_cover.h"
#include "hosts/kobo/common/native_ui.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QDynamicPropertyChangeEvent>
#include <QPointer>
#include <QWidget>
#include <cstdio>
#include <cstdlib>

// The probe uses exported accessors, so these synthetic native types need no
// firmware layout. The SDK supplies the same Qt image and widget ABI.
class Content
{
public:
    QString book, image;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QString getId() const;
#else
    QString getId(const QString &) const;
#endif
    QString getImageId() const;
};
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
QString Content::getId() const
{
    return book;
}
#else
QString Content::getId(const QString &) const
{
    return book;
}
#endif
QString Content::getImageId() const
{
    return image;
}

class Volume : public Content
{
};

class Image
{
public:
    static bool isDefaultCoverImage(const QString &id);
};

bool Image::isDefaultCoverImage(const QString &id)
{
    return id == "default";
}

class VolumePixmapView final : public QWidget
{
    Q_OBJECT
public:
    Volume volume;
    const Volume &getVolume() const;
};

const Volume &VolumePixmapView::getVolume() const
{
    return volume;
}

namespace kobalt {
static QString gridPath;
static int gridLookups = 0;

QString nativeReaderCoverPath(const void *, NativeCoverSize size)
{
    if (size != NativeCoverSize::Grid)
        std::abort();
    ++gridLookups;
    return gridPath;
}

extern "C" void kobalt_tile_set_image(QWidget *, const QImage &, const QString &);
extern "C" void kobalt_tile_set_content(QWidget *, const void *, const QString &);
extern "C" void kobalt_tile_image_loaded(QWidget *, const QString &);
extern "C" void kobalt_tile_default_cover(QWidget *);
} // namespace kobalt

class DeleteCaptureFilter final : public QObject
{
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::DynamicPropertyChange
            && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()
                    == "_kobaltTileAssignment") {
            delete watched;
            return true;
        }
        return false;
    }
};

using namespace kobalt;

static void require(bool condition, const char *description)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", description);
        std::exit(1);
    }
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    nativeTileSetImage = [](QWidget *, const QImage &, const QString &) { };
    nativeTileSetContent = [](QWidget *widget, const void *volume, const QString &) {
        static_cast<VolumePixmapView *>(widget)->volume = *static_cast<const Volume *>(volume);
    };
    nativeTileImageLoaded = [](QWidget *, const QString &) { };
    nativeTileDefaultCover = [](QWidget *widget) {
        QImage generated(40, 60, QImage::Format_RGB32);
        generated.fill(Qt::gray);
        kobalt_tile_set_image(widget, generated, "generated");
    };
    initializeNativeTileCoverProbe();
    require(nativeTileCoverProbeEnabled(), "all hooks enable the probe");
    Volume book;
    book.book = "edition-a";
    book.image = "cover-a";
    Volume other = book;
    other.book = "edition-b";
    QImage cover(80, 120, QImage::Format_RGB32);
    cover.fill(Qt::blue);
    QWidget unrelated;
    kobalt_tile_set_image(&unrelated, cover, "unrelated");
    require(!unrelated.property("_kobaltTileAssignment").isValid(),
            "unrelated images bypass cover capture");
    QImage retained;
    {
        VolumePixmapView tile;
        kobalt_tile_set_content(&tile, &book, "thumbnail");
        kobalt_tile_set_image(&tile, cover, "cover-a");
        tile.show();
        app.processEvents();
        require(nativeOpeningCover(&book, OpeningScreen::Splash).isNull(),
                "the quick splash skips a visible cover");
        require(nativeOpeningCover(&book, OpeningScreen::Progress).isNull(),
                "cover opt-out still shows progress");
        retained = nativeOpeningCover(&book, OpeningScreen::Cover);
        require(retained.cacheKey() == cover.cacheKey(), "snapshot shares the assigned image");
        require(gridLookups == 0, "the splash and visible tile avoid disk lookup");
        require(nativeOpeningCover(&other, OpeningScreen::Cover).isNull(),
                "different edition rejected");
        QImage taller(540, 810, QImage::Format_RGB32);
        kobalt_tile_set_image(&tile, taller, "cover-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).cacheKey() == taller.cacheKey(),
                "larger tile shares its original dimensions");
        QImage large(1072, 1448, QImage::Format_RGB32);
        kobalt_tile_set_image(&tile, large, "cover-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "full-screen cover rejected");
        kobalt_tile_set_image(&tile, cover, "cover-a");
        tile.hide();
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(), "hidden tile rejected");
        tile.show();
        app.processEvents();
        kobalt_tile_image_loaded(&tile, "another-edition");
        require(!nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "unrelated invalidation ignored");
        kobalt_tile_image_loaded(&tile, "edition-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "native invalidation clears capture");
        kobalt_tile_set_image(&tile, cover, "cover-a");
        tile.volume.image = "new-cover";
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "changed image identity rejected");
        tile.volume = book;
        kobalt_tile_set_content(&tile, &book, "thumbnail");
        require(!nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "unchanged content keeps capture");
        kobalt_tile_set_content(&tile, &book, "another-size");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "image type change clears capture");
        kobalt_tile_set_image(&tile, cover, "cover-a");
        kobalt_tile_default_cover(&tile);
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "generated placeholder rejected");
        tile.volume.image = "default";
        kobalt_tile_set_image(&tile, cover, "default");
        require(nativeOpeningCover(&tile.volume, OpeningScreen::Cover).isNull(),
                "default image ID rejected");
        tile.volume = book;
        kobalt_tile_set_image(&tile, cover, "cover-a");
        {
            VolumePixmapView duplicate;
            kobalt_tile_set_content(&duplicate, &book, "thumbnail");
            kobalt_tile_set_image(&duplicate, cover, "cover-a");
            duplicate.show();
            app.processEvents();
            require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                    "ambiguous visible tiles rejected");
        }
        require(!nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "destroyed duplicate no longer ambiguous");
        kobalt_tile_set_image(&tile, QImage(), "cover-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "null assignment clears capture");
    }
    require(retained.pixel(0, 0) == qRgb(0, 0, 255), "snapshot survives tile destruction");
    {
        VolumePixmapView tile;
        kobalt_tile_set_content(&tile, &book, "thumbnail");
        tile.show();
        app.processEvents();
        QImage newer(160, 240, QImage::Format_RGB32);
        newer.fill(Qt::green);
        static const QImage *replacement = nullptr;
        static bool reentered = false;
        replacement = &newer;
        nativeTileSetImage = [](QWidget *widget, const QImage &, const QString &) {
            if (!reentered) {
                reentered = true;
                kobalt_tile_set_image(widget, *replacement, "cover-a");
            }
        };
        kobalt_tile_set_image(&tile, cover, "cover-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).cacheKey() == newer.cacheKey(),
                "reentrant image assignment must keep the newer image");
        nativeTileSetImage = [](QWidget *, const QImage &, const QString &) { };
    }
    {
        VolumePixmapView tile;
        kobalt_tile_set_content(&tile, &book, "thumbnail");
        tile.show();
        app.processEvents();
        int depth = 0;
        static int *activeDepth = nullptr;
        activeDepth = &depth;
        nativeTileDefaultCover = [](QWidget *widget) {
            if ((*activeDepth)++ == 0) {
                kobalt_tile_default_cover(widget);
                QImage generated(40, 60, QImage::Format_RGB32);
                generated.fill(Qt::gray);
                kobalt_tile_set_image(widget, generated, "generated");
            }
            --*activeDepth;
        };
        kobalt_tile_default_cover(&tile);
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "nested default generation must not admit a placeholder");
    }
    {
        nativeTileDefaultCover = [](QWidget *widget) { delete widget; };
        auto *tile = new VolumePixmapView;
        kobalt_tile_default_cover(tile);
    }
    {
        nativeTileSetImage = [](QWidget *widget, const QImage &, const QString &) {
            delete widget;
        };
        auto *tile = new VolumePixmapView;
        kobalt_tile_set_image(tile, cover, "cover-a");
    }
    {
        VolumePixmapView tile;
        kobalt_tile_set_content(&tile, &book, "thumbnail");
        tile.show();
        app.processEvents();
        nativeTileSetImage = [](QWidget *widget, const QImage &, const QString &) {
            kobalt_tile_image_loaded(widget, "edition-a");
        };
        kobalt_tile_set_image(&tile, cover, "cover-a");
        require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
                "invalidation during assignment must not restore an old capture");
    }
    {
        nativeTileSetImage = [](QWidget *, const QImage &, const QString &) { };
        DeleteCaptureFilter filter;
        QPointer<VolumePixmapView> tile = new VolumePixmapView;
        tile->installEventFilter(&filter);
        kobalt_tile_set_image(tile, cover, "cover-a");
        require(tile.isNull(), "capture tolerates deletion by a property event filter");
    }
    QTemporaryDir directory;
    require(directory.isValid(), "temporary cover directory");
    gridPath = directory.path() + "/cover.parsed";
    require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(),
            "missing grid file uses logo");
    require(cover.save(gridPath, "PNG"), "write grid fixture");
    require(nativeOpeningCover(&book, OpeningScreen::Cover).size() == cover.size(),
            "list uses grid file");
    const auto before = gridLookups;
    require(nativeOpeningCover(&book, OpeningScreen::Splash).isNull(), "splash skips grid file");
    require(nativeOpeningCover(&book, OpeningScreen::Progress).isNull(), "opt-out skips grid file");
    require(gridLookups == before, "the splash and opt-out avoid disk lookup");
    require(QFile::resize(gridPath, 128 * 1024 + 1), "pad grid file");
    require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(), "grid file byte limit");
    QImage oversized(520, 530, QImage::Format_RGB32);
    oversized.fill(Qt::red);
    require(oversized.save(gridPath, "PNG"), "write oversized grid fixture");
    require(nativeOpeningCover(&book, OpeningScreen::Cover).isNull(), "grid file pixel limit");
    nativeTileSetContent = nullptr;
    initializeNativeTileCoverProbe();
    require(!nativeTileCoverProbeEnabled(), "missing invalidation hook disables the probe");
    std::puts("PASS tile cover ownership, identity, invalidation and fallback");
    return 0;
}

#include "tile_cover.moc"
