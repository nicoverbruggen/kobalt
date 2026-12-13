#include "ui/controls/widget_traits.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "app/reader/controllers/overlay_manager.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QPointer>
#include <QtMath>
#include <QKeyEvent>
#include "check.h"

void overlayStack()
{
    using kobalt::reader::OverlayManager;
    using kobalt::reader::OverlayPiece;
    QWidget window;
    QWidget bar(&window);
    QWidget nested(&bar);
    QString built;
    OverlayPiece<QWidget> first{ [&] {
        built += QLatin1Char('A');
        first.adopt(new QWidget(&window));
    } };
    OverlayPiece<QWidget> second{ [&] {
        built += QLatin1Char('B');
        second.adopt(new QWidget(&window));
    } };
    OverlayManager overlays(
            [&] {
                using Role = OverlayManager::Role;
                using Removal = OverlayManager::Removal;
                OverlayManager::Inventory inventory;
                inventory.add({
                        { second.built(), Role::Panel, Removal::Controls },
                        { first.built(), Role::Panel, Removal::Controls },
                });
                return inventory;
            },
            [&](OverlayManager::Stack &stack) {
                stack.panel(first);
                stack.anchor(&nested);
                stack.panel(second);
                stack.anchor(&bar);
            });
    require(!overlays.popupVisible() && !overlays.inputBarrier() && !overlays.blocksRebuild(window)
                    && !overlays.inVisiblePopup(&bar),
            "An unbuilt panel intercepted input or blocked a rebuild");
    overlays.raisePopups();
    require(overlays.builtPieces() == 0 && built.isEmpty(), "Looking up overlays built a widget");
    auto *piece = first.get();
    const QRect geometry(9, 11, 40, 60);
    piece->setGeometry(geometry);
    overlays.stackPiece(window, *piece);
    require(!second.built() && overlays.builtPieces() == 1, "Restacking built another panel");
    require(window.children().indexOf(piece) < window.children().indexOf(&bar)
                    && piece->geometry() == geometry,
            "Restacking missed the next sibling or changed panel geometry");
    overlays.attachPanels();
    overlays.attachPanels();
    require(built == QStringLiteral("AB") && overlays.builtPieces() == 2,
            "Attaching panels rebuilt a widget or counted a fixed anchor");
    overlays.stackPiece(window, *second.built());
    piece->raise();
    overlays.stackPiece(window, *piece);
    const auto &children = window.children();
    require(children.indexOf(piece) < children.indexOf(second.built())
                    && children.indexOf(second.built()) < children.indexOf(&bar),
            "Restacking skipped a built panel before the fixed anchor");

    auto teardown = overlays.teardown();
    teardown.hideAndDisconnect(&window);
    first.reset();
    second.reset();
    teardown.destroy();
    require(overlays.builtPieces() == 0, "Panel count survived teardown");
    overlays.attachPanels();
    require(built == QStringLiteral("ABAB") && overlays.builtPieces() == 2,
            "The rebuild lost the panel construction order");
}

// A feature can add a dialog and its child without changing the window or manager.
void featureOverlays()
{
    using kobalt::reader::OverlayManager;
    using kobalt::ui::ModalOverlay;
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;

    struct Feature
    {
        QPointer<ModalOverlay> dialog;
        QPointer<QWidget> child;

        void open(QWidget &window)
        {
            dialog = new ModalOverlay(&window);
            child = new QWidget(dialog);
            dialog->dismissed = [this] { dialog->hide(); };
            dialog->show();
        }

        void addOverlays(OverlayManager::Inventory &inventory) const
        {
            inventory.add({
                    { dialog.data(), Role::Popup, Removal::Dialogs },
                    { child.data(), Role::Control, Removal::Controls },
            });
        }

        void detach()
        {
            dialog->dismissed = {};
            dialog.clear();
            child.clear();
        }
    } feature;

    QWidget window;
    QWidget notice(&window);
    ModalOverlay busy(&window);
    busy.setInputBarrier(false);
    QPointer<QWidget> prompt;
    QPointer<ModalOverlay> lower;
    OverlayManager overlays(
            [&] {
                OverlayManager::Inventory inventory;
                inventory.add({
                        { &notice, Role::PassiveNotice, Removal::Retained },
                        { &busy, Role::BusyNotice, Removal::Retained },
                        { prompt.data(), Role::BookPrompt, Removal::Retained },
                        { lower.data(), Role::Popup, Removal::Dialogs },
                });
                feature.addOverlays(inventory);
                return inventory;
            },
            [](OverlayManager::Stack &) {});
    window.show();
    busy.show();
    require(overlays.popupVisible() && !overlays.inputBarrier() && !overlays.blocksRebuild(window),
            "A passive notice blocked input or rebuilding");
    busy.hide();
    notice.hide();
    require(!overlays.popupVisible(), "A hidden notice counted as a visible popup");
    prompt = new QWidget(&window);
    prompt->hide();
    require(overlays.blocksRebuild(window), "A hidden book prompt allowed a rebuild");
    auto retained = overlays.teardown();
    retained.destroy();
    require(prompt, "Overlay teardown deleted a book prompt");
    delete prompt.data();

    for (int round = 0; round < 2; ++round) {
        feature.open(window);
        lower = new ModalOverlay(&window);
        lower->setInputBarrier(false);
        lower->show();
        overlays.raisePopups();
        const auto above = [&] {
            return window.children().indexOf(feature.dialog.data())
                    > window.children().indexOf(lower.data());
        };
        require(above() && overlays.inVisiblePopup(feature.child.data()) && overlays.inputBarrier()
                        && overlays.blocksRebuild(window),
                "Opening the lower popup last changed feature order or input handling");
        lower->raise();
        overlays.raisePopups(lower.data());
        require(!above(), "Restacking undid an explicit popup raise");
        overlays.raisePopups();
        require(above(), "The feature dialog did not return to its declared position");

        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(feature.dialog.data(), &escape);
        require(!feature.dialog->isVisible() && !overlays.inputBarrier()
                        && !overlays.inVisiblePopup(feature.child.data()),
                "A dismissed feature dialog still intercepted input");
        lower->hide();
        require(!overlays.blocksRebuild(window), "Dismissed dialogs blocked a rebuild");
        auto parent = feature.dialog;
        auto child = feature.child;
        auto teardown = overlays.teardown();
        feature.detach();
        teardown.hideAndDisconnect(&window);
        teardown.destroy();
        require(!parent && !child && !lower, "A dialog or child survived its teardown snapshot");
    }
}
