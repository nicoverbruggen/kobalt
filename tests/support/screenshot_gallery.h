#pragma once
#include "ui/style/theme.h"
#include <QFile>
#include <algorithm>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QDebug>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QSet>

namespace kobalt::test {
inline QString screenshotGroup(const QString &scene)
{
    if (scene.startsWith("international-"))
        return "International books";
    if (scene.startsWith("library-") || scene.startsWith("widget-keyboard"))
        return "Library";
    if (scene == "dictionaries" || scene.startsWith("dictionary-"))
        return "Dictionary";
    if (scene.startsWith("links-") || scene.startsWith("footnotes-")
        || scene.startsWith("tappable-links-"))
        return "Links and footnotes";
    if (scene.startsWith("search"))
        return "Search";
    if (scene.startsWith("kosync-"))
        return "Settings and About";
    if (scene.startsWith("beautifier-"))
        return "Typography";
    if (scene.startsWith("page-turn-") || scene.startsWith("settings") || scene == "about"
        || scene == "acknowledgments" || scene.startsWith("license") || scene.startsWith("update"))
        return "Settings and About";
    if (scene.startsWith("annotation") || scene.startsWith("quick-annotation")
        || scene == "annotating" || scene.startsWith("bookmark")
        || scene.startsWith("pinned-bookmark"))
        return "Bookmarks and annotations";
    if (scene.startsWith("vertical-") || scene.startsWith("mixed-writing-") || scene == "layout"
        || scene.startsWith("margin-preview") || scene.startsWith("header-footer"))
        return "Layout";
    if (scene.startsWith("fonts") || scene.startsWith("text") || scene.startsWith("bionic")
        || scene.startsWith("embedded-"))
        return "Typography";
    if (scene.startsWith("maths"))
        return "Mathematics";
    if (scene.startsWith("stats"))
        return "Statistics";
    return "Reading";
}

// The gallery viewports, in the order of the desktop preview presets 1 to 5.
inline const QStringList &screenshotDevices()
{
    static const QStringList devices{ "six-inch", "seven-inch", "phone", "six-inch-landscape",
                                      "phone-landscape" };
    return devices;
}

// Every viewport has light and dark captures. The e-reader viewports also have
// light captures with 125% interface text, "large". Phone mode supports 100%
// interface text only.
inline QStringList screenshotThemes(const QString &device)
{
    if (device.startsWith("phone"))
        return { "light", "dark" };
    return { "light", "dark", "large" };
}

// Japanese, Korean and Chinese books also have a vertical-writing tour.
inline bool verticalWritingTour(const QString &language)
{
    return QStringList{ "ja", "ko", "zh-Hans", "zh-Hant" }.contains(language);
}

// Only phones in landscape leave out the text presets bar.
inline bool screenshotSceneShown(const QString &screen, const QString &device)
{
    return !(screen.startsWith(QLatin1String("text-presets"))
             && device == QLatin1String("phone-landscape"));
}

// The card title of every gallery scene other than the international books.
// A capture of a scene without a title fails, so this map declares the scenes.
inline QMap<QString, QString> makeScreenshotTitles()
{
    QMap<QString, QString> titles{
        { "about", "About Kobalt" },
        { "updates", "Manage updates" },
        { "updates-trial", "Manage updates during an OTA trial" },
        { "library-about-trial", "About Kobalt during an OTA trial" },
        { "update-channel", "Update channel" },
        { "update-schedule", "Automatic update checks" },
        { "update-current", "Update check: latest version" },
        { "viewport-transition", "Page layout placeholders" },
        { "shutdown-notice", "Shutting down" },
        { "interface-font-limit", "Main typeface: font too large" },
        { "kosync-login-feedback", "Sync sign in: idle" },
        { "kosync-login-feedback-pressed", "Sync sign in: pressed" },
        { "kosync-login-feedback-released", "Sync sign in: released" },
        { "annotation-color-feedback", "Annotation color: idle" },
        { "annotation-color-feedback-pressed", "Annotation color: pressed" },
        { "annotation-color-feedback-released", "Annotation color: released" },
        { "library-option-feedback", "Library checkbox: idle" },
        { "library-option-feedback-pressed", "Library checkbox: pressed" },
        { "library-option-feedback-released", "Library checkbox: released" },
        { "page-turn-animation", "Android page turn animation setting" },
        { "page-turn-sweep", "Android banded sweep: mid-turn" },
        { "light-dark-mode", "Dark-mode shortcut in Light" },
        { "light-brightness-swipe-only", "Light with brightness swipes only" },
        { "android-brightness", "Android screen brightness" },
        { "android-brightness-controls", "Android brightness controls settings" },
        { "android-brightness-system", "Android system settings" },
        { "settings-light-feedback", "Frontlight gesture feedback" },
        { "settings-light-feedback-hidden", "Frontlight gesture feedback disabled" },
        { "light-feedback-hidden", "Frontlight adjustment without feedback" },
        { "brightness-gesture-feedback", "Brightness gesture popup" },
        { "warmth-gesture-feedback", "Warmth gesture popup" },
        { "acknowledgments", "Acknowledgments" },
        { "alice-reading", "Alice in Wonderland" },
        { "annotating", "Annotation mode" },
        { "annotation-actions", "Selection actions" },
        { "annotation-adjust", "Adjust a highlight" },
        { "annotation-edit", "Edit a highlight" },
        { "annotation-export-confirmation", "Confirm annotation export" },
        { "annotation-export-list", "Annotations ready to export" },
        { "annotation-export-menu", "Export annotations" },
        { "annotation-export-pressed", "Export action pressed" },
        { "annotation-export-saved", "Export complete" },
        { "annotation-interaction-choices", "Highlighting choices" },
        { "annotation-note", "Highlight with a note" },
        { "annotation-note-color", "Color of a noted highlight" },
        { "annotation-note-editor", "Write a note" },
        { "annotation-page-end", "Selection at the end of a page" },
        { "annotation-page-extend", "Page-end selection actions" },
        { "annotation-page-extend-vertical", "Page-end selection actions in vertical text" },
        { "annotation-page-continued", "Selection on the next page" },
        { "annotation-page-return", "Previous-page selection actions" },
        { "annotation-page-return-vertical", "Previous-page selection actions in vertical text" },
        { "annotation-saved", "Saved highlight" },
        { "annotation-start", "Start a selection" },
        { "annotations", "Empty annotation list" },
        { "quick-annotation-actions", "Quick annotation selection" },
        { "quick-annotation-empty", "Empty annotation list in Quick mode" },
        { "bionic-reading", "Bold reading" },
        { "bionic-setting", "Bold reading setting" },
        { "bookmark-remove", "Remove a bookmark" },
        { "bookmark-page-add-menu", "Bookmark the current page" },
        { "bookmark-page-remove-menu", "Remove the current page bookmark" },
        { "pinned-bookmark-remove", "Remove a pinned bookmark" },
        { "bookmarked", "Bookmarked page" },
        { "bookmarks", "Saved bookmarks" },
        { "pinned-bookmark-editor", "Choose a bookmark name and icon" },
        { "pinned-bookmark-custom-editor", "Choose a custom bookmark icon" },
        { "pinned-bookmark-custom-errors", "Custom icons that could not be loaded" },
        { "pinned-bookmark-custom-help", "How to add custom bookmark icons" },
        { "pinned-bookmark-custom-shortcut", "Custom bookmark shortcut" },
        { "pinned-bookmark-custom-missing", "Missing custom bookmark icon" },
        { "pinned-bookmark-custom-placeholder", "Missing icon in the bookmark picker" },
        { "pinned-bookmark-edit", "Modify a pinned bookmark" },
        { "pinned-bookmark-icons-page2", "Bookmark icons: page 2" },
        { "pinned-bookmark-icons-page3", "Bookmark icons: page 3" },
        { "pinned-bookmark-icons-page4", "Bookmark icons: page 4" },
        { "pinned-bookmark-name", "Edit the bookmark name" },
        { "pinned-bookmark-list", "Pinned and ordinary bookmarks" },
        { "pinned-bookmark-single", "Single bookmark shortcut" },
        { "pinned-bookmark-background", "Bookmark shortcut over contrasting content" },
        { "pinned-bookmark-eight", "Eight bookmark shortcuts" },
        { "pinned-bookmark-stats-single", "Stats with one bookmark shortcut" },
        { "pinned-bookmark-stats-eight", "Stats with eight pinned bookmarks" },
        { "pinned-bookmark-stats-default", "Bookmark shortcuts with Stats as the default" },
        { "pinned-bookmark-four", "Four bookmark shortcuts" },
        { "pinned-bookmark-actions", "Bookmark actions" },
        { "pinned-bookmark-limit", "Bookmark shortcut limit" },
        { "chapters", "Chapter list" },
        { "chapter-navigation-menu", "Chapter navigation menu" },
        { "printed-page-unavailable", "Chapter menu without printed page numbers" },
        { "printed-page-input", "Go to printed page" },
        { "illustrated-chapters", "Illustrated chapter list" },
        { "chapter-image-preview", "Chapter illustration preview" },
        { "publisher-landmarks", "Publisher landmarks" },
        { "button-controls-settings", "Controls: button mapping entry" },
        { "button-controls-unavailable", "Controls: no supported buttons" },
        { "tap-zones", "Tap zones" },
        { "button-controls", "Button controls: physical buttons" },
        { "button-actions", "Button controls: actions" },
        { "button-controls-none", "Button controls: Do nothing" },
        { "long-press-duration", "Controls: long press duration" },
        { "swipe-controls", "Controls: page navigation entry" },
        { "navigate", "Navigate: reading position and chapter jumps" },
        { "settings-engine-after-nitpicks", "Nitpicks in System settings" },
        { "settings-sleep-and-wake", "Sleep and Power in System settings" },
        { "settings-system-developer", "Developer in System settings" },
        { "settings-nitpicks-sections", "Nitpicks sections" },
        { "settings-keep-footnotes-together", "Keep footnotes together in Nitpicks" },
        { "settings-menu-reading-time", "Reading time in status bar" },
        { "settings-menu-reading-time-choices", "Reading time choices" },
        { "settings-power-entry", "Power Savings in System settings" },
        { "settings-pagination-choices", "Hybrid engine pagination choices" },
        { "settings-disable-warmth-swipes", "Disable warmth swipes in Nitpicks" },
        { "settings-fine-typography", "More text size and line spacing options in Nitpicks" },
        { "settings-menu-swipe", "Open reader menu in Nitpicks" },
        { "settings-swipe-limits-row", "Edge swipe limits in Nitpicks" },
        { "settings-swipe-limits", "Edge swipe limits: brightness and warmth" },
        { "settings-swipe-limits-brightness", "Edge swipe limits: brightness only" },
        { "settings-swipe-limits-keypad", "Edge swipe limits: typing a value" },
        { "settings-swipe-limits-moved", "Edge swipe limits: 1% to 80%" },
        { "settings-menu-swipe-choices", "Open reader menu choices" },
        { "settings-menu-swipe-enabled", "Tap or swipe selected" },
        { "page-navigation", "Page navigation and swipe direction" },
        { "swipe-direction-taps-only", "Swipe direction saved with Taps only" },
        { "settings-chapter-navigation", "Controls: navigation and links" },
        { "chapter-groups-preference", "Collapsible chapters preference" },
        { "chapters-no-collapse", "Chapters: collapsing disabled" },
        { "chapters-boundaries", "Chapters: main text boundaries" },
        { "chapters-groups", "Chapter groups: current chapter expanded" },
        { "chapters-groups-collapsed", "Chapter groups: collapsed" },
        { "cover", "Book cover" },
        { "image-loading", "Loading a cover image" },
        { "image-failed", "Retry a failed cover image" },
        { "image-loading-small", "Loading small images" },
        { "image-failed-small", "Retry small images" },
        { "image-viewer-entry", "Image page: zoom and return actions" },
        { "image-viewer-fit", "Image viewer" },
        { "image-viewer-zoomed", "Image viewer: zoom and pan" },
        { "dictionary-downloading", "Dictionary download in progress" },
        { "dictionary-extracting", "Extracting a dictionary" },
        { "dictionary-indexing", "Indexing a dictionary" },
        { "dictionary-downloaded-definition", "Downloaded dictionary definition" },
        { "dictionaries", "Manage dictionaries" },
        { "dictionary-choices", "Choose a dictionary" },
        { "dictionary-card", "Dictionary lookup" },
        { "dictionary-card-expanded", "Expanded dictionary panel" },
        { "dictionary-card-vertical", "Dictionary lookup in vertical text" },
        { "dictionary-card-expanded-vertical", "Expanded dictionary panel in vertical text" },
        { "dictionary-definition", "Dictionary definition" },
        { "dictionary-highlighted-word", "Word selected in a dictionary definition" },
        { "dictionary-nested-definition", "Nested dictionary definition" },
        { "dictionary-definition-page-2", "Dictionary definition · Page 2" },
        { "dictionary-edit", "Edit a lookup" },
        { "dictionary-font-sizes", "Dictionary and footnote text size" },
        { "dictionary-weight-book-row", "Default dictionary font" },
        { "dictionary-weight-minimum", "UI weight with book thickness +6" },
        { "dictionary-weight-limit", "UI weight with book thickness +12" },
        { "dictionary-weight-sizes", "Size previews with book thickness +6" },
        { "dictionary-weight-book", "Definition with book thickness +6" },
        { "dictionary-weight-custom-row", "Custom dictionary font" },
        { "dictionary-weight-custom", "Definition with UI weight +2" },
        { "dictionary-long-definition", "Long dictionary definition" },
        { "dictionary-no-definition", "No definition found" },
        { "dictionary-ui", "Dictionary and footnote appearance settings" },
        { "text-size-row", "Text size row in Theming" },
        { "text-size-dialog", "Text size dialog" },
        { "softer-dividers", "Softer dividers in Theming" },
        { "dictionary-unavailable", "Dictionary unavailable" },
        { "dictionary-search-options", "Dictionary search options" },
        { "dictionary-web-search-setting", "Web search provider setting" },
        { "dictionary-web-search-providers", "Web search provider choices" },
        { "dictionary-search-action", "Search in book from a definition" },
        { "dictionary-search-results", "Book results for the lookup term" },
        { "dictionary-saved-word", "Lookup saved to My Words" },
        { "dictionary-unsaved-word", "Lookup not saved to My Words" },
        { "dictionary-word-added", "Added to My Words feedback" },
        { "dictionary-word-removed", "Removed from My Words feedback" },
        { "bookmark-added-feedback-preview", "Preview: bookmark added from the menu" },
        { "bookmark-pinned-feedback-preview", "Preview: bookmark pinned from its row menu" },
        { "words", "Words saved from this book" },
        { "words-large-labels", "Words from this book with larger labels" },
        { "word-page", "A saved word in context" },
        { "all-words", "My Words from every book" },
        { "all-words-large-labels", "My Words from every book with larger labels" },
        { "word-other-book", "A saved word from another book" },
        { "embedded-fonts", "Publisher font picker" },
        { "embedded-reading", "Reading with a publisher font" },
        { "exit-during-sync", "Exit while Kobo is syncing" },
        { "finish-book", "Finish reading confirmation" },
        { "fonts", "Font picker" },
        { "fonts-kf-variants", "Font picker with KF variants" },
        { "fonts-kf-default", "Default font with KF variants" },
        { "publisher-font-default", "Publisher Fonts as the default" },
        { "default-font-choices", "Default global font" },
        { "footnotes-card", "Footnote" },
        { "footnotes-card-vertical", "Footnote in vertical text" },
        { "footnotes-detection-settings", "Footnote detection in Controls" },
        { "footnotes-detection-choices", "Footnote detection choices" },
        { "footnotes-long-preview", "Long footnote" },
        { "footnotes-page-2", "Footnote · Page 2" },
        { "footnotes-preview", "Footnote preview" },
        { "footnotes-corpus-citation", "Calculus · Citation reference" },
        { "footnotes-corpus-explanation", "Calculus · Explanatory note" },
        { "footnotes-corpus-equations", "Calculus · Equation note reference" },
        { "footnotes-corpus-cross-reference", "Calculus · Cross-reference note" },
        { "footnotes-corpus-citation-following", "Calculus · Page after citation reference" },
        { "footnotes-corpus-equations-following", "Calculus · Page after equation reference" },
        { "footnotes-prose-french", "War and Peace · French note reference (unlinked)" },
        { "footnotes-prose-french-following",
          "War and Peace · French translation (unlinked note)" },
        { "footnotes-prose-latin", "War and Peace · Latin translation (unlinked note)" },
        { "footnotes-bottom-off", "Page notes off" },
        { "footnotes-bottom-on", "Page notes on" },
        { "footnotes-bottom-settings", "Page notes setting" },
        { "footnotes-bottom-popup", "Page notes popup" },
        { "footnotes-bottom-overflow", "Long page note" },
        { "footnotes-bottom-continuation", "Page note continuation" },
        { "header-footer-fields", "Choose a header or footer field" },
        { "header-footer-slot-options", "Header and footer slot options" },
        { "header-footer", "Headers and footers" },
        { "header-footer-padding", "Header and footer padding" },
        { "header-footer-large", "Headers and footers: enlarged text" },
        { "header-footer-off", "Headers and footers: disabled" },
        { "menu-book-progress", "Reading menu with book progress" },
        { "menu-paired-actions", "Reading menu with Highlight links and Return to page" },
        { "menu-highlight-action", "Reading menu with Highlight links only" },
        { "menu-progress-no-actions", "Reading menu later in the book with no actions" },
        { "menu-minimal", "Minimal reading menu" },
        { "recent-books", "Recent books button" },
        { "recent-books-open", "Recent books" },
        { "recent-books-partial", "Recent books with one title" },
        { "recent-books-empty", "Recent books without previous titles" },
        { "recent-books-remove", "Remove from Recent books" },
        { "layout", "Page layout" },
        { "margin-preview-horizontal", "Horizontal margin preview" },
        { "margin-preview-vertical", "Vertical margin preview" },
        { "beautifier-off", "Recommended book normalization" },
        { "beautifier-rules", "Custom book normalization" },
        { "beautifier-full", "Full book normalization" },
        { "beautifier-settings", "Book normalization in Settings" },
        { "library-book-menu", "Book actions" },
        { "library-settings-boox", "Library BOOX refresh confirmation" },
        { "library-boox-refresh", "Offer BOOX refresh settings" },
        { "library-empty", "Welcome to the library" },
        { "library-folders", "Book folders" },
        { "library-folders-empty", "No book folders" },
        { "library-grid", "All books" },
        { "library-grid-large", "Large covers" },
        { "library-grid-last", "All books · Last page" },
        { "library-grid-new", "Books not yet started" },
        { "library-grid-small", "Small covers" },
        { "library-grid-sort", "Sort the cover grid" },
        { "library-home", "Continue reading" },
        { "library-home-empty", "No books in progress" },
        { "library-list", "Book list" },
        { "library-list-next", "Book list · Next page" },
        { "library-list-series", "Books by series" },
        { "library-resource-options", "Resource folders in Library options" },
        { "library-resource-folders", "Choose Android resource folders" },
        { "library-resource-folders-selected", "Selected Android resource folders" },
        { "pocketbook-menu", "PocketBook Library options" },
        { "pocketbook-integration", "System integration" },
        { "pocketbook-setup", "PocketBook defaults" },
        { "pocketbook-launcher", "PocketBook launcher" },
        { "pocketbook-default-reader", "Finish" },
        { "library-more", "Library options" },
        { "library-transfer-entry", "Transfer books in Library options" },
        { "library-transfer", "Transfer books over Wi-Fi" },
        { "library-settings-entry", "Settings in Library options" },
        { "library-settings", "Settings from the Library" },
        { "library-settings-defaults", "Defaults from the Library" },
        { "library-settings-system", "System from the Library" },
        { "library-settings-sleep", "Sleep designs from the Library" },
        { "library-settings-sync", "Sync from the Library" },
        { "library-about", "About Kobalt from the Library" },
        { "library-acknowledgments", "Acknowledgments from the Library" },
        { "library-license", "License from the Library" },
        { "library-new-book-menu", "New book actions" },
        { "library-opening-error", "Book could not be opened" },
        { "library-database-backup", "Database backup failure in the Library" },
        { "library-storage-failed", "Saved data could not be read" },
        { "library-unavailable-grid", "Book file missing · Covers" },
        { "library-unavailable-list", "Book file missing · List" },
        { "library-pressed", "Pressed book cover" },
        { "library-reading-book-menu", "Reading book actions" },
        { "library-remove-confirmation", "Remove a book" },
        { "library-scanning", "Scanning for books" },
        { "library-search-empty", "No matching books" },
        { "library-search-results", "Matching books" },
        { "library-sort", "Sort the book list" },
        { "license", "License text" },
        { "links-missing-anchor", "Missing passage" },
        { "links-website", "Open a website" },
        { "maths-equations", "Equations" },
        { "maths-reading", "Calculus Made Easy" },
        { "menu", "Reading menu" },
        { "formatting-warning-menu", "Current-page formatting warning in the reading menu" },
        { "formatting-warning", "Current-page formatting warning" },
        { "memory-limit-warning-menu", "Memory limit warning in the reading menu" },
        { "memory-limit-warning", "Memory limit warning" },
        { "menu-return-pressed", "Return button pressed" },
        { "zen-menu", "Reading menu in Zen mode" },
        { "zen-stats", "Reading stats in Zen mode" },
        { "zen-battery", "Zen mode with a low battery" },
        { "zen-chapters", "Chapters in Zen mode" },
        { "zen-settings", "Settings in Zen mode" },
        { "reading", "Reading" },
        { "loading-cover", "Opening a book with its cover" },
        { "loading-cover-reopening", "Reopening a cached book" },
        { "loading-cover-slow", "Opening a book: delayed hint" },
        { "loading-handoff-cover", "Opening in Nickel with the book cover" },
        { "loading-database-backup", "Database backup failure while a book opens" },
        { "import-incomplete", "Beta data could not be imported" },
        { "saved-data-reset", "Reading after a fresh start" },
        { "loading-no-cover", "Opening a book without a cover" },
        { "settings-opening-cover-logo", "System: Kobalt logo while opening" },
        { "loading-logo-splash", "Opening: logo splash" },
        { "loading-slow", "Opening in Nickel after three seconds" },
        { "loading-splash", "Opening with the Kobalt logo" },
        { "loading-splash-reopening", "Reopening with the Kobalt logo" },
        { "save-failed", "Saving failed" },
        { "sleep-save-failed", "Reading time save failed" },
        { "save-retry-failed", "Saving retry failed" },
        { "search", "Search results" },
        { "search-match", "Passage opened from a search result" },
        { "search-return-menu", "Return to search in the reading menu" },
        { "search-restored", "Search results reopened from a passage" },
        { "search-empty", "Search this book" },
        { "search-previous", "Start a new search or return to results" },
        { "search-options", "Search options" },
        { "search-scopes", "Choose search scope" },
        { "search-last-page", "Last search results page" },
        { "search-page-jump", "Jump to a results page" },
        { "search-no-results", "No matching passages" },
        { "settings", "Reader settings" },
        { "settings-search", "Search settings" },
        { "settings-search-results", "Settings search results" },
        { "settings-search-match", "Setting found in Nitpicks" },
        { "settings-controls", "Controls settings" },
        { "settings-reading-menu", "Controls: reading menu" },
        { "settings-menu-style", "Choose the default menu style" },
        { "settings-defaults", "Default settings" },
        { "settings-restore-presets", "Restore default presets" },
        { "settings-restore-book", "Restore book defaults" },
        { "settings-display", "Display settings" },
        { "settings-display-modes", "Display settings with Bold Mode on" },
        { "settings-columns", "Column settings" },
        { "settings-animations-supported", "Page animations on MTK" },
        { "settings-refresh-strength", "Page turn refresh strength" },
        { "settings-animations-uncertain", "Page animations with compatibility warning" },
        { "settings-animations-unsupported", "Page animations unavailable" },
        { "settings-kosync", "Sync settings" },
        { "kosync-choice-forward", "Synced a few pages ahead" },
        { "kosync-choice-backward", "Synced a few pages back" },
        { "kosync-choice-far", "Synced further ahead" },
        { "kosync-manual-toolbar", "Manual sync toolbar" },
        { "kosync-manual-prompt", "Manual sync explanation" },
        { "crosspoint-settings", "CrossPoint annotation sync" },
        { "kosync-server-type", "Sync server type" },
        { "crosspoint-fallback", "Switch to standard KOSync" },
        { "crosspoint-long-note", "CrossPoint note length warning" },
        { "crosspoint-changes", "CrossPoint changes to review" },
        { "crosspoint-review", "Compare CrossPoint notes" },
        { "crosspoint-preview", "Compare long CrossPoint notes" },
        { "crosspoint-reader", "Read full CrossPoint notes" },
        { "crosspoint-conflict", "CrossPoint conflicting edits" },
        { "crosspoint-confirm", "CrossPoint confirmation" },
        { "kosync-dashboard", "Sync dashboard" },
        { "kosync-dashboard-busy", "Sync in progress in Settings" },
        { "kosync-account", "Sync account" },
        { "kosync-headers", "Sync HTTP headers" },
        { "kosync-header-editor", "Masked HTTP header value" },
        { "kosync-login-headers", "HTTP headers at sign-in" },
        { "kosync-cloudflare", "Cloudflare Access headers" },
        { "kosync-add-header", "Add HTTP header" },
        { "kosync-device", "Device and sync options" },
        { "kosync-setup", "Confirm sync settings" },
        { "kosync-later", "Finish sync setup later" },
        { "kosync-manual-settings", "Manual sync settings" },
        { "kosync-logout", "KOSync sign-out confirmation" },
        { "kosync-failure", "Sync failure guidance" },
        { "kosync-no-connection", "Sync without a connection" },
        { "kosync-automatic-off", "Fully manual sync" },
        { "kosync-manual-smart-sync", "Manual with smart sync" },
        { "kosync-automatic", "Automatic sync" },
        { "kosync-schedule", "Automatic sync settings" },
        { "settings-connections-cell", "Wi-Fi and Bluetooth in the Settings header" },
        { "settings-connections-kobo4", "Connections on Kobo 4.x" },
        { "settings-connections-kobo4-busy", "Connections on Kobo 4.x: turning Bluetooth on" },
        { "settings-connections-kobo6", "Connections on Kobo 6.x" },
        { "kosync-matching", "Sync book matching" },
        { "kosync-interval", "Sync while reading" },
        { "kosync-password-masked", "Sync password entry" },
        { "kosync-password-shown", "Sync password revealed" },
        { "kosync-syncing", "Sync in progress" },
        { "kosync-completed", "Sync complete" },
        { "settings-styling", "Styling settings" },
        { "styling-widows", "Widows and orphans preview" },
        { "styling-widows-avoid", "Widows and orphans: avoid both" },
        { "styling-widows-allow", "Widows and orphans: allow both" },
        { "styling-word-spacing", "Word spacing preview" },
        { "styling-justification", "Justification: Basic" },
        { "styling-justification-smart", "Justification: Smart" },
        { "styling-hanging-punctuation", "Hanging punctuation: off" },
        { "styling-hanging-punctuation-on", "Hanging punctuation: on" },
        { "styling-ruled-lines", "Lines below text: off" },
        { "styling-ruled-lines-solid", "Lines below text: solid" },
        { "styling-ruled-lines-dotted", "Lines below text: dotted, dark, full page" },
        { "color-only-menu", "Reader menu with Color Variety tabs" },
        { "theme-styles", "Icon style picker" },
        { "theme-icons", "Icon color picker" },
        { "custom-theme", "Custom theme typefaces" },
        { "sage-library", "Library with Sage colors" },
        { "sepia-library", "Library with Sepia colors" },
        { "sage-zen", "Zen menu with Sage colors" },
        { "sepia-zen", "Zen menu with Sepia colors" },
        { "settings-system", "System settings" },
        { "settings-book-privacy", "Privacy for this book" },
        { "sleep-private", "Private book: asleep" },
        { "power-off-private", "Private book: powered off" },
        { "sleep-private-stock", "Private Kobo fallback: asleep" },
        { "power-off-private-stock", "Private Kobo fallback: powered off" },
        { "sleep-private-page", "Private Reading page: asleep" },
        { "power-off-private-page", "Private Reading page: powered off" },
        { "sleep-private-bookmark", "Private Bookmark: asleep" },
        { "power-off-private-bookmark", "Private Bookmark: powered off" },
        { "sleep-private-card", "Private Card: asleep" },
        { "power-off-private-card", "Private Card: powered off" },
        { "sleep-private-cover", "Private Cover: asleep" },
        { "power-off-private-cover", "Private Cover: powered off" },
        { "sleep-private-seal", "Private Seal: asleep" },
        { "power-off-private-seal", "Private Seal: powered off" },
        { "sleep-private-medallion", "Private Stamp: asleep" },
        { "power-off-private-medallion", "Private Stamp: powered off" },
        { "sleep-private-pill", "Private Pill: asleep" },
        { "power-off-private-pill", "Private Pill: powered off" },
        { "sleep-private-caption", "Private Caption: asleep" },
        { "power-off-private-caption", "Private Caption: powered off" },
        { "sleep-private-widgets", "Private Widgets: asleep" },
        { "power-off-private-widgets", "Private Widgets: powered off" },
        { "sleep-private-night", "Private Night: asleep" },
        { "power-off-private-night", "Private Night: powered off" },
        { "sleep-private-ring", "Private Ring: asleep" },
        { "power-off-private-ring", "Private Ring: powered off" },
        { "sleep-private-framed", "Private Framed: asleep" },
        { "power-off-private-framed", "Private Framed: powered off" },
        { "sleep-private-lines", "Private Lines: asleep" },
        { "power-off-private-lines", "Private Lines: powered off" },
        { "sleep-private-letter", "Private Letter: asleep" },
        { "power-off-private-letter", "Private Letter: powered off" },
        { "sleep-private-overlay", "Private PNG over text: asleep" },
        { "power-off-private-overlay", "Private PNG over text: powered off" },
        { "settings-features", "Hide features" },
        { "settings-features-stats-hidden", "Hide features with Stats hidden" },
        { "settings-standby-confirmation", "Disable reader standby confirmation" },
        { "settings-automatic-opening-confirmation", "Turn off automatic opening confirmation" },
        { "settings-library-visible", "Show Kobalt Library enabled" },
        { "settings-system-grayscale", "Use grayscale across your Kobo" },
        { "settings-grayscale-confirmation", "Use grayscale across your Kobo?" },
        { "settings-debug", "Debug settings" },
        { "settings-power-savings", "Power Savings" },
        { "settings-battery-match", "Battery information search result" },
        { "settings-battery", "Battery information" },
        { "settings-battery-standby", "Standby battery use" },
        { "settings-battery-estimate", "Battery estimate details" },
        { "settings-battery-waiting", "Battery estimates pending" },
        { "settings-battery-partial", "First battery estimate" },
        { "settings-system-boox-row", "BOOX refresh settings" },
        { "settings-system-boox", "BOOX refresh confirmation" },
        { "settings-debug-eviction", "Evict book cache confirmation" },
        { "session-timeout", "New session after sleep" },
        { "sleep-gallery", "Sleep screen gallery" },
        { "sleep-gallery-portrait", "Portrait sleep screens" },
        { "sleep-gallery-rotation", "Sleep rotation enabled" },
        { "sleep-settings", "Sleep screen settings" },
        { "sleep-greeting", "Night greeting" },
        { "sleep-arrange", "Move a sleep screen's status" },
        { "sleep-custom", "Custom lock screen" },
        { "sleep-custom-random-status", "Custom lock screen with random status" },
        { "sleep-gallery-custom-random-status", "Custom gallery preview with random status" },
        { "sleep-wallpaper-help", "Where to add wallpapers" },
        { "sleep-custom-power-off", "Custom lock screen: a different power-off screen" },
        { "settings-progress-percentages", "Progress percentages in Settings" },
        { "settings-secondary-numbers", "Choose secondary page numbers" },
        { "settings-percentage-format", "Choose progress percentage precision" },
        { "reading-decimal-progress", "Reading with decimal progress" },
        { "header-footer-decimal-fields", "Choose a field with decimal progress" },
        { "header-footer-decimal-progress", "Header and footer decimal previews" },
        { "settings-time-remaining-format", "Time remaining format" },
        { "settings-rendering", "Rendering" },
        { "stats", "Reading statistics" },
        { "stats-unmarked-volume", "Stats for a volume without boundaries" },
        { "stats-word-scope", "Choose the scope of Book stats" },
        { "stats-lengths", "Unequal chapter lengths" },
        { "stats-book-paged-first", "War and Peace: wide bars, first page" },
        { "stats-book-paged-next", "War and Peace: wide bars, second page" },
        { "stats-book-paged-last", "War and Peace: wide bars, last page" },
        { "stats-book-compact", "War and Peace: compact graph" },
        { "stats-dense-graph", "Dense chapter graph" },
        { "stats-dense-reading", "Moby Dick" },
        { "stats-activity", "Stats with the Activity row" },
        { "stats-activity-hidden-entry", "Stats with Activity hidden" },
        { "stats-activity-welcome", "Activity welcome" },
        { "stats-activity-overview", "Activity overview" },
        { "stats-activity-calendar", "Activity calendar" },
        { "stats-activity-books", "Activity books" },
        { "stats-activity-copies", "Copies of a book in Activity" },
        { "stats-activity-book", "Activity for another book" },
        { "stats-activity-delete", "Delete a book's activity" },
        { "stats-activity-hidden", "Hidden books" },
        { "stats-activity-open-book", "Activity for the open book" },
        { "stats-activity-records", "Activity records and milestones" },
        { "stats-activity-milestones", "All milestones" },
        { "tappable-links-all", "Direct links and footnotes" },
        { "tappable-links-choices", "Direct link choices" },
        { "tappable-links-footnotes", "Direct footnotes only" },
        { "footnotes-tap-targets", "Footnote tap targets" },
        { "footnotes-circle-pressed", "Pressed footnote circle" },
        { "links-rectangle-pressed", "Pressed link rectangle" },
        { "tappable-links-settings", "Direct link settings" },
        { "text", "Text controls" },
        { "text-sample", "Text controls on the cover" },
        { "text-fine", "Text controls with finer sizes and tighter lines" },
        { "text-tight-lines", "Page with 80% line spacing" },
        { "text-presets", "Text presets" },
        { "text-presets-changed", "Changed text preset" },
        { "text-presets-save", "Save text preset" },
        { "text-presets-all", "All text presets" },
        { "text-presets-actions", "Text preset actions" },
        { "settings-new-book-text", "Text for new books" },
        { "text-size-preview", "Text size preview" },
        { "text-spacing-preview", "Line spacing preview" },
        { "styling-paragraph-publisher", "Publisher paragraph adjustments" },
        { "styling-paragraph-row", "Paragraph adjustments in Settings" },
        { "styling-paragraph-custom", "Custom paragraph spacing" },
        { "styling-paragraph-indent", "Custom paragraph indentation" },
        { "styling-paragraph-gaps", "Paragraph gaps with hatching" },
        { "text-weight-preview", "Text weight preview" },
        { "mixed-writing-vertical", "Vertical chapter with a horizontal table" },
        { "mixed-writing-horizontal",
          "Horizontal chapter with a vertical poem and table headings" },
        { "vertical-center", "Centered page text" },
        { "vertical-choices", "Page spacing choices" },
        { "vertical-choices-center", "Page spacing: center illustration" },
        { "vertical-choices-expand", "Page spacing: expand illustration" },
        { "vertical-columns-center", "Centered text in columns" },
        { "vertical-columns-expand", "Expanded text in columns" },
        { "vertical-columns-off", "Columns without page spacing" },
        { "vertical-expand", "Expanded page text" },
        { "vertical-off", "Page spacing off" },
        { "vertical-scope", "Page spacing scope" },
        { "vertical-scope-protection", "Page spacing: protection gaps only" },
        { "vertical-settings", "Page spacing settings" },
        { "widget-keyboard", "Library search keyboard" },
        { "widget-keyboard-300ppi", "Keyboard at native resolution" },
        { "widget-keyboard-accents", "Keyboard accented letters" },
        { "widget-keyboard-libron-300ppi", "Keyboard with Libron" },
        { "widget-keyboard-mono-300ppi", "Keyboard with interface font" },
        { "widget-keyboard-symbols", "Keyboard symbols" },
        { "widget-keyboard-shift", "Keyboard one-shot Shift" },
        { "widget-keyboard-caps-lock", "Keyboard Caps Lock" },
        { "widget-keyboard-qwertz", "German QWERTZ keyboard" },
        { "widget-keyboard-azerty", "French AZERTY keyboard" },
    };
    return titles;
}

inline const QMap<QString, QString> &screenshotTitles()
{
    static const auto titles = makeScreenshotTitles();
    return titles;
}

inline QString screenshotTitle(const QString &scene, const QJsonObject &book)
{
    if (scene.startsWith("international-")) {
        auto language = book["language_name"].toString();
        if (book["language"] == "zh-Hans")
            language = "Simplified Chinese";
        if (book["language"] == "zh-Hant")
            language = "Traditional Chinese";
        const bool vertical = scene.contains("-vertical-");
        const auto panel = scene.endsWith("-reading") ? "Reading"
                : scene.endsWith("-chapters")         ? "Chapter list"
                                                      : "Font picker";
        return language + " · " + panel + (vertical ? " (vertical)" : "");
    }
    const auto &titles = screenshotTitles();
    if (titles.contains(scene))
        return titles[scene];
    const auto page = QRegularExpression("^(.+)-(\\d+)$").match(scene);
    if (page.hasMatch() && titles.contains(page.captured(1)))
        return titles[page.captured(1)] + " · Page " + page.captured(2);
    return {};
}

inline QPair<QString, int> screenshotIdentity(const QString &scene)
{
    if (scene == "dictionary-definition-page-2")
        return { "dictionary-long-definition", 2 };
    if (scene == "footnotes-page-2")
        return { "footnotes-long-preview", 2 };
    const auto page = QRegularExpression("^(.+)-(\\d+)$").match(scene);
    if (page.hasMatch() && !screenshotTitle(page.captured(1), {}).isEmpty())
        return { page.captured(1), page.captured(2).toInt() };
    return { scene, 1 };
}

// The screens of the full gallery: every titled scene, and the reading, chapter
// list and font picker of each book in the international catalog.
inline QSet<QString> galleryScreens(const QJsonArray &catalog)
{
    QSet<QString> screens;
    const auto &titles = screenshotTitles();
    for (auto it = titles.keyBegin(); it != titles.keyEnd(); ++it)
        screens.insert(screenshotIdentity(*it).first);
    for (const auto &value : catalog) {
        const auto language = value.toObject()["language"].toString();
        for (const bool vertical : { false, true }) {
            if (vertical && !verticalWritingTour(language))
                continue;
            for (const auto *panel : { "reading", "chapters", "fonts" })
                screens.insert("international-" + language + (vertical ? "-vertical-" : "-")
                               + panel);
        }
    }
    return screens;
}

// Lists what the captures lack for the expected screens, or nothing when they
// are complete. Each expected screen needs every viewport and theme, with
// pages numbered from 1 without a gap. Light and dark have the same pages at
// each viewport; 125% text may add pages. A capture of another screen, or of
// a viewport or theme that the gallery does not declare, is also a problem.
// A paged screen that loses its last page in every theme at once still passes
// here; the paging helpers fail an inventory that does not complete its cycle.
inline QStringList screenshotCoverage(const QJsonArray &captures, const QSet<QString> &screens)
{
    QStringList problems;
    QMap<QString, QMap<QString, QSet<int>>> pages;
    for (const auto &value : captures) {
        const auto shot = value.toObject();
        const auto screen = shot["screen"].toString();
        const auto device = shot["device"].toString();
        const auto theme = shot["theme"].toString();
        if (!screens.contains(screen))
            problems.append("Capture of an undeclared screen: " + shot["file"].toString());
        else if (!screenshotDevices().contains(device) || !screenshotThemes(device).contains(theme))
            problems.append("Capture of an undeclared viewport or variant: "
                            + shot["file"].toString());
        else
            pages[screen][device + '/' + theme].insert(shot["capture_page"].toInt());
    }
    QStringList expected(screens.cbegin(), screens.cend());
    expected.sort();
    for (const auto &screen : expected) {
        const auto variants = pages.value(screen);
        for (const auto &device : screenshotDevices()) {
            if (!screenshotSceneShown(screen, device))
                continue;
            const auto themed =
                    variants.value(device + "/light") | variants.value(device + "/dark");
            for (const auto &theme : screenshotThemes(device)) {
                const auto captured = variants.value(device + '/' + theme);
                const auto wanted = theme == "large" ? captured : themed;
                const int last =
                        wanted.isEmpty() ? 1 : *std::max_element(wanted.cbegin(), wanted.cend());
                for (int page = 1; page <= last; ++page)
                    if (!captured.contains(page))
                        problems.append(
                                QString("Missing capture: screen %1, viewport %2, variant %3, page %4")
                                        .arg(screen, device, theme)
                                        .arg(page));
            }
        }
    }
    return problems;
}

inline QByteArray screenshotGallery(const QString &directory, const QJsonArray &captures,
                                    const QJsonObject &manifest)
{
    QFile source(":/screenshot-gallery.html");
    if (!source.open(QIODevice::ReadOnly))
        return {};
    const auto page = QString::fromUtf8(source.readAll());
    const auto escape = [](const QString &value) { return value.toHtmlEscaped(); };
    QMap<QString, QJsonObject> scenes, books;
    QMap<QString, QMap<QString, QSet<int>>> variants;
    QString images;
    for (const auto &value : captures) {
        const auto shot = value.toObject();
        const auto file = shot["file"].toString();
        const auto scene = shot["scene"].toString();
        const auto screen = shot["screen"].toString();
        const int capturePage = shot["capture_page"].toInt();
        const auto device = shot["device"].toString();
        const auto theme = shot["theme"].toString();
        if (QFileInfo(file).fileName() != file || !file.endsWith(".png")
            || QFileInfo(directory + '/' + file).isSymLink()
            || !screenshotDevices().contains(device) || !screenshotThemes(device).contains(theme)
            || shot["capture"] != "screen" || shot["ppi"].toInt() != 300 || screen.isEmpty()
            || capturePage < 1) {
            qCritical() << "Invalid screenshot metadata:" << file;
            return {};
        }
        const auto variant = device + '/' + theme;
        if (variants[screen][variant].contains(capturePage)) {
            qCritical() << "Duplicate screenshot page:" << file;
            return {};
        }
        variants[screen][variant].insert(capturePage);
        scenes[screen] = shot;
        const auto book = shot["book"].toObject();
        const auto title = book["title"].toString();
        if (!title.isEmpty())
            books[title + book["writing_mode"].toString()] = book;
        QFile image(directory + '/' + file);
        if (!image.open(QIODevice::ReadOnly))
            return {};
        const auto bytes = image.readAll();
        const auto checksum = QString::fromLatin1(
                QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        const auto decoded = QImage::fromData(bytes, "PNG");
        if (checksum != shot["sha256"].toString() || decoded.isNull()
            || decoded.width() != shot["width"].toInt()
            || decoded.height() != shot["height"].toInt() || decoded.dotsPerMeterX() != 11811
            || decoded.dotsPerMeterY() != 11811) {
            qCritical().noquote()
                    << "Screenshot bytes, dimensions or density differ from the manifest:" << file;
            return {};
        }
        images +=
                QString("<img data-scene=\"%1\" data-page=\"%9\" data-device=\"%2\" data-theme=\"%3\" data-file=\"%4\" data-sha256=\"%5\" src=\"data:image/png;base64,%6\" width=\"%7\" height=\"%8\" alt=\"\">")
                        .arg(escape(screen), escape(device), escape(theme), escape(file),
                             escape(shot["sha256"].toString()),
                             QString::fromLatin1(bytes.toBase64()),
                             QString::number(shot["width"].toInt()),
                             QString::number(shot["height"].toInt()), QString::number(capturePage));
    }
    // Every screen in the set needs all its variants and pages.
    const auto problems =
            screenshotCoverage(captures, QSet<QString>(scenes.keyBegin(), scenes.keyEnd()));
    for (const auto &problem : problems)
        qCritical().noquote() << problem;
    if (!problems.isEmpty())
        return {};
    QMap<QString, QString> sections;
    for (auto it = scenes.cbegin(); it != scenes.cend(); ++it) {
        const auto shot = it.value();
        const auto book = shot["book"].toObject();
        const auto title = screenshotTitle(it.key(), book);
        if (title.isEmpty()) {
            qCritical().noquote() << "Screenshot has no gallery title:" << it.key();
            return {};
        }
        const auto group = shot["group"].toString();
        const auto subtitle =
                it.key().startsWith("international-") ? book["title"].toString() : QString();
        const auto search =
                (title + ' ' + it.key() + ' ' + group + ' ' + book["title"].toString()).toLower();
        sections[group] +=
                QString("<figure data-group=\"%1\" data-scene=\"%2\" data-title=\"%3\" data-search=\"%4\">"
                        "<button class=\"capture\" type=\"button\" aria-label=\"Inspect %3\"><img loading=\"lazy\" alt=\"%3\"></button>"
                        "<div class=\"caption\"><figcaption>%3<small>%5</small></figcaption><span class=\"tag\"></span></div></figure>")
                        .arg(escape(group), escape(it.key()), escape(title), escape(search),
                             escape(subtitle));
    }
    QString groups, options, credits;
    for (const auto &group :
         QStringList{ "Reading", "International books", "Mathematics", "Typography", "Layout",
                      "Links and footnotes", "Dictionary", "Bookmarks and annotations",
                      "Statistics", "Search", "Settings and About", "Library" }) {
        if (!sections.contains(group))
            continue;
        groups += "<section class=\"group\"><div class=\"group-title\"><h2>" + escape(group)
                + "</h2></div><div class=\"screens\">" + sections[group] + "</div></section>";
        options += "<option value=\"" + escape(group) + "\">" + escape(group) + "</option>";
    }
    for (const auto &book : books) {
        auto title = escape(book["title"].toString());
        const auto source = book["source"].toString();
        if (source.startsWith("https://"))
            title = "<a href=\"" + escape(source) + "\">" + title + "</a>";
        credits += "<p>" + title + " · " + escape(book["author"].toString()) + "<br>"
                + escape(book["rights"].toString()) + " " + escape(book["license"].toString())
                + "</p>";
        for (const auto &chapter : book["chapters"].toArray()) {
            const auto item = chapter.toObject();
            const auto url = item["source"].toString();
            if (url.startsWith("https://"))
                credits += "<p><a href=\"" + escape(url) + "\">" + escape(item["title"].toString())
                        + "</a></p>";
        }
    }
    const QMap<QString, QString> values{
        { "SUITE",
          manifest["suite"] == "light"            ? "Light"
                  : manifest["suite"] == "scenes" ? "Selected scenes"
                  : manifest["suite"] == "cases"  ? "Selected cases"
                                                  : "Full" },
        { "GROUPS", groups },
        { "OPTIONS", options },
        { "IMAGES", images },
        { "COUNT", QString::number(scenes.size()) },
        { "CAPTURES", QString::number(captures.size()) },
        { "BOOKS", credits },
        { "BUILD",
          escape("Source " + manifest["commit"].toString()
                 + (manifest["modified"].toBool() ? " (modified)" : "") + " · Qt "
                 + manifest["qt"].toString() + " · " + manifest["version"].toString()) }
    };
    QString result;
    const QRegularExpression token("@@([A-Z]+)@@");
    auto matches = token.globalMatch(page);
    qsizetype last = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (!values.contains(match.captured(1)))
            return {};
        result += page.mid(last, match.capturedStart() - last) + values[match.captured(1)];
        last = match.capturedEnd();
    }
    return (result + page.mid(last)).toUtf8();
}
} // namespace kobalt::test
