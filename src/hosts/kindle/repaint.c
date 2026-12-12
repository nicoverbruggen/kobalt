#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

/* Load the firmware's GTK 2 only on Kindles that lack xrefresh. */
#define LOAD(name)                              \
    do {                                        \
        name = dlsym(gtk, #name);               \
        if (!name) {                            \
            fprintf(stderr, "%s\n", dlerror()); \
            return 1;                           \
        }                                       \
    } while (0)

int main(int argc, char **argv)
{
    const int check = argc == 2 && strcmp(argv[1], "--check") == 0;
    if (argc != 1 && !check)
        return 2;
    void *gtk = dlopen("libgtk-x11-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!gtk) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    int (*gtk_init_check)(int *, char ***);
    void *(*gtk_window_new)(int);
    void (*gtk_window_move)(void *, int, int);
    void (*gtk_window_set_default_size)(void *, int, int);
    int (*gdk_screen_width)(void);
    int (*gdk_screen_height)(void);
    void (*gtk_widget_show)(void *);
    void (*gtk_widget_destroy)(void *);
    void (*gdk_display_sync)(void *);
    void *(*gdk_display_get_default)(void);
    LOAD(gtk_init_check);
    LOAD(gtk_window_new);
    LOAD(gtk_window_move);
    LOAD(gtk_window_set_default_size);
    LOAD(gdk_screen_width);
    LOAD(gdk_screen_height);
    LOAD(gtk_widget_show);
    LOAD(gtk_widget_destroy);
    LOAD(gdk_display_sync);
    LOAD(gdk_display_get_default);
    if (!gtk_init_check(NULL, NULL))
        return 1;
    if (check)
        return 0;

    /* A GTK_WINDOW_POPUP is exempt from stock window placement. Removing
       it exposes the stock windows even if the foreground never changed. */
    enum { GTK_WINDOW_POPUP = 1 };

    void *popup = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_move(popup, 0, 0);
    gtk_window_set_default_size(popup, gdk_screen_width(), gdk_screen_height());
    gtk_widget_show(popup);
    void *display = gdk_display_get_default();
    gdk_display_sync(display);
    gtk_widget_destroy(popup);
    gdk_display_sync(display);
    return 0;
}
