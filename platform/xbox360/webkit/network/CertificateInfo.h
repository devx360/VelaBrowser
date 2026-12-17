#pragma once

#include <optional>
#include <wtf/Seconds.h>
#include <wtf/Vector.h>
#include <wtf/text/WTFString.h>

namespace WebCore {

class CertificateInfo {
public:
    struct SummaryInfo {
        String subject;
        Seconds validFrom { 0_s };
        Seconds validUntil { 0_s };
        Vector<String> dnsNames;
        Vector<String> ipAddresses;
    };

    CertificateInfo() = default;
    CertificateInfo isolatedCopy() const { return *this; }
    bool isEmpty() const { return true; }
    bool containsNonRootSHA1SignedCertificate() const { return false; }
    std::optional<SummaryInfo> summary() const { return std::nullopt; }
    friend bool operator==(const CertificateInfo&, const CertificateInfo&) = default;
};

} // namespace WebCore
