#pragma once
#include <QPointer>
#include <QSize>
#include <QWidget>

// Nickel's base class for the controller of a view in its view stack, as
// firmware 4 and 6 lay it out: a vtable pointer, then the view. Nickel shows
// every screen in its stack, its reader included, as the view of a controller.
// See doc/nickel-views.md.
//
// Everything is defined here, so that no virtual function is the key function:
// firmware 6 does not export this class's vtable or typeinfo, and a plugin
// that references them does not load. libstdc++ compares typeinfo by name, so
// Nickel's dynamic_cast still recognizes a subclass. Nickel's constructor
// only sets the vtable pointer and clears the view, on firmware 4 and 6, so
// the default constructor matches it. The order of the functions is Nickel's
// vtable order.
class AbstractController
{
public:
    AbstractController() = default;

    virtual ~AbstractController() { }

    virtual QSize size() { return QSize(-1, -1); }

    virtual void viewWillAppear() { }

    virtual void viewWillDisappear() { }

    virtual void viewWillBeDestroyed() { }

    virtual int allowedOrientations() const { return 5; }

    // 0 hides Nickel's nav footer.
    virtual int navSection() const { return 0; }

    // Nickel calls this when it first needs the view. It must set view.
    virtual void loadView() = 0;

protected:
    QPointer<QWidget> view;
};

static_assert(sizeof(void *) != 4 || sizeof(AbstractController) == 12,
              "Nickel's AbstractController is 12 bytes on ARM");
