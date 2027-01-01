#include "reading/appearance_settings.h"
#include "support/reading_density.h"
#include "settings/text_presets.h"
#include "storage/reader_storage.h"
#include "support/qt_compat.h"
#include "check.h"
#include <QJsonArray>
#include <QTemporaryDir>

using namespace kobalt;
using namespace kobalt::textpresets;

// Checks text presets: examples, cleanup of damaged lists, matching, density, names and the new-book choice.
int main()
{
    // A profile without a list starts with the shipped examples; Kobalt is the book default.
    const auto shipped = load({});
    require(shipped.size() == 5 && shipped[0].id == "kobalt" && shipped[1].id == "bookish"
                    && shipped[2].id == "modern" && shipped[3].id == "classic",
            "A new profile did not get the example presets");
    for (const auto &preset : shipped)
        require(preset.example, "A shipped preset is not marked as an example");
    require(shipped[0].name == "Kobalt" && shipped[1].name == "Bookish"
                    && shipped[2].name == "Modern" && shipped[3].name == "Classic"
                    && shipped[1].fontFace == "NV Ancizar Serif" && shipped[1].lineSpacing == 140
                    && shipped[2].fontFace == "NV Jost" && shipped[3].fontFace == "NV Garamond"
                    && shipped[1].quarterPoints == 46 && shipped[1].weightSteps == 2
                    && shipped[3].quarterPoints == 46 && shipped[3].weightSteps == 2,
            "The example presets changed their names or fonts");
    require(shipped[0].fontFace == defaultFontFace && shipped[0].quarterPoints == 44
                    && shipped[0].lineSpacing == defaultLineSpacing,
            "Kobalt no longer matches the book defaults");
    auto editorialValues = values(shipped[0]);
    editorialValues["font_face"] = "Amaron";
    require(shipped[4].id == "editorial" && shipped[4].name == "Editorial"
                    && values(shipped[4]) == editorialValues,
            "Editorial must match Kobalt with Amaron");
    // An empty saved list stays empty: deleting every preset is respected.
    QJsonObject empty;
    store(empty, {});
    require(load(empty).isEmpty(), "Deleting every preset brought the examples back");

    // Values round-trip; invalid entries, duplicates and extras are dropped.
    auto preset = shipped[2];
    preset.id = "mine";
    preset.example = false;
    preset.name = "Evening";
    preset.weightSteps = 2;
    QJsonObject preferences;
    store(preferences, { preset });
    require(load(preferences) == QVector<Preset>{ preset }, "A preset did not round-trip");
    auto list = preferences.value(listKey).toArray();
    list.append(qt::object({ { "id", "mine" },
                             { "name", "Twin" },
                             { "font_face", "Libron" },
                             { "half_points", 22 } }));
    list.append(qt::object(
            { { "id", "bad" }, { "name", "" }, { "font_face", "Libron" }, { "half_points", 22 } }));
    list.append(qt::object({ { "id", "tiny" },
                             { "name", "Tiny" },
                             { "font_face", "Libron" },
                             { "half_points", 2 } }));
    list.append(QStringLiteral("not an object"));
    for (int index = 0; index < maximumCount + 2; ++index)
        list.append(qt::object({ { "id", QStringLiteral("x%1").arg(index) },
                                 { "name", QStringLiteral("X %1").arg(index) },
                                 { "font_face", "Libron" },
                                 { "half_points", 22 },
                                 { "text_alignment", "sideways" } }));
    preferences[listKey] = list;
    const auto cleaned = load(preferences);
    require(cleaned.size() == maximumCount && cleaned[0] == preset && cleaned[1].id == "x0"
                    && cleaned[1].alignment == "left",
            "A damaged list was not cleaned to its valid entries");
    auto settings = qt::object({ { listKey, "broken" }, { newBookKey, 7 }, { rowKey, "yes" } });
    clean(settings);
    require(!settings.contains(listKey) && !settings.contains(newBookKey)
                    && !settings.contains(rowKey),
            "Settings cleanup kept invalid preset fields");
    const auto normalized = appearance::cleanPreferences(qt::object({ { listKey, list } }));
    require(load(normalized).size() == maximumCount
                    && normalized.value(listKey).toArray().size() == maximumCount,
            "The settings cleanup did not normalize the preset list");

    // Roboto Flex offers weights up to 1000 and optical sizes up to 144 points.
    auto display = preset;
    display.fontFace = "Roboto Flex";
    display.opticalSize = 144;
    auto heavy = display;
    heavy.id = "heavy";
    heavy.name = "Heavy";
    heavy.fontWeight = 1000;
    heavy.opticalSize = 0;
    QJsonObject displaySettings;
    const QVector<Preset> flex{ display, heavy };
    store(displaySettings, flex);
    clean(displaySettings);
    require(load(displaySettings) == flex,
            "Preset cleanup discarded supported variable font settings");

    // Public betas wrote whole half points and at least 100% line spacing.
    // Their entries load unchanged and are written back byte for byte.
    {
        const auto beta = qt::object({ { "id", "beta" },
                                       { "name", "Beta" },
                                       { "font_face", "Libron" },
                                       { "half_points", 23 },
                                       { "line_spacing", 100 },
                                       { "text_alignment", "left" },
                                       { "hyphenation", "off" },
                                       { "weight_steps", 0 },
                                       { "font_weight", 450 },
                                       { "font_optical_size", 0 } });
        QJsonArray saved{ beta };
        for (const int size : { 12, 22, 96 }) {
            auto entry = beta;
            entry["id"] = QString("beta-%1").arg(size);
            entry["half_points"] = size;
            saved.append(entry);
        }
        auto profile = qt::object({ { listKey, saved } });
        const auto loaded = load(profile);
        require(loaded.size() == 4 && loaded[0].quarterPoints == 46 && loaded[0].lineSpacing == 100
                        && loaded[1].quarterPoints == 24 && loaded[2].quarterPoints == 44
                        && loaded[3].quarterPoints == 192,
                "A preset from a public beta changed its text");
        clean(profile);
        require(profile.value(listKey).toArray() == saved,
                "Cleaning rewrote a preset from a public beta");

        // A quarter point keeps a whole half_points, which older builds need.
        auto fine = loaded[0];
        fine.quarterPoints = 35;
        fine.lineSpacing = 90;
        store(profile, { fine });
        auto entry = profile.value(listKey).toArray().first().toObject();
        require(entry.value("half_points") == QJsonValue(17)
                        && entry.value("extra_quarter_point") == QJsonValue(true)
                        && entry.value("line_spacing") == QJsonValue(90),
                "A fine text size was not stored as a half point and a quarter");
        clean(profile);
        require(load(profile) == QVector<Preset>{ fine } && sizeLabel(35).contains("8.75")
                        && suggestedName({}, fine) == "Libron 8.75",
                "A fine text size did not round-trip");

        const auto reload = [&](const char *key, const QJsonValue &value) {
            auto changed = entry;
            changed[key] = value;
            return load(qt::object({ { listKey, QJsonArray{ changed } } }));
        };
        for (const auto &invalid :
             { QJsonValue(false), QJsonValue(1), QJsonValue("true"), QJsonValue() })
            require(reload("extra_quarter_point", invalid).value(0).quarterPoints == 34,
                    "An invalid quarter point changed the size");
        require(reload("half_points", 96).value(0).quarterPoints == 192,
                "A quarter point went past the largest size");
        for (const auto &invalid : { QJsonValue(17.5), QJsonValue(11), QJsonValue(97) })
            require(reload("half_points", invalid).isEmpty(), "An invalid size was kept");
        for (const int spacing : { 80, 99, 100, 300 })
            require(reload("line_spacing", spacing).value(0).lineSpacing == spacing,
                    "A valid line spacing was replaced");
        for (const auto &invalid :
             { QJsonValue(79), QJsonValue(301), QJsonValue(90.5), QJsonValue("90") })
            require(reload("line_spacing", invalid).value(0).lineSpacing == defaultLineSpacing,
                    "An invalid line spacing was kept");
    }

    // Check the on-disk list before the user edits another preset.
    {
        QTemporaryDir dir;
        require(dir.isValid(), "Create the isolated preset profile");
        const auto path = dir.filePath("reader-settings.json");
        auto raw = list;
        auto first = raw.first().toObject();
        first["font_face"] = "Uninstalled Typeface From Another Device";
        raw[0] = first;
        require(storage::writeJson(path, qt::object({ { listKey, raw } })), "Write raw presets");
        auto prefs = storage::readPreferences(path).object;
        require(storage::readJson(path).value(listKey).toArray().size() == maximumCount,
                "Reading preferences did not persist the cleaned list");
        auto edited = load(prefs);
        require(edited.size() == maximumCount, "Read the supported presets");
        edited[1].name = "Renamed";
        store(prefs, edited);
        require(storage::writePreferences(path, prefs), "Write the renamed preset");
        const auto saved = storage::readJson(path).value(listKey).toArray();
        require(saved.size() == maximumCount && saved.first().toObject() == first
                        && saved[1].toObject().value("name") == "Renamed",
                "Unexpected persisted font, preset count or rename");
    }

    // A state matches a preset when every value agrees, in any density.
    const auto previousPpi = readingPpi.load();
    auto large = shipped[2];
    large.id = "large";
    large.quarterPoints = 60;
    for (const int ppi : { 300, 212, 450 }) {
        readingPpi = ppi;
        auto state = values(large);
        state["margin_pixels"] = 99;
        require(matches(large, state) && !matches(shipped[2], state),
                "A preset did not match its own values");
        require(capture(state).quarterPoints == 60, "The size changed with screen density");
        state["line_spacing"] = 141;
        require(!matches(large, state), "A changed line spacing still matched");
    }
    for (const int density : { 100, 120, 143, 144, 167, 212, 300, 600 }) {
        readingPpi = density;
        for (int size = minimumQuarterPoints; size <= maximumQuarterPoints; ++size) {
            large.quarterPoints = size;
            auto state = values(large);
            require(matches(large, state),
                    "The preset missed its applied size after pixel rounding");
            state["font_pixels"] = quarterPointPixels(size) + readingPixels(4);
            if (size < maximumQuarterPoints)
                require(!matches(large, state), "A visibly larger size still matched the preset");
        }
    }
    readingPpi = previousPpi;

    // Ids and names stay unique.
    // Ids are never reused, so a book that applied a deleted preset does not
    // follow a new one.
    auto growing = shipped;
    for (int i = 0; i < 3; ++i) {
        auto added = shipped[0];
        added.id = newId(growing);
        require(!find(growing, added.id), "A new id was not free");
        growing.append(added);
    }
    const auto deleted = growing.takeLast().id;
    require(newId(growing) != deleted, "The id of a deleted preset was reused");
    auto named = shipped;
    named[0].name = "Libron 11";
    require(suggestedName(named, shipped[0]) == "Libron 11 (2)",
            "A suggested name repeated an existing one");
    require(suggestedName(shipped, shipped[2]) == "Jost 11", "A suggested name kept the NV prefix");
    require(nameTaken(shipped, "  kobalt ") && !nameTaken(shipped, "Kobalt", "kobalt"),
            "Names were not compared without case and spaces");

    // Publisher Fonts is an empty face. It saves, loads and gets a name.
    auto publisher = capture(qt::object({ { "font_face", "" } }));
    require(publisher.fontFace.isEmpty(), "Publisher Fonts was not captured");
    publisher.id = "publisher";
    publisher.name = suggestedName(shipped, publisher);
    require(!publisher.name.startsWith(' ') && publisher.name.size() > 3,
            "Publisher Fonts got no suggested name");
    QJsonObject withPublisher;
    store(withPublisher, { publisher });
    const auto reloaded = load(withPublisher);
    require(reloaded.size() == 1 && reloaded[0].fontFace.isEmpty() && reloaded[0] == publisher,
            "A preset with Publisher Fonts was dropped");
    auto missingFace = withPublisher.value(listKey).toArray();
    auto entry = missingFace[0].toObject();
    entry.remove("font_face");
    missingFace[0] = entry;
    withPublisher[listKey] = missingFace;
    require(load(withPublisher).isEmpty(), "A preset without a face was kept");

    // The new-book choice: a preset, the last book, or the book defaults.
    require(newBookChoice({}) == "last", "New books no longer follow the last book by default");
    require(newBookChoice(qt::object({ { appearance::inheritTextLayoutKey, false } })) == "book",
            "The old inheritance setting was not honoured");
    auto choosing = qt::object({ { newBookKey, "modern" } });
    require(newBookChoice(choosing) == "modern", "A preset was not kept for new books");
    const auto defaults = appearance::bookDefaults(choosing);
    require(defaults.value("font_face").toString() == "NV Jost"
                    && defaults.value("font_pixels").toInt() == quarterPointPixels(44)
                    && defaults.value("line_spacing").toInt() == defaultLineSpacing,
            "New books did not start with the chosen preset");
    choosing[newBookKey] = "deleted";
    require(newBookChoice(choosing) == "last", "A deleted preset was still used for new books");

    // Restoring the examples brings back deleted ones and undoes changes to
    // them. The user's own presets stay first, in their saved order.
    Preset mine = shipped[0];
    mine.id = "preset-mine";
    mine.name = "Mine";
    mine.example = false;
    Preset changedClassic = shipped[3];
    changedClassic.name = "Evening";
    changedClassic.quarterPoints = 60;
    const auto restored = restoreExamples({ mine, changedClassic });
    require(restored.mid(1) == shipped && restored[0] == mine,
            "Restoring did not keep the user's presets before the examples");
    // Old lists keep their custom order, ahead of the bundled examples.
    auto newer = mine;
    newer.id = "preset-newer";
    newer.name = "Newer";
    QJsonObject ordered;
    auto updatedExample = shipped[0];
    updatedExample.example = false;
    store(ordered, { updatedExample, newer, shipped[1], mine });
    const QVector<Preset> expected{ newer, mine, updatedExample, shipped[1] };
    require(load(ordered) == expected, "Loading did not group custom presets first");
    clean(ordered);
    require(load(ordered) == expected, "Settings cleanup changed the custom order");
    require(restoreExamples(expected) == QVector<Preset>({ newer, mine }) + shipped,
            "Restoring examples changed the custom order");

    // After Classic was deleted, the reader reused its name for their own text.
    mine.name = "classic";
    newer.name = "Classic (2)";
    auto profile = qt::object({ { newBookKey, mine.id } });
    store(profile, { newer, mine });
    auto examplesWithSuffix = shipped;
    examplesWithSuffix[3].name = "Classic (3)";
    for (int pass = 0; pass < 2; ++pass) {
        store(profile, restoreExamples(load(profile)));
        require(load(profile) == QVector<Preset>({ newer, mine }) + examplesWithSuffix,
                "Restoring examples reused a name or changed a custom preset");
        require(newBookChoice(profile) == mine.id, "Restoring changed the new-book preset");
    }

    // The user's presets are never dropped: only the examples that fit return.
    QVector<Preset> own;
    for (int index = 0; index < maximumCount - 1; ++index) {
        auto preset = mine;
        preset.id = newId(own);
        preset.name = QString("Mine %1").arg(index);
        own.append(preset);
    }
    const auto full = restoreExamples(own);
    require(full.size() == maximumCount && full.last() == shipped[0]
                    && full.mid(0, own.size()) == own,
            "Restoring dropped a user's preset or went past the limit");
    own.append(mine);
    require(restoreExamples(own) == own, "Restoring a full list changed it");
    return 0;
}
