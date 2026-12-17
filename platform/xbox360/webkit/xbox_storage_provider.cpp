#include "config.h"
#include "xbox_storage_provider.h"
#include "../runtime/xbox_sqlite_vfs.h"

#include <WebCore/SecurityOrigin.h>
#include <WebCore/SecurityOriginData.h>
#include <WebCore/StorageArea.h>
#include <WebCore/StorageNamespace.h>
#include <WebCore/StorageNamespaceProvider.h>
#include <WebCore/StorageType.h>
#include <pal/SessionID.h>
#include <sqlite3.h>
#include <wtf/HashMap.h>
#include <wtf/Vector.h>
#include <wtf/text/StringHash.h>
#include <wtf/text/WTFString.h>
#include <cstdio>
#include <cstring>

namespace {

static char g_localStorageDbPath[256] = "game:\\vela-localstorage.db";
static sqlite3* g_lsDb = nullptr;

extern "C" void xc_localstorage_set_path(const char* path)
{
    if (!path || !*path) return;
    if (std::strcmp(g_localStorageDbPath, path) == 0) return;
    if (g_lsDb) {
        sqlite3_close(g_lsDb);
        g_lsDb = nullptr;
    }
    std::snprintf(g_localStorageDbPath, sizeof(g_localStorageDbPath), "%s", path);
}

static sqlite3* ensureLocalStorageDb()
{
    if (g_lsDb)
        return g_lsDb;
    xc_sqlite_register_xbox_vfs();
    if (sqlite3_open_v2(g_localStorageDbPath, &g_lsDb,
            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "xbox360") != SQLITE_OK) {
        if (g_lsDb) {
            sqlite3_close(g_lsDb);
            g_lsDb = nullptr;
        }
        return nullptr;
    }
    sqlite3_exec(g_lsDb, "PRAGMA journal_mode=TRUNCATE; PRAGMA synchronous=NORMAL; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-1024;", nullptr, nullptr, nullptr);
    sqlite3_exec(g_lsDb, "CREATE TABLE IF NOT EXISTS kv (origin TEXT NOT NULL, k TEXT NOT NULL, v TEXT NOT NULL, PRIMARY KEY(origin, k));", nullptr, nullptr, nullptr);
    return g_lsDb;
}

class XboxStorageArea final : public WebCore::StorageArea {
public:
    XboxStorageArea(String originKey, WebCore::StorageType type)
        : m_origin(WTF::move(originKey))
        , m_type(type)
    {
        if (m_type == WebCore::StorageType::Local)
            loadFromSqlite();
    }

    unsigned length() override { return m_map.size(); }

    String key(unsigned index) override
    {
        if (index >= m_keys.size())
            return nullString();
        return m_keys[index];
    }

    String item(const String& k) override
    {
        auto it = m_map.find(k);
        return it == m_map.end() ? nullString() : it->value;
    }

    void setItem(WebCore::LocalFrame&, const String& k, const String& v, bool& quotaException) override
    {
        quotaException = false;
        if (m_map.set(k, v).isNewEntry)
            m_keys.append(k);
        if (m_type == WebCore::StorageType::Local) {
            if (sqlite3* db = ensureLocalStorageDb()) {
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO kv(origin, k, v) VALUES(?, ?, ?);", -1, &st, nullptr) == SQLITE_OK) {
                    CString o = m_origin.utf8();
                    CString ku = k.utf8();
                    CString vu = v.utf8();
                    sqlite3_bind_text(st, 1, o.data(), static_cast<int>(o.length()), SQLITE_TRANSIENT);
                    sqlite3_bind_text(st, 2, ku.data(), static_cast<int>(ku.length()), SQLITE_TRANSIENT);
                    sqlite3_bind_text(st, 3, vu.data(), static_cast<int>(vu.length()), SQLITE_TRANSIENT);
                    sqlite3_step(st);
                    sqlite3_finalize(st);
                }
            }
        }
    }

    void removeItem(WebCore::LocalFrame&, const String& k) override
    {
        if (m_map.remove(k))
            m_keys.removeFirst(k);
        if (m_type == WebCore::StorageType::Local) {
            if (sqlite3* db = ensureLocalStorageDb()) {
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(db, "DELETE FROM kv WHERE origin=? AND k=?;", -1, &st, nullptr) == SQLITE_OK) {
                    CString o = m_origin.utf8();
                    CString ku = k.utf8();
                    sqlite3_bind_text(st, 1, o.data(), static_cast<int>(o.length()), SQLITE_TRANSIENT);
                    sqlite3_bind_text(st, 2, ku.data(), static_cast<int>(ku.length()), SQLITE_TRANSIENT);
                    sqlite3_step(st);
                    sqlite3_finalize(st);
                }
            }
        }
    }

    void clear(WebCore::LocalFrame&) override
    {
        m_map.clear();
        m_keys.clear();
        if (m_type == WebCore::StorageType::Local) {
            if (sqlite3* db = ensureLocalStorageDb()) {
                sqlite3_stmt* st = nullptr;
                if (sqlite3_prepare_v2(db, "DELETE FROM kv WHERE origin=?;", -1, &st, nullptr) == SQLITE_OK) {
                    CString o = m_origin.utf8();
                    sqlite3_bind_text(st, 1, o.data(), static_cast<int>(o.length()), SQLITE_TRANSIENT);
                    sqlite3_step(st);
                    sqlite3_finalize(st);
                }
            }
        }
    }

    bool contains(const String& k) override { return m_map.contains(k); }
    WebCore::StorageType storageType() const override { return m_type; }
    size_t memoryBytesUsedByCache() override { return m_map.size() * 64; }

private:
    void loadFromSqlite()
    {
        sqlite3* db = ensureLocalStorageDb();
        if (!db)
            return;
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT k, v FROM kv WHERE origin=?;", -1, &st, nullptr) != SQLITE_OK)
            return;
        CString o = m_origin.utf8();
        sqlite3_bind_text(st, 1, o.data(), static_cast<int>(o.length()), SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char* k = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
            const char* v = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
            if (k && v) {
                String ks = String::fromUTF8(k);
                String vs = String::fromUTF8(v);
                if (m_map.set(ks, vs).isNewEntry)
                    m_keys.append(ks);
            }
        }
        sqlite3_finalize(st);
    }

    String m_origin;
    WebCore::StorageType m_type;
    HashMap<String, String> m_map;
    Vector<String> m_keys;
};

class XboxStorageNamespace final : public WebCore::StorageNamespace {
public:
    XboxStorageNamespace(PAL::SessionID sessionID, WebCore::StorageType type)
        : m_sessionID(sessionID)
        , m_type(type)
    {
    }

    Ref<WebCore::StorageArea> storageArea(const WebCore::SecurityOrigin& origin) override
    {
        String key = origin.toString();
        if (key.isEmpty())
            key = "null"_s;
        auto it = m_areas.find(key);
        if (it != m_areas.end())
            return it->value.get();
        auto area = adoptRef(*new XboxStorageArea(key, m_type));
        m_areas.set(key, area.copyRef());
        return area;
    }

    const WebCore::SecurityOrigin* topLevelOrigin() const override { return nullptr; }

    Ref<WebCore::StorageNamespace> copy(WebCore::Page&) override
    {
        return adoptRef(*new XboxStorageNamespace(m_sessionID, m_type));
    }

    PAL::SessionID sessionID() const override { return m_sessionID; }
    void setSessionIDForTesting(PAL::SessionID id) override { m_sessionID = id; }

private:
    PAL::SessionID m_sessionID;
    WebCore::StorageType m_type;
    HashMap<String, Ref<XboxStorageArea>> m_areas;
};

class XboxStorageNamespaceProvider final : public WebCore::StorageNamespaceProvider {
public:
    RefPtr<WebCore::StorageNamespace> sessionStorageNamespace(const WebCore::SecurityOrigin&, WebCore::Page&, ShouldCreateNamespace) override
    {
        if (!m_sessionNs)
            m_sessionNs = adoptRef(*new XboxStorageNamespace(PAL::SessionID::defaultSessionID(), WebCore::StorageType::Session));
        return m_sessionNs;
    }

private:
    Ref<WebCore::StorageNamespace> createLocalStorageNamespace(unsigned, PAL::SessionID sessionID) override
    {
        return adoptRef(*new XboxStorageNamespace(sessionID, WebCore::StorageType::Local));
    }

    Ref<WebCore::StorageNamespace> createTransientLocalStorageNamespace(WebCore::SecurityOrigin&, unsigned, PAL::SessionID sessionID) override
    {
        return adoptRef(*new XboxStorageNamespace(sessionID, WebCore::StorageType::TransientLocal));
    }

    RefPtr<XboxStorageNamespace> m_sessionNs;
};

} // namespace

Ref<WebCore::StorageNamespaceProvider> xc_create_xbox_storage_namespace_provider()
{
    return adoptRef(*new XboxStorageNamespaceProvider());
}

extern "C" void xc_localstorage_clear_all(void)
{
    if (sqlite3* db = ensureLocalStorageDb())
        sqlite3_exec(db, "DELETE FROM kv;", nullptr, nullptr, nullptr);
}
