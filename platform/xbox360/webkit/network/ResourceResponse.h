#pragma once

#include <WebCore/ResourceResponseBase.h>

namespace WebCore {

class ResourceResponse : public ResourceResponseBase {
public:
    ResourceResponse() = default;

    ResourceResponse(URL&& url, String&& mimeType, long long expectedLength, String&& textEncodingName)
        : ResourceResponseBase(WTF::move(url), WTF::move(mimeType), expectedLength, WTF::move(textEncodingName))
    {
    }

    ResourceResponse(ResourceResponseBase&& base)
        : ResourceResponseBase(WTF::move(base))
    {
    }

    static bool platformCompare(const ResourceResponse&, const ResourceResponse&) { return true; }

private:
    friend class ResourceResponseBase;
    void doUpdateResourceResponse() { }
    String platformSuggestedFilename() const { return String(); }
    CertificateInfo platformCertificateInfo(std::span<const std::byte>) const { return CertificateInfo(); }
};

} // namespace WebCore
