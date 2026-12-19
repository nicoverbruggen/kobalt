#pragma once
#include <stdint.h>

// Experimental. This interface is under development and can change.
// Please wait for an announcement before building providers.
// Native code runs with Nickel's privileges.

typedef void (*KobaltMemberSink)(void *receiver, const char *bytes, uint32_t size);

// Kobalt owns this table for the life of the process. readMember delivers
// borrowed chunks synchronously. Discard all chunks if it returns zero.
struct KobaltBookHost
{
    uint32_t qtMajor;
    void (*reportFailure)(const char *stage);
    int (*readMember)(const char *path, const char *name, void *receiver, KobaltMemberSink sink);
};

// Optional metadata match before opening. All strings are borrowed UTF-8.
// Return zero to let the next provider try. Do not open the book here.
struct KobaltBookMetadata
{
    const char *path;
    const char *identity;
    const char *mediaType;
};

typedef int KobaltBookMatch(const struct KobaltBookMetadata *book);

// Optional export for either provider type: kobalt_provider_cache_version_v1.
// Called once at registration. Omit it or return zero to share the input
// format's cache. A positive version also keys cached results by provider ID.
// This does not enable disk caching or change access checks.
typedef uint32_t KobaltProviderCacheVersion(void);

// Optional export: kobalt_provider_disk_cache_v1. Local providers default
// to enabled. Native providers must explicitly allow storing parsed text.
// Enabling the cache requires stable resources for the file and cache version.
#define KOBALT_PROVIDER_DISK_CACHE_V1 1

enum KobaltDiskCachePolicy {
    KOBALT_DISK_CACHE_DEFAULT = 0,
    KOBALT_DISK_CACHE_ENABLE = 1,
    KOBALT_DISK_CACHE_DISABLE = 2
};

typedef uint32_t KobaltProviderDiskCache(void);

// Borrowed for one authorized open. Strings are UTF-8. Only Nickel supplies
// the native volume and optional opening context.
struct KobaltBookRequest
{
    const char *path;
    const char *identity;
    const void *volume;
    const void *openingContext;
};

// Supply either a resource archive or a loopback endpoint.
// Kobalt zeroes the output and calls close once after a successful open.
// The provider cleans up any allocations if open fails.
struct KobaltBookSource
{
    void *context;
    void (*close)(void *context);

    // Archive. Each successful request transfers a QNetworkReply of the host Qt ABI.
    void *(*request)(void *context, const char *name);
    int (*plainImage)(void *context, const char *name); // Optional.

    // Loopback endpoint.
    uint16_t port;
    int (*active)(void *context);
};

struct KobaltBookProvider
{
    const char *id;
    uint32_t qtMajor;
    int (*available)(void);
    int (*open)(const struct KobaltBookRequest *request, struct KobaltBookSource *source);
};

// A document module exports kobalt_document_provider_v1 instead. Kobalt
// supplies a bounded UTF-8 text document and consumes UTF-8 Markdown during
// the call. Neither side retains the other's buffers.
struct KobaltDocumentProvider
{
    const char *id;
    uint32_t qtMajor;
    const char *mediaType;
    const char *extension;
    int (*convert)(const char *bytes, uint32_t size, void *receiver, KobaltMemberSink sink);
};

typedef const struct KobaltDocumentProvider *KobaltDocumentEntry(const struct KobaltBookHost *host);

// The C entry point returns a static provider or null.
// Book callbacks run on Nickel's GUI thread.
typedef const struct KobaltBookProvider *KobaltBookEntry(const struct KobaltBookHost *host);
