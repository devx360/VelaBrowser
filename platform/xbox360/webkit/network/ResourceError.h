#pragma once

#include <WebCore/CertificateInfo.h>
#include <WebCore/ResourceErrorBase.h>

namespace WebCore {

class ResourceError : public ResourceErrorBase {
public:
    ResourceError(Type type = Type::Null)
        : ResourceErrorBase(type)
    {
    }

    ResourceError(const String& domain, int errorCode, const URL& failingURL, const String& localizedDescription, Type type = Type::General, IsSanitized isSanitized = IsSanitized::No)
        : ResourceErrorBase(domain, errorCode, failingURL, localizedDescription, type, isSanitized)
    {
    }

    ResourceError(const ResourceErrorBase& base)
        : ResourceErrorBase(base)
    {
    }

    static ResourceError timeoutError(const URL& failingURL)
    {
        return ResourceError("XenoWebKit"_s, -1, failingURL, "Request timed out"_s, Type::Timeout);
    }

    static bool platformCompare(const ResourceError&, const ResourceError&) { return true; }
    ErrorRecoveryMethod errorRecoveryMethod() const { return ErrorRecoveryMethod::NoRecovery; }

private:
    friend class ResourceErrorBase;
    void doPlatformIsolatedCopy(const ResourceError&) { }
};

} // namespace WebCore
