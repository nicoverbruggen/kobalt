#include "screen_route.h"
#include "window.h"
#include <QAbstractButton>
#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QMouseEvent>

namespace kobalt::desktop {
namespace {
void follow(QWidget *root, QStringList steps)
{
    auto *timer = new QTimer(root);
    QElapsedTimer elapsed;
    elapsed.start();
    QObject::connect(timer, &QTimer::timeout, root, [timer, root, steps, elapsed]() mutable {
        const auto name = steps.first();
        auto matches = root->findChildren<QWidget *>(name);
        if (root->objectName() == name)
            matches.prepend(root);
        for (auto *widget : matches) {
            if (!widget->isVisible() || (steps.size() > 1 && !widget->isEnabled()))
                continue;
            if (steps.size() == 1) {
                timer->stop();
                timer->deleteLater();
                qInfo().noquote() << "Opened screen:" << name;
                return;
            }
            steps.removeFirst();
            elapsed.restart();
            if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
                button->click();
            } else {
                QPointer<QWidget> target(widget);
                const auto point = widget->rect().center();
                const auto global = widget->mapToGlobal(point);
                QMouseEvent press(QEvent::MouseButtonPress, point, global, Qt::LeftButton,
                                  Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(widget, &press);
                if (target) {
                    QMouseEvent release(QEvent::MouseButtonRelease, point, global, Qt::LeftButton,
                                        Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(target, &release);
                }
            }
            return;
        }
        if (elapsed.hasExpired(10000)) {
            timer->stop();
            qCritical().noquote() << "Could not reach screen widget:" << name;
            QCoreApplication::exit(2);
        }
    });
    timer->start(50);
}
} // namespace

void openScreen(Window &window, QStringList route, const QString &book)
{
    if (route.takeFirst() == "library") {
        follow(window.libraryWidget(), route);
        return;
    }
    const auto failure = QObject::connect(
            &window, &Window::bookFailed, &window,
            [](const QString &error) {
                qCritical().noquote() << "Could not open screen route book:" << error;
                QCoreApplication::exit(2);
            },
            Qt::SingleShotConnection);
    QObject::connect(
            &window, &Window::bookOpened, &window,
            [&window, route, failure] {
                QObject::disconnect(failure);
                follow(window.readerWindow(), route);
            },
            Qt::SingleShotConnection);
    QTimer::singleShot(0, &window, [&window, book] {
        window.openBook(book.isEmpty() ? QStringLiteral(KOBALT_PREVIEW_BOOK) : book);
    });
}
} // namespace kobalt::desktop
