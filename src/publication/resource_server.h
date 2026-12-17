#pragma once
#include <QObject>
#include <memory>
#include "native_archive.h"
#include "platform/api/native_image.h"
#include "publication_endpoint.h"

namespace kobalt::native {
// Serves the selected provider's resources through the reader's loopback transport.
class ResourceServer : public QObject, public PublicationEndpoint
{
public:
    explicit ResourceServer(QObject *parent = nullptr,
                            NativeImageFactory nativeImage = platform::nativeImage);
    ~ResourceServer();
    bool open(const QString &path, const OpenArchive &openArchive);
    int port() const override;
    ResourceFactory resources(std::shared_ptr<SourceLease> lease) const override;

    bool active() const override { return port() != 0; }

private:
    struct Data;
    std::unique_ptr<Data> data_;
    NativeImageFactory nativeImage_;
};
} // namespace kobalt::native
