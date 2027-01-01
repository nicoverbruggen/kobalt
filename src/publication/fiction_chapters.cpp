#include "fiction_chapters.h"
#include "document_cache_limits.h"
#include "local_resources.h"
#include "image_policy.h"
#include "whole_book_memory.h"
#include "support/main_thread.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QTemporaryFile>
#include <QtEndian>
#include <array>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

namespace kobalt {
namespace {
QByteArray escaped(const QString &text)
{
    return text.toHtmlEscaped().toUtf8();
}

QByteArray key(const QString &id)
{
    return "a" + QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
}

QByteArray number(int index)
{
    return QByteArray::number(index).rightJustified(6, '0');
}

QByteArray page(int index)
{
    return "p" + number(index) + ".xhtml";
}

constexpr int maxSpineItems = 4096;
// Reconvert older chapters without table spans and inline position mappings.
constexpr auto providerKey = "fb2:chapters:4";
// Bump independently of layout policy when the on-disk directory changes.
constexpr auto directoryVersion = "FB2-directory-7";

// XPointer sibling numbers are per tag. A paragraph can split inside
// direct text but never while one of its inline elements is open.
constexpr const char *inlineSteps[] = { "text()", "emphasis", "strong", "strikethrough",
                                        "style",  "sub",      "sup",    "code",
                                        "a",      "image" };
constexpr auto inlineStepCount = sizeof(inlineSteps) / sizeof(inlineSteps[0]);
using Siblings = std::array<qint32, inlineStepCount>;

int inlineStep(const QString &tag)
{
    for (size_t i = 0; i < inlineStepCount; ++i)
        if (tag == QLatin1String(inlineSteps[i]))
            return int(i);
    return -1;
}

// LVXMLParser::ReadText emits a DOM text node at 8192 Unicode characters,
// preferring the last word boundary. Offsets in those nodes count collapsed
// XML whitespace. The converted paragraph restarts this scan at each split.
struct TextNodes
{
    int used = 0, lastBreak = 0;
    int offset = 0, breakOffset = 0;
    bool space = false;

    // Return the normalized length of a completed node, or -1 within a node.
    int append(QChar c, int serialized)
    {
        if (c.isLowSurrogate())
            return -1;
        int completed = -1;
        if (used + serialized > 8192) {
            completed = lastBreak ? breakOffset : offset;
            used = lastBreak ? used - lastBreak : 0;
            offset -= completed;
            lastBreak = 0;
            if (!used)
                space = false;
        }
        used += serialized;
        const bool boundary = c == ' ' || c == '\n' || c == '\r';
        const bool whitespace = boundary || c == '\t';
        if (!whitespace || !space)
            ++offset;
        space = whitespace;
        if (boundary) {
            lastBreak = used;
            breakOffset = offset;
        }
        return completed;
    }
};

// Keep a descriptor through the last reader/preview lease even when the
// cache evicts the underlying file while the book is open.
struct Store final : native::PublicationEndpoint
{
    struct File
    {
        // One entry per continuation, independent of the number of paragraphs.
        struct Range
        {
            int first, item, offset;
            // One-based heading, blockquote or poem div. Direct paragraphs use zero.
            qint32 container = 0, stanza = 0;
            Siblings skipped{};
            qint32 firstRunPrefix = -1;
            QVector<qint32> original{}, converted{};

            struct Run
            {
                qint32 paragraph, preceding;
                QVector<qint32> original, converted;
            };

            QVector<Run> runs{};

            // A direct text run can end at an inline element or a chapter
            // split. Apply each change in order, including its effect on
            // the sibling numbers of later text nodes in this paragraph.
            void mapRuns(int paragraph, QString &suffix) const
            {
                if (!suffix.startsWith("/text()["))
                    return;
                for (const auto &run : runs) {
                    if (run.paragraph != paragraph)
                        continue;
                    Range prefix{ first, item, 0 };
                    prefix.skipped[0] = run.preceding;
                    prefix.original = run.original;
                    prefix.converted = run.converted;
                    if (!prefix.localize(suffix, run.preceding))
                        break;
                }
            }

            bool localize(QString &suffix, int preceding = 0) const
            {
                const int start = suffix.indexOf('[');
                const int end = suffix.indexOf(']');
                if (start < 2 || end <= start)
                    return false;
                const int step = inlineStep(suffix.mid(1, start - 1));
                if (step < 0)
                    return false;
                const int index = suffix.mid(start + 1, end - start - 1).toInt();
                // Older callers also address the first text run by one
                // paragraph-wide offset, even when it spans several nodes.
                const bool absolute = !step && index == 1 && firstRunPrefix >= 0;
                if (!absolute && index <= skipped[step])
                    return false;
                int local = absolute ? 1 : index - skipped[step];
                if (!step && local <= original.size() + 1) {
                    if (suffix.mid(end + 1, 1) != ".")
                        return false;
                    bool valid = false;
                    qint64 character = suffix.mid(end + 2).toInt(&valid);
                    if (!valid || character < 0)
                        return false;
                    for (int i = 0; i < local - 1; ++i)
                        character += original[i];
                    if (absolute)
                        character -= firstRunPrefix;
                    character -= offset;
                    if (character < 0)
                        return false;
                    local = 1;
                    for (auto length : converted) {
                        if (character < length)
                            break;
                        character -= length;
                        ++local;
                    }
                    suffix = QString("/text()[%1].%2").arg(preceding + local).arg(character);
                } else {
                    if (!step)
                        local += converted.size() - original.size();
                    suffix.replace(start + 1, end - start - 1, QString::number(preceding + local));
                }
                return true;
            }
        };

        QHash<QByteArray, QVector<Range>> paragraphs;

        QString mapPosition(const QString &position) const
        {
            if (!position.startsWith(QLatin1String("/FictionBook[1]/")))
                return position;
            int start = position.indexOf("/p[");
            if (start < 0)
                start = position.indexOf("/v[");
            const int end = position.indexOf(']', start + 3);
            if (start < 0 || end < 0)
                return position;
            const auto part = paragraphs.constFind(key(position.left(start)));
            if (part == paragraphs.constEnd())
                return position;
            const int paragraph = position.mid(start + 3, end - start - 3).toInt();
            for (int i = part->size() - 1; i >= 0; --i) {
                const auto &range = part->at(i);
                if (paragraph < range.first)
                    continue;
                auto suffix = position.mid(end + 1);
                if (range.offset >= 0 && paragraph == range.first && !range.localize(suffix))
                    continue;
                range.mapRuns(paragraph, suffix);
                // Keep inline steps in sync with the XHTML emitted by element().
                suffix.replace("/emphasis[", "/em[");
                suffix.replace("/strikethrough[", "/s[");
                suffix.replace("/style[", "/span[");
                const auto body = QString("/body[1]/DocFragment[%1]/body[1]/")
                                          .arg(range.item + 1 + entries.contains("cover.xhtml"));
                if (range.stanza)
                    return body
                            + QString("div[%1]/div[%2]/p[%3]")
                                      .arg(range.container)
                                      .arg(range.stanza)
                                      .arg(paragraph)
                            + suffix;
                if (range.container) {
                    const auto path = position.left(start).contains("/title[")
                            ? QString("h2[%1]/span[%2]")
                            : QString("blockquote[%1]/p[%2]");
                    return body + path.arg(range.container).arg(paragraph) + suffix;
                }
                return body + QString("p[%1]").arg(paragraph - range.first + 1) + suffix;
            }
            return position;
        }

        int fd = -1;

        ~File()
        {
            if (fd >= 0)
                ::close(fd);
        }

        QMap<QString, QPair<qint64, qint64>> entries;
    };

    std::shared_ptr<File> file = std::make_shared<File>();
    qint64 end = 0;
    QMap<QString, qint64> sizes;

    QString staging;
    Store() = default;

    void discardStaging()
    {
        if (!staging.isEmpty()) {
            QFile::remove(staging);
            staging.clear();
        }
    }

    ~Store() override { discardStaging(); }

    explicit Store(const BookRequest &request)
    {
        mainthread::blocking("FictionBook chapter storage");
        const auto &directory = request.cacheDirectory;
        QDir dir(directory.isEmpty() ? QDir::tempPath() : directory);
        const bool available =
                !directory.isEmpty() && !QFileInfo(directory).isSymLink() && dir.mkpath(".");
        if (available && request.chapterCache) {
            const auto path = directory + chapterStagingSuffix;
            QFile::remove(path);
            file->fd = ::open(QFile::encodeName(path).constData(),
                              O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (file->fd >= 0)
                staging = path;
        }
        if (file->fd < 0) {
            QTemporaryFile temp(dir.filePath("fiction-XXXXXX"));
            QTemporaryFile fallback;
            if (available && temp.open())
                file->fd = fcntl(temp.handle(), F_DUPFD_CLOEXEC, 0);
            else if (fallback.open())
                file->fd = fcntl(fallback.handle(), F_DUPFD_CLOEXEC, 0);
        }
    }

    void describe(BookInspection &inspection, const QByteArray &fingerprint) const
    {
        inspection.providerCacheKey = providerKey;
        inspection.publication = Publication::chapters(sizes, fingerprint);
    }

    QByteArray checksum(const BookRequest &request, const QByteArray &digest) const
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(QByteArray(directoryVersion) + digest);
        QByteArray block(ResourceCache::blockBytes, '\0');
        for (qint64 offset = 0; offset < end;) {
            if (request.lease && request.lease->revoked())
                return {};
            const auto n = qMin<qint64>(end - offset, block.size());
            if (pread(file->fd, block.data(), n, offset) != n)
                return {};
            block.resize(int(n));
            hash.addData(block);
            offset += n;
        }
        return hash.result();
    }

    // The trailer covers the generated bytes, resource offsets and legacy
    // paragraph positions. No reading data is stored here.
    void publish(const BookRequest &request, const QByteArray &fingerprint)
    {
        if (staging.isEmpty() || end > documentCacheBytes)
            return;
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out << quint32(sizes.size());
        for (auto it = file->entries.cbegin(); it != file->entries.cend(); ++it) {
            const auto name = it.key().toLatin1();
            out << quint8(name.size());
            out.writeRawData(name.constData(), int(name.size()));
            out << it.value().first << it.value().second;
        }
        for (auto it = file->paragraphs.cbegin(); it != file->paragraphs.cend(); ++it)
            for (const auto &range : it.value()) {
                out.writeRawData(it.key().constData(), 65);
                out << qint32(range.first) << qint32(range.item) << qint32(range.offset)
                    << range.container << range.stanza;
                if (range.offset >= 0) {
                    for (auto count : range.skipped)
                        out << count;
                    out << range.firstRunPrefix << range.original << range.converted;
                }
                out << quint32(range.runs.size());
                for (const auto &run : range.runs)
                    out << run.paragraph << run.preceding << run.original << run.converted;
            }
        out << quint32(bytes.size());
        if (out.status() != QDataStream::Ok || end + bytes.size() + 32 > documentCacheBytes
            || !write(bytes))
            return;
        const auto digest = providerCacheDigest(fingerprint, providerKey);
        const auto sum = checksum(request, digest);
        if (sum.isEmpty() || !write(sum) || (request.lease && request.lease->revoked()))
            return;
        if (!request.chapterCache(request.cacheDirectory, digest, staging, end).isEmpty())
            staging.clear();
    }

    bool load(const BookRequest &request, const QByteArray &fingerprint)
    {
        const auto digest = providerCacheDigest(fingerprint, providerKey);
        const auto path = request.chapterCache(request.cacheDirectory, digest, {}, 0);
        if (path.isEmpty())
            return false;
        mainthread::blocking("FictionBook chapter cache");
        file->fd = ::open(QFile::encodeName(path).constData(),
                          O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        struct stat info{};
        if (file->fd < 0 || fstat(file->fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 40
            || info.st_size > documentCacheBytes)
            return false;
        end = info.st_size - 32;
        QByteArray trailer(36, '\0');
        if (pread(file->fd, trailer.data(), 36, end - 4) != 36
            || checksum(request, digest) != trailer.mid(4))
            return false;
        const auto length =
                qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(trailer.constData()));
        // Bound the resource directory and continuation data together.
        if (length > 2 * 1024 * 1024 || length > end - 4)
            return false;
        end -= length + 4;
        QByteArray bytes(int(length), '\0');
        if (pread(file->fd, bytes.data(), length, end) != int(length))
            return false;
        QDataStream in(bytes);
        quint32 count = 0;
        in >> count;
        if (count > 8192)
            return false;
        const auto limit = qMin(documentByteBudget(), ResourceCache::budgetBytes);
        for (quint32 i = 0; i < count; ++i) {
            quint8 n = 0;
            in >> n;
            QByteArray name(n, '\0');
            if (!n || in.readRawData(name.data(), n) != n)
                return false;
            qint64 offset = 0, size = 0;
            in >> offset >> size;
            if (offset < 0 || size < 0 || size > limit || offset > end - size)
                return false;
            const auto resource = QString::fromLatin1(name);
            sizes.insert(resource, size);
            file->entries.insert(resource, { offset, size });
        }
        const auto readNodes = [&](QVector<qint32> &nodes) {
            quint32 n = 0;
            in >> n;
            if (n > 8192)
                return false;
            while (n--) {
                qint32 length = 0;
                in >> length;
                if (length <= 0 || length > 8192)
                    return false;
                nodes.append(length);
            }
            return true;
        };
        while (!in.atEnd()) {
            QByteArray section(65, '\0');
            if (in.readRawData(section.data(), 65) != 65)
                return false;
            qint32 first = 0, item = 0, offset = 0;
            in >> first >> item >> offset;
            if (first < 1 || item < 0 || item >= maxSpineItems || offset < -1)
                return false;
            File::Range range{ first, item, offset };
            in >> range.container >> range.stanza;
            if (range.container < 0 || range.stanza < 0 || (range.stanza && !range.container))
                return false;
            if (offset >= 0) {
                for (auto &skipped : range.skipped) {
                    in >> skipped;
                    if (skipped < 0)
                        return false;
                }
                in >> range.firstRunPrefix;
                if (!readNodes(range.original) || !readNodes(range.converted))
                    return false;
            }
            quint32 runs = 0;
            in >> runs;
            if (runs > 8192)
                return false;
            while (runs--) {
                File::Range::Run run{};
                in >> run.paragraph >> run.preceding;
                if (run.paragraph < first || run.preceding < 0 || run.preceding > 262144
                    || !readNodes(run.original) || !readNodes(run.converted))
                    return false;
                range.runs.append(std::move(run));
            }
            file->paragraphs[section].append(range);
        }
        return in.status() == QDataStream::Ok && sizes.size() == int(count)
                && sizes.contains("book.opf") && sizes.contains("p000000.xhtml");
    }

    bool write(const QByteArray &bytes)
    {
        mainthread::blocking("FictionBook chapter write");
        if (file->fd < 0 || end + bytes.size() > 1024LL * 1024 * 1024)
            return false;
        if (::write(file->fd, bytes.constData(), bytes.size()) != bytes.size())
            return false;
        end += bytes.size();
        if (end > documentCacheBytes)
            discardStaging();
        return true;
    }

    bool add(const QByteArray &name, const QByteArray &bytes)
    {
        auto path = QString::fromLatin1(name);
        if (sizes.contains(path) || sizes.size() >= 8192 || !write(bytes))
            return false;
        sizes.insert(path, bytes.size());
        file->entries.insert(path, { end - bytes.size(), bytes.size() });
        return true;
    }

    int port() const override { return 0; }

    bool active() const override { return true; }

    ResourceFactory resources(std::shared_ptr<SourceLease> lease) const override
    {
        return [file = file, lease](const QMap<QString, qint64> &, const QString &,
                                    std::shared_ptr<std::atomic_bool>) {
            ResourceCache::Access access;
            access.byteBudget = documentByteBudget();
            access.wholeBookLimit = qMin(access.byteBudget, ResourceCache::budgetBytes);
            access.cancelled = [lease] { return !lease || lease->revoked(); };
            auto cache = std::make_shared<ResourceCache>(file->entries.keys(), std::move(access));
            cache->setPositionMapper(
                    [file](const QString &position) { return file->mapPosition(position); });
            cache->setCheckedLoader([file, lease](const QString &name,
                                                  const ResourceCache::Sink &sink, QString *,
                                                  ResourceCache::MemberCrc *,
                                                  const ResourceCache::Transfer &request) {
                auto range = file->entries.value(name);
                QByteArray block(ResourceCache::blockBytes, '\0');
                while (range.second > 0) {
                    if (!lease || lease->revoked() || (request.current && !request.current()))
                        return false;
                    auto n = qMin(range.second, ResourceCache::blockBytes);
                    if (pread(file->fd, block.data(), n, range.first) != n
                        || !sink(block.constData(), n))
                        return false;
                    range.first += n;
                    range.second -= n;
                }
                return true;
            });
            return cache;
        };
    }
};

QByteArray element(const QString &tag)
{
    if (tag == "p" || tag == "a" || tag == "strong" || tag == "sub" || tag == "sup" || tag == "code"
        || tag == "table" || tag == "tr" || tag == "th" || tag == "td")
        return tag.toLatin1();
    if (tag == "emphasis")
        return "em";
    if (tag == "strikethrough")
        return "s";
    if (tag == "cite" || tag == "epigraph")
        return "blockquote";
    if (tag == "style")
        return "span";
    if (tag == "subtitle")
        return "h3";
    if (tag == "v" || tag == "text-author")
        return "p";
    return "div";
}
} // namespace

struct FictionChapters::Data
{
    explicit Data(const BookRequest &request)
        : store(new Store(request)), lease(request.lease), source(request)
    {
    }

    std::unique_ptr<Store> store;
    std::shared_ptr<SourceLease> lease;
    BookRequest source;
    QByteArray html, manifest, spine, navigation;

    struct Link
    {
        qint64 offset;
        QByteArray target;
    };

    QVector<Link> links;
    QHash<QByteArray, int> anchors;
    QVector<int> levels;
    int index = 0, depth = 0, titleDepth = 0, titles = 0;
    QString title, bodyTitle, firstImage, language;
    int titleStart = 0, titleLanguageBytes = 0;
    bool plainTitle = false, bodyContent = false;

    struct Section
    {
        QString path;
        QByteArray language;
        int children = 0, paragraphs = 0, titles = 0, epigraphs = 0, cites = 0, poems = 0;
    };

    QVector<Section> sections;
    int bodies = 0;
    int headings = 0, quotes = 0, blocks = 0, divisions = 0;
    int stanzas = 0, poemDivisions = 0;

    // Sections disappear from XHTML. Several introductory headings can
    // share one item, while their source sibling numbers restart per section.
    void recordBlock(const QString &step, int sibling, int stanza = 0)
    {
        if (notes || !sibling || blocks >= 2 * maxSpineItems)
            return;
        ++blocks;
        Store::File::Range range{ 1, index, -1 };
        range.container = sibling;
        range.stanza = stanza;
        store->file->paragraphs[key(sections.last().path + step)].append(range);
    }

    TextNodes originalText, convertedText;
    QVector<qint32> prefixOriginal, prefixConverted;
    int convertedSiblings = 0;
    int firstRunPrefix = -1;
    bool continuingText = false;
    Siblings siblings{};
    bool inText = false;
    QByteArray paragraphLanguage;
    int languageBytes = 0;
    QString pendingSection;
    Store::File::Range pendingRange{};

    void finishRun()
    {
        if (inText && !notes && !continuingText && prefixOriginal != prefixConverted)
            pendingRange.runs.append(Store::File::Range::Run{
                    sections.last().paragraphs, convertedSiblings - int(prefixConverted.size()) - 1,
                    prefixOriginal, prefixConverted });
        inText = false;
    }

    void recordParagraph(int offset = -1)
    {
        const auto &section = sections.last();
        if (section.paragraphs == 1 || pendingSection.isEmpty()) {
            pendingSection = section.path;
            pendingRange = { section.paragraphs, index, offset };
            if (offset >= 0) {
                pendingRange.skipped = siblings;
                pendingRange.firstRunPrefix = firstRunPrefix;
                // This text node continues as the first node in the next item.
                --pendingRange.skipped[0];
            }
        }
    }

    // Language attributes must not move existing DocFragment boundaries.
    int fragmentSize() const { return int(html.size()) - languageBytes; }

    void appendLanguage(const QByteArray &attribute)
    {
        html += attribute;
        languageBytes += attribute.size();
    }

    bool notes = false, wrapped = false;
    bool content = false;
    qint64 imageStart = -1;
    const qint64 imageLimit = qMin(ResourceCache::budgetBytes, documentByteBudget());
    QByteArray imagePrefix;
    ImageHeader header;

    bool flush()
    {
        if (!content)
            return true;
        const auto id = "p" + number(index);
        manifest += "<item id=\"" + id + "\" href=\"" + page(index)
                + "\" media-type=\"application/xhtml+xml\"/>";
        spine += "<itemref idref=\"" + id + "\"/>";
        if (wrapped)
            html += "</div>";
        wrapped = false;
        html += "</body></html>";
        if (index >= maxSpineItems || !store->add(page(index++), html))
            return false;
        // Each emitted item has at most one direct paragraph range.
        if (!pendingSection.isEmpty()) {
            store->file->paragraphs[key(pendingSection)].append(pendingRange);
            pendingSection.clear();
        }
        html.clear();
        languageBytes = 0;
        content = bodyContent = false;
        headings = quotes = divisions = 0;
        bodyTitle.clear();
        return true;
    }

    void start()
    {
        if (html.isEmpty())
            html = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title></title></head><body>";
    }

    void heading()
    {
        const auto text = title.simplified();
        const bool duplicate = plainTitle && depth > 0 && !bodyTitle.isEmpty() && text == bodyTitle;
        bodyTitle = plainTitle && !depth ? text : QString();
        const auto label = escaped(text);
        title.clear();
        if (!duplicate)
            ++headings;
        if (titleDepth == depth + 3)
            recordBlock(QString("/title[%1]").arg(++sections.last().titles), headings);
        // Only discard plain markup. Rich headings can carry links or targets.
        if (duplicate) {
            html.truncate(titleStart);
            languageBytes = titleLanguageBytes;
            return;
        }
        if (label.isEmpty() || (notes && depth))
            return;
        while (!levels.isEmpty() && levels.last() >= depth) {
            navigation += "</navPoint>";
            levels.removeLast();
        }
        levels.append(depth);
        const auto id = "h" + number(titles);
        navigation += "<navPoint id=\"" + id + "\"><navLabel><text>" + label
                + "</text></navLabel><content src=\"" + page(index) + "#" + id + "\"/>";
    }
};

FictionChapters::FictionChapters(const BookRequest &request) : d(new Data(request)) { }

FictionChapters::~FictionChapters() = default;

void FictionChapters::setLanguage(const QString &language)
{
    d->language = language;
}

std::unique_ptr<native::PublicationEndpoint> FictionChapters::restore(const BookRequest &request,
                                                                      const QByteArray &fingerprint,
                                                                      BookInspection *inspection)
{
    auto store = std::make_unique<Store>();
    if (!store->load(request, fingerprint))
        return {};
    store->describe(*inspection, fingerprint);
    return store;
}

bool FictionChapters::body(const QXmlStreamReader &xml, const QStringList &path, const char *widths)
{
    auto &b = *d;
    const auto &tag = path.last();
    if (tag == "body" && path.size() != 2)
        return false;
    if (b.html.size() > 256 * 1024 || b.navigation.size() > 1024 * 1024 || b.links.size() > 32768
        || b.anchors.size() > 32768)
        return false;
    if (b.titleDepth) {
        if (xml.isStartElement() && (tag != "p" || !xml.attributes().isEmpty()))
            b.plainTitle = false;
        if (xml.isCharacters())
            b.title += xml.text().toString();
        if (xml.isEndElement() && tag == "p")
            b.title += ' ';
        if (b.title.size() >= 16384)
            return false;
        if (xml.isEndElement() && path.size() == b.titleDepth) {
            b.html += "</h2>";
            b.heading();
            b.titleDepth = 0;
            return true;
        }
        if (tag == "p" && xml.isEndElement()) {
            b.html += "</span> ";
            return true;
        }
    }
    if (xml.isCharacters()) {
        if (!xml.isWhitespace() || path.size() > 2 + b.depth) {
            auto text = xml.text().toString();
            const bool paragraph = tag == "p" && path.size() == b.depth + 3;
            if (paragraph && !b.inText) {
                ++b.siblings[0];
                ++b.convertedSiblings;
                b.firstRunPrefix = b.siblings[0] == 1 ? 0 : -1;
                b.originalText = {};
                b.convertedText = {};
                b.prefixOriginal.clear();
                b.prefixConverted.clear();
                b.continuingText = false;
                b.inText = true;
            }
            const auto append = [&](const QString &part) {
                if (paragraph && !b.notes) {
                    for (const auto c : part) {
                        // XML splits before entity expansion. The XHTML writer
                        // also escapes literal quotes and greater-than signs.
                        const int width = c == '&' ? 5 : c == '<' ? 4 : 1;
                        const int sourceWidth =
                                widths && !c.isLowSurrogate() ? uchar(*widths++) : 1;
                        const int completed = b.originalText.append(c, sourceWidth);
                        if (completed >= 0) {
                            ++b.siblings[0];
                            if (b.firstRunPrefix >= 0)
                                b.firstRunPrefix += completed;
                            if (b.continuingText)
                                b.pendingRange.original.append(completed);
                            else
                                b.prefixOriginal.append(completed);
                        }
                        const int escapedWidth = c == '"' ? 6 : c == '>' ? 4 : width;
                        const int local = b.convertedText.append(c, escapedWidth);
                        if (local >= 0) {
                            ++b.convertedSiblings;
                            if (b.continuingText)
                                b.pendingRange.converted.append(local);
                            else
                                b.prefixConverted.append(local);
                        }
                    }
                }
                b.html += escaped(part);
            };
            b.start();
            if (paragraph && b.content && b.fragmentSize() >= 48 * 1024) {
                // A parser chunk can begin in the middle of a word. Finish it
                // here, retaining a bounded fallback for unbroken runs.
                int split = 0;
                if (!b.html.endsWith(' ') && !b.html.endsWith('\n') && !b.html.endsWith('\t')) {
                    while (split < text.size() && !text.at(split).isSpace())
                        ++split;
                    if (split == text.size() && b.fragmentSize() >= 64 * 1024)
                        split = 0;
                }
                while (split < text.size() && text.at(split).isSpace())
                    ++split;
                append(text.left(split));
                text.remove(0, split);
                if (text.isEmpty())
                    return true;
                b.html += "</p>";
                b.finishRun();
                if (!b.flush())
                    return false;
                b.start();
                b.html += "<p";
                b.appendLanguage(b.paragraphLanguage);
                b.html += ">";
                if (!b.notes) {
                    b.recordParagraph(b.originalText.offset);
                    b.inText = true;
                    b.convertedSiblings = 1;
                    b.convertedText = {};
                    b.continuingText = true;
                }
            }
            append(text);
            b.content |= !xml.isWhitespace();
            b.bodyContent |= !b.titleDepth && !xml.isWhitespace();
        }
        return true;
    }
    if (xml.isEndElement()) {
        if (tag == "p" && path.size() == b.depth + 3)
            b.finishRun();
        if (tag == "body")
            return b.flush();
        if (tag == "section") {
            b.sections.removeLast();
            --b.depth;
            return b.flush();
        }
        if (tag != "image" && tag != "empty-line")
            b.html += "</" + element(tag) + ">";
        return true;
    }
    if (!xml.isStartElement())
        return true;
    const auto lang = xml.attributes().value("xml:lang").toString().trimmed();
    QByteArray language;
    if (!lang.isEmpty() && lang.size() <= 64)
        language = " lang=\"" + escaped(lang) + "\"";
    else if (!b.sections.isEmpty() && (tag == "section" || path.size() == b.depth + 3))
        language = b.sections.last().language;
    // Sections are logical containers. Close a unit only between complete
    // blocks, including in a single long section with no nested chapters.
    if (tag == "section") {
        // Keep introductory headings with their first child, within the usual
        // fragment limit. A footnote wrapper must end before the next note.
        if ((b.bodyContent || b.wrapped || b.fragmentSize() >= 48 * 1024) && !b.flush())
            return false;
        auto &parent = b.sections.last();
        ++parent.children;
        b.sections.append(Data::Section{ parent.path + QString("/section[%1]").arg(parent.children),
                                         language });
        ++b.depth;
    } else if (path.size() == b.depth + 3 && b.fragmentSize() >= 48 * 1024 && !b.flush())
        return false;
    b.start();
    if (tag == "body") {
        b.sections.clear();
        b.sections.append(
                Data::Section{ QString("/FictionBook[1]/body[%1]").arg(++b.bodies), language });
        const auto name = xml.attributes().value("name");
        b.notes = name == QStringLiteral("notes") || name == QStringLiteral("comments");
    }
    if (tag == "p" && path.size() == b.depth + 3) {
        b.paragraphLanguage = language;
        b.siblings = {};
        b.convertedSiblings = 0;
        b.inText = false;
        if (!b.notes) {
            ++b.sections.last().paragraphs;
            b.recordParagraph();
        }
    } else if (path.size() == b.depth + 4 && path.at(b.depth + 2) == "p") {
        b.finishRun();
        const int step = inlineStep(tag);
        if (step > 0)
            ++b.siblings[step];
    }
    const auto id = xml.attributes().value("id").toString();
    QByteArray attribute;
    if (!id.isEmpty()) {
        const auto anchor = key(id);
        b.anchors.insert(anchor, b.index);
        attribute = " id=\"" + anchor + "\"";
        if (tag == "section" && b.notes && !b.wrapped) {
            b.html += "<div role=\"doc-footnote\"" + attribute + ">";
            b.wrapped = true;
        } else if (tag == "section" || tag == "body" || tag == "title" || tag == "image"
                   || tag == "empty-line") {
            b.html += "<span" + attribute + "></span>";
        }
    }
    if (tag == "td" || tag == "th") {
        for (const auto *name : { "rowspan", "colspan" }) {
            const int span = xml.attributes().value(QLatin1String(name)).toString().toInt();
            // Blaze accepts spans from 1 to 99 and defaults to one cell.
            if (span > 1 && span < 100)
                attribute += QByteArray(" ") + name + "=\"" + QByteArray::number(span) + "\"";
        }
    }
    if (tag == "section" || tag == "body")
        return true;
    if (tag == "title") {
        b.titleStart = b.html.size();
        b.titleLanguageBytes = b.languageBytes;
        b.plainTitle = !b.bodyContent && xml.attributes().isEmpty();
        b.titleDepth = path.size();
        b.html += "<h2 id=\"h" + number(++b.titles) + "\"";
        b.appendLanguage(language);
        b.html += ">";
        return true;
    }
    if (path.size() == b.depth + 3) {
        auto &section = b.sections.last();
        if (tag == "epigraph")
            b.recordBlock(QString("/epigraph[%1]").arg(++section.epigraphs), ++b.quotes);
        else if (tag == "cite")
            b.recordBlock(QString("/cite[%1]").arg(++section.cites), ++b.quotes);
        else if (element(tag) == "div" && tag != "image" && tag != "empty-line") {
            ++b.divisions;
            if (tag == "poem") {
                ++section.poems;
                b.stanzas = b.poemDivisions = 0;
            }
        }
    } else if (path.size() == b.depth + 4 && path.at(b.depth + 2) == "poem" && element(tag) == "div"
               && tag != "image" && tag != "empty-line") {
        ++b.poemDivisions;
        if (tag == "stanza")
            b.recordBlock(
                    QString("/poem[%1]/stanza[%2]").arg(b.sections.last().poems).arg(++b.stanzas),
                    b.divisions, b.poemDivisions);
    }
    QString href;
    for (const auto &attr : xml.attributes())
        if (attr.name() == QStringLiteral("href"))
            href = attr.value().toString();
    if (tag == "image") {
        if (href.startsWith('#')) {
            if (!b.index && !b.content)
                b.firstImage = href.mid(1);
            b.bodyContent = true;
            b.html += "<img src=\"" + key(href.mid(1)) + ".img\"/>";
            b.content = true;
        }
    } else if (tag == "empty-line")
        b.html += "<br/>";
    else {
        b.html +=
                "<" + (b.titleDepth && tag == "p" ? QByteArray("span") : element(tag)) + attribute;
        b.appendLanguage(language);
        if (tag == "a" && href.startsWith('#')) {
            const auto target = key(href.mid(1));
            if (xml.attributes().value("type") == QStringLiteral("note"))
                b.html += " type=\"note\"";
            b.html += " href=\"p";
            b.links.append({ b.store->end + b.html.size(), target });
            b.html += "000000.xhtml#" + target + "\"";
        }
        if (tag == "a" && (href.startsWith("https://") || href.startsWith("http://")))
            b.html += " href=\"" + escaped(href) + "\"";
        b.html += ">";
    }
    return true;
}

bool FictionChapters::image(const QString &id, const QString &type, const QByteArray &data,
                            bool last)
{
    auto &s = *d->store;
    if (d->imageStart < 0)
        d->imageStart = s.end;
    if (d->header.action == ImageHeader::More) {
        d->imagePrefix += data;
        d->header = inspectImageHeader(d->imagePrefix);
        if (d->header.action == ImageHeader::More
            && (last || d->imagePrefix.size() >= imageHeaderLimit))
            d->header.action = ImageHeader::Replace;
    }
    if (s.end - d->imageStart + data.size() > d->imageLimit) {
        // A placeholder caused by current memory pressure must not persist.
        s.discardStaging();
        d->header.action = ImageHeader::Replace;
    }
    if (d->header.action != ImageHeader::Replace && !data.isEmpty() && !s.write(data))
        return false;
    if (!last)
        return true;
    // The reference can precede its binary. Use a stable name and declare
    // the actual media type in the manifest once the binary is known.
    const auto name = key(id) + ".img";
    const auto path = QString::fromLatin1(name);
    auto mime = type.startsWith("image/") ? escaped(type) : QByteArray("image/jpeg");
    if (s.sizes.size() >= 8192 || s.sizes.contains(path))
        return false;
    if (d->header.action == ImageHeader::Replace) {
        mime = "image/svg+xml";
        if (!s.add(name, imagePlaceholder(d->header.size)))
            return false;
    } else {
        const auto size = s.end - d->imageStart;
        s.sizes.insert(path, size);
        s.file->entries.insert(path, { d->imageStart, size });
    }
    d->manifest +=
            "<item id=\"" + key(id) + "\" media-type=\"" + mime + "\" href=\"" + name + "\"/>";
    d->imagePrefix.clear();
    d->header = {};
    d->imageStart = -1;
    return true;
}

std::unique_ptr<native::PublicationEndpoint> FictionChapters::finish(const BookPreview &metadata,
                                                                     const QString &cover,
                                                                     BookInspection *inspection)
{
    auto &s = *d->store;
    if (!d->index)
        return {};
    mainthread::blocking("FictionBook chapter links");
    for (const auto &link : d->links) {
        if (d->lease && d->lease->revoked())
            return {};
        const int target = d->anchors.value(link.target, -1);
        if (target >= 0 && pwrite(s.file->fd, number(target).constData(), 6, link.offset) != 6)
            return {};
    }
    for (int i = 0; i < d->levels.size(); ++i)
        d->navigation += "</navPoint>";
    // The cover binary may follow every section. Only add an opening page
    // once the image is available and the body does not already open with it.
    const auto image = key(cover) + ".img";
    if (d->index < maxSpineItems && !cover.isEmpty() && cover != d->firstImage
        && s.sizes.value(QString::fromLatin1(image)) > 0) {
        if (!s.add("cover.xhtml",
                   "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title></title></head>"
                   "<body style=\"margin:0;text-align:center\"><img style=\"max-width:100%;max-height:100%\" src=\""
                           + image + "\"/></body></html>"))
            return {};
        d->manifest +=
                "<item id=\"front\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\"/>";
        d->spine.prepend("<itemref idref=\"front\"/>");
    }
    const auto opf =
            QByteArray("<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"2.0\">"
                       "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>")
            + escaped(metadata.title) + "</dc:title><dc:creator>" + escaped(metadata.author)
            + "</dc:creator>"
            + (d->language.isEmpty() ? QByteArray()
                                     : "<dc:language>" + escaped(d->language) + "</dc:language>")
            + (cover.isEmpty() ? QByteArray()
                               : "<meta name=\"cover\" content=\"" + key(cover) + "\"/>")
            + "</metadata><manifest><item id=\"toc\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
            + d->manifest + "</manifest><spine toc=\"toc\">" + d->spine + "</spine></package>";
    if (!s.add("mimetype", "application/epub+zip")
        || !s.add(
                "META-INF/container.xml",
                "<container xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>")
        || !s.add("book.opf", opf)
        || !s.add("toc.ncx",
                  "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\"><navMap>" + d->navigation
                          + "</navMap></ncx>"))
        return {};
    if (inspection)
        s.describe(*inspection, metadata.fingerprint);
    s.publish(d->source, metadata.fingerprint);
    s.discardStaging();
    if (d->lease && d->lease->revoked())
        return {};
    return std::move(d->store);
}
} // namespace kobalt
