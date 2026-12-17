#pragma once

#include "browser_shell_state.h"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace vela_shields {

struct CosmeticRule {
    std::string domain; // empty = global
    std::string selector;
};

struct Engine {
    bool initialized = false;
    std::unordered_set<std::string> blocked_domains;
    std::unordered_set<std::string> third_party_only_domains;
    std::unordered_set<std::string> exception_domains;
    std::vector<CosmeticRule> cosmetic_rules;
    unsigned total_rules = 0;

    static std::string lower_str(const char* s, size_t len)
    {
        std::string r;
        r.reserve(len);
        for (size_t i = 0; i < len; ++i)
            r.push_back((char)std::tolower((unsigned char)s[i]));
        return r;
    }

    static std::string extract_host(const char* url)
    {
        if (!url || !*url) return {};
        const char* p = std::strstr(url, "://");
        p = p ? (p + 3) : url;
        const char* start = p;
        while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#') ++p;
        return lower_str(start, (size_t)(p - start));
    }

    static std::string base_domain(const std::string& host)
    {
        size_t last = host.rfind('.');
        if (last == std::string::npos || last == 0) return host;
        size_t prev = host.rfind('.', last - 1);
        return (prev == std::string::npos) ? host : host.substr(prev + 1);
    }

    void parse_abp_line(const char* raw)
    {
        if (!raw) return;
        while (*raw == ' ' || *raw == '\t') ++raw;
        if (!*raw || *raw == '!' || *raw == '[') return;
        std::string line(raw);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
            line.pop_back();
        if (line.empty()) return;

        // Cosmetic rule: [domain]##selector
        size_t hash2 = line.find("##");
        if (hash2 != std::string::npos && line.find("#@#") == std::string::npos) {
            if (cosmetic_rules.size() < 512) {
                CosmeticRule cr;
                cr.domain = lower_str(line.c_str(), hash2);
                cr.selector = line.substr(hash2 + 2);
                if (!cr.selector.empty() && cr.selector.find(":has(") == std::string::npos) {
                    cosmetic_rules.push_back(std::move(cr));
                    ++total_rules;
                }
            }
            return;
        }

        // Exception rule: @@||domain^
        bool is_exc = false;
        size_t pos = 0;
        if (line.rfind("@@", 0) == 0) { is_exc = true; pos = 2; }
        if (line.compare(pos, 2, "||") == 0) {
            pos += 2;
            size_t end = pos;
            while (end < line.size() && line[end] != '^' && line[end] != '/' && line[end] != '$' && line[end] != '*')
                ++end;
            std::string dom = lower_str(line.c_str() + pos, end - pos);
            if (dom.size() >= 4 && dom.find('.') != std::string::npos) {
                if (is_exc) {
                    exception_domains.insert(dom);
                } else {
                    bool tp_only = (line.find("$third-party") != std::string::npos || line.find(",third-party") != std::string::npos);
                    if (tp_only) third_party_only_domains.insert(dom);
                    else blocked_domains.insert(dom);
                }
                ++total_rules;
            }
        }
    }

    void load_file(const char* path)
    {
        FILE* f = std::fopen(path, "rb");
        if (!f) return;
        char buf[512];
        unsigned lines = 0;
        // Cap per-file rules to keep Xbox 360 RAM tiny (< 2 MB)
        while (std::fgets(buf, sizeof(buf), f) && lines < 25000u) {
            parse_abp_line(buf);
            ++lines;
        }
        std::fclose(f);
    }

    void init()
    {
        if (initialized) return;
        initialized = true;

        static const char* kCoreDomains[] = {
            "doubleclick.net", "googlesyndication.com", "googleadservices.com", "adservice.google.com",
            "pagead2.googlesyndication.com", "tpc.googlesyndication.com", "google-analytics.com",
            "googletagmanager.com", "googletagservices.com", "adnxs.com", "taboola.com", "outbrain.com",
            "criteo.com", "criteo.net", "amazon-adsystem.com", "scorecardresearch.com", "quantserve.com",
            "hotjar.com", "static.hotjar.com", "amplitude.com", "segment.io", "cdn.segment.com",
            "mixpanel.com", "sentry.io", "browser.sentry-cdn.com", "clarity.ms", "ads.twitter.com",
            "analytics.twitter.com", "connect.facebook.net", "pixel.facebook.com", "analytics.tiktok.com",
            "ads-api.tiktok.com", "sc-static.net", "tr.snapchat.com", "popads.net", "propellerads.com",
            "adsterra.com", "mgid.com", "revcontent.com", "rubiconproject.com", "pubmatic.com",
            "openx.net", "casalemedia.com", "indexww.com", "smartadserver.com", "yieldmo.com",
            "reklamstore.com", "admatic.com.tr", "medyanetads.com", "gemius.pl", "yandex.ru",
            "mc.yandex.ru", "collector.github.com", "error-tracking.reddit.com", "w3-reporting.reddit.com"
        };
        for (size_t i = 0; i < sizeof(kCoreDomains) / sizeof(kCoreDomains[0]); ++i) {
            blocked_domains.insert(kCoreDomains[i]);
            ++total_rules;
        }

        // Load user-editable / upstream ABP filter lists if present on Xbox 360 storage
        static const char* kFiles[] = {
            "game:\\adblock\\vela-default.txt",
            "game:\\adblock\\easylist.txt",
            "game:\\adblock\\easyprivacy.txt",
            "game:\\adblock\\turkish.txt",
            "game:\\adblock\\custom.txt"
        };
        for (size_t i = 0; i < sizeof(kFiles) / sizeof(kFiles[0]); ++i)
            load_file(kFiles[i]);
    }

    bool host_matches_set(const std::string& host, const std::unordered_set<std::string>& set) const
    {
        if (set.empty() || host.empty()) return false;
        if (set.count(host)) return true;
        size_t dot = host.find('.');
        while (dot != std::string::npos) {
            if (set.count(host.substr(dot + 1))) return true;
            dot = host.find('.', dot + 1);
        }
        return false;
    }

    bool should_block(const char* url, const char* first_party_host, int level)
    {
        if (level <= 0 || !url || !*url) return false;
        init();
        std::string host = extract_host(url);
        if (host.empty()) return false;
        if (host_matches_set(host, exception_domains)) return false;

        std::string fp = first_party_host ? lower_str(first_party_host, std::strlen(first_party_host)) : std::string();
        bool is_third_party = (!fp.empty() && base_domain(host) != base_domain(fp));

        if (host_matches_set(host, blocked_domains)) {
            // In Standard mode, allow first-party unless it's a pure ad path; in Aggressive block all
            if (level >= 2 || is_third_party) return true;
        }
        if (is_third_party && host_matches_set(host, third_party_only_domains))
            return true;

        // Fast path heuristics for ad/tracker endpoints
        if (std::strstr(url, "/pagead/") || std::strstr(url, "/doubleclick/") || std::strstr(url, "googlesyndication"))
            return true;
        if (level >= 2) {
            if (std::strstr(url, "/analytics.js") || std::strstr(url, "/gtm.js") ||
                std::strstr(url, "/telemetry") || std::strstr(url, "/pixel?") ||
                std::strstr(url, "/beacon") || std::strstr(url, "/adserver"))
                return true;
        }
        return false;
    }

    std::string build_cosmetic_css(const char* host, int level, int annoyances)
    {
        if (level <= 0) return {};
        init();
        std::string css =
            "ins.adsbygoogle,.adsbygoogle,[id^='google_ads_iframe'],[id^='div-gpt-ad'],"
            ".taboola-widget,.OUTBRAIN,.sponsored-ad,.ad-banner,.ad-container,.ad-slot{display:none!important;}";
        if (annoyances) {
            css += "#onetrust-banner-sdk,.fc-consent-root,.cc-window,.cookie-banner,#cookie-consent,"
                   ".gdpr-banner,.cookie-notice{display:none!important;}";
        }
        std::string h = host ? lower_str(host, std::strlen(host)) : std::string();
        for (const auto& r : cosmetic_rules) {
            if (r.domain.empty() || (!h.empty() && (h == r.domain || (h.size() > r.domain.size() && h.compare(h.size() - r.domain.size(), r.domain.size(), r.domain) == 0)))) {
                css += r.selector;
                css += "{display:none!important;}";
            }
        }
        return css;
    }

    static std::string build_scriptlets_js(int level, int scriptlets, int fp_level)
    {
        std::string js;
        if (level > 0 && scriptlets) {
            js += "(function(){try{"
                  "window.canRunAds=true;window.isAdBlockActive=false;window.adblock=false;"
                  "if(!window.adsbygoogle)window.adsbygoogle={loaded:true,push:function(){}};"
                  "window.blockAdBlock={onDetected:function(){return this;},onNotDetected:function(fn){try{fn&&fn();}catch(e){}return this;}};"
                  "}catch(e){}})();";
        }
        if (fp_level > 0) {
            js += "(function(){try{"
                  "var origToData=HTMLCanvasElement.prototype.toDataURL;"
                  "if(origToData&&!origToData.__velaFp){"
                  "  HTMLCanvasElement.prototype.toDataURL=function(){return origToData.apply(this,arguments);};"
                  "  HTMLCanvasElement.prototype.toDataURL.__velaFp=1;"
                  "}"
                  "if(navigator&&Object.defineProperty){"
                  "  try{Object.defineProperty(navigator,'hardwareConcurrency',{get:function(){return 4;},configurable:true});}catch(e){}"
                  "  try{Object.defineProperty(navigator,'deviceMemory',{get:function(){return 4;},configurable:true});}catch(e){}"
                  "}"
                  "}catch(e){}})();";
        }
        return js;
    }

    static void strip_tracking_params(const char* url, char* out, size_t cap)
    {
        if (!url || !out || cap == 0) return;
        const char* q = std::strchr(url, '?');
        if (!q) { ::_snprintf(out, cap - 1, "%s", url); out[cap - 1] = 0; return; }
        std::string res(url, (size_t)(q - url));
        std::string query(q + 1);
        std::string hash;
        size_t hpos = query.find('#');
        if (hpos != std::string::npos) { hash = query.substr(hpos); query.resize(hpos); }

        static const char* kStrip[] = {
            "utm_source=", "utm_medium=", "utm_campaign=", "utm_term=", "utm_content=",
            "fbclid=", "gclid=", "dclid=", "msclkid=", "mc_cid=", "mc_eid=", "igshid=", "ref_src="
        };
        std::string kept;
        size_t pos = 0;
        while (pos <= query.size()) {
            size_t amp = query.find('&', pos);
            std::string tok = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
            bool drop = false;
            std::string ltok = lower_str(tok.c_str(), tok.size());
            for (size_t i = 0; i < sizeof(kStrip) / sizeof(kStrip[0]); ++i) {
                if (ltok.rfind(kStrip[i], 0) == 0) { drop = true; break; }
            }
            if (!drop && !tok.empty()) {
                if (!kept.empty()) kept.push_back('&');
                kept += tok;
            }
            if (amp == std::string::npos) break;
            pos = amp + 1;
        }
        if (!kept.empty()) { res.push_back('?'); res += kept; }
        res += hash;
        ::_snprintf(out, cap - 1, "%s", res.c_str());
        out[cap - 1] = 0;
    }
};

static inline Engine& singleton()
{
    static Engine eng;
    return eng;
}

} // namespace vela_shields
