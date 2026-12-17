#include <wtf/Platform.h>
#include <wtf/FileHandle.h>
#include <wtf/FileSystem.h>
#include <wtf/MappedFileData.h>
#include <wtf/text/CString.h>
#include <wtf/text/MakeString.h>
#include <wtf/WallTime.h>
#include <wtf/Function.h>
#include <wtf/CryptographicallyRandomNumber.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <direct.h>
#include <share.h>
#include <errno.h>
#include <stdio.h>
#include <limits.h>

namespace WTF::FileSystemImpl {

CString fileSystemRepresentation(const String& path)
{
    auto bytes = makeStringByReplacingAll(path, '/', '\\').utf8();
    if (memchr(bytes.data(), 0, bytes.length())) return { };
    return bytes;
}

bool fileExists(const String& path)
{
    auto bytes = fileSystemRepresentation(path);
    struct _stat64 status;
    return bytes.length() && !_stat64(bytes.data(), &status);
}

std::optional<WallTime> fileModificationTime(const String& path)
{
    auto bytes = fileSystemRepresentation(path);
    struct _stat64 status;
    if (!bytes.length() || _stat64(bytes.data(), &status)) return std::nullopt;
    return WallTime::fromRawSeconds(static_cast<double>(status.st_mtime));
}

// The CRT's volume/inode identities are not verified as stable FATX identities.
std::optional<int32_t> getFileDeviceId(const String&) { return std::nullopt; }

static bool isSeparator(char16_t c) { return c == '/' || c == '\\'; }

String parentPath(const String& path)
{
    unsigned end = path.length();
    while (end && isSeparator(path[end - 1])) --end;
    while (end && !isSeparator(path[end - 1])) --end;
    if (!end) return { };
    // Retain the separator in a volume root such as game:\ or /.
    if (end > 1 && path[end - 2] != ':') --end;
    return path.left(end);
}

String pathByAppendingComponent(StringView path, StringView component)
{
    if (path.isEmpty() || (!component.isEmpty() && isSeparator(component[0])) || component.contains(':'))
        return component.toString();
    if (component.isEmpty()) return path.toString();
    return isSeparator(path[path.length() - 1]) ? makeString(path, component) : makeString(path, '\\', component);
}

bool deleteFile(const String& path)
{
    auto bytes = fileSystemRepresentation(path);
    return bytes.length() && !_unlink(bytes.data());
}

bool deleteEmptyDirectory(const String& path)
{
    auto bytes = fileSystemRepresentation(path);
    return bytes.length() && !_rmdir(bytes.data());
}

static bool makeDirectories(const String& path, unsigned depth)
{
    if (path.isEmpty() || depth > 64) return false;
    auto bytes = fileSystemRepresentation(path);
    if (!bytes.length()) return false;
    struct _stat64 status;
    if (!_stat64(bytes.data(), &status)) return (status.st_mode & _S_IFMT) == _S_IFDIR;
    auto parent = parentPath(path);
    if (!parent.isEmpty() && parent != path && !makeDirectories(parent, depth + 1)) return false;
    if (!_mkdir(bytes.data())) return true;
    // A concurrent creator is successful only if the resulting object is a directory.
    return !_stat64(bytes.data(), &status) && (status.st_mode & _S_IFMT) == _S_IFDIR;
}

bool makeAllDirectories(const String& path) { return makeDirectories(path, 0); }

static bool visitDirectory(const String& path, const Function<void(const String&, FileType)>& function)
{
    auto pattern = fileSystemRepresentation(pathByAppendingComponent(path, "*"_s));
    if (!pattern.length()) return false;
    struct __finddata64_t entry;
    intptr_t handle = _findfirst64(pattern.data(), &entry);
    if (handle == -1) {
        // An existing empty directory produces ENOENT for the wildcard search.
        int error = errno;
        auto bytes = fileSystemRepresentation(path);
        struct _stat64 status;
        return error == ENOENT && !_stat64(bytes.data(), &status) && (status.st_mode & _S_IFMT) == _S_IFDIR;
    }
    do {
        if (!strcmp(entry.name, ".") || !strcmp(entry.name, "..")) continue;
        auto name = String::fromUTF8(entry.name);
        if (name.isNull()) { _findclose(handle); return false; }
        function(name, entry.attrib & _A_SUBDIR ? FileType::Directory : FileType::Regular);
    } while (!_findnext64(handle, &entry));
    int error = errno;
    _findclose(handle);
    return error == ENOENT;
}

void traverseDirectory(const String& path, NOESCAPE const Function<void(const String&, FileType)>& function)
{
    visitDirectory(path, function);
}

static bool deleteDirectory(const String& path, unsigned depth)
{
    // Never recursively delete a volume root, or follow an unbounded tree.
    if (depth > 64 || parentPath(path).isEmpty()) return false;
    bool ok = true;
    bool visited = visitDirectory(path, [&](const String& name, FileType type) {
        if (!ok) return;
        auto child = pathByAppendingComponent(path, name);
        ok = type == FileType::Directory ? deleteDirectory(child, depth + 1) : deleteFile(child);
    });
    return visited && ok && deleteEmptyDirectory(path);
}

bool deleteNonEmptyDirectory(const String& path) { return deleteDirectory(path, 0); }

std::pair<String, FileHandle> openTemporaryFile(StringView prefix, StringView suffix, const String& directory)
{
    auto safePart = [](StringView part) {
        for (unsigned i = 0; i < part.length(); ++i)
            if (!part[i] || isSeparator(part[i]) || part[i] == ':') return false;
        return true;
    };
    if (!safePart(prefix) || !safePart(suffix)) return { };
    String target = directory.isEmpty() ? "game:\\tmp"_s : directory;
    if (!makeAllDirectories(target)) return { };
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        char random[17];
        ::_snprintf(random, sizeof(random), "%08x%08x", cryptographicallyRandomNumber<uint32_t>(), cryptographicallyRandomNumber<uint32_t>());
        random[16] = 0;
        auto name = pathByAppendingComponent(target, makeString(prefix, String::fromLatin1(random), suffix));
        auto handle = openFile(name, FileOpenMode::ReadWrite, FileAccessPermission::User, { }, true);
        if (handle.isValid()) return { WTF::move(name), WTF::move(handle) };
        if (errno != EEXIST) break;
    }
    return { };
}

void FileHandle::close()
{
    if (m_handle) {
        _close(platformHandle());
        m_handle = std::nullopt;
    }
}

std::optional<uint64_t> FileHandle::read(std::span<uint8_t> bytes)
{
    if (!isValid()) return std::nullopt;
    int result = _read(platformHandle(), bytes.data(), std::min<size_t>(bytes.size(), INT_MAX));
    if (result < 0) return std::nullopt;
    return static_cast<uint64_t>(result);
}

std::optional<uint64_t> FileHandle::write(std::span<const uint8_t> bytes)
{
    if (!isValid()) return std::nullopt;
    int result = _write(platformHandle(), bytes.data(), std::min<size_t>(bytes.size(), INT_MAX));
    if (result < 0) return std::nullopt;
    return static_cast<uint64_t>(result);
}

bool FileHandle::truncate(int64_t offset) { return isValid() && offset >= 0 && !_chsize_s(platformHandle(), offset); }
bool FileHandle::flush() { return isValid() && !_commit(platformHandle()); }
std::optional<uint64_t> FileHandle::size()
{
    if (!isValid()) return std::nullopt;
    auto result = _filelengthi64(platformHandle());
    if (result < 0) return std::nullopt;
    return static_cast<uint64_t>(result);
}
std::optional<uint64_t> FileHandle::seek(int64_t offset, FileSeekOrigin origin)
{
    if (!isValid()) return std::nullopt;
    int nativeOrigin;
    switch (origin) {
    case FileSeekOrigin::Beginning: nativeOrigin = SEEK_SET; break;
    case FileSeekOrigin::Current: nativeOrigin = SEEK_CUR; break;
    case FileSeekOrigin::End: nativeOrigin = SEEK_END; break;
    default: return std::nullopt;
    }
    auto result = _lseeki64(platformHandle(), offset, nativeOrigin);
    if (result < 0) return std::nullopt;
    return static_cast<uint64_t>(result);
}

// FATX/CRT does not provide the stable inode identity expected by this API.
std::optional<PlatformFileID> FileHandle::id() { return std::nullopt; }

MappedFileData::~MappedFileData() = default;
std::optional<MappedFileData> FileHandle::map(MappedFileMode mode, FileOpenMode access)
{
    // Read-only private data can be backed by an owned copy. Shared writable
    // mapping must remain unavailable until writeback and protection exist.
    if (mode != MappedFileMode::Private || access != FileOpenMode::Read || !isValid())
        return std::nullopt;
    auto length = size();
    if (!length || *length > 32u * 1024u * 1024u)
        return std::nullopt;
    if (!*length) return MappedFileData::emptyFile();
    auto position = seek(0, FileSeekOrigin::Current);
    if (!position || !seek(0, FileSeekOrigin::Beginning)) return std::nullopt;
    auto data = readAll();
    if (!seek(*position, FileSeekOrigin::Beginning) || !data) return std::nullopt;
    return MappedFileData(WTF::move(*data));
}

FileHandle openFile(const String& path, FileOpenMode mode, FileAccessPermission, OptionSet<FileLockMode> lock, bool exclusive)
{
    if (path.isEmpty() || lock) return { }; // No pretend interprocess file locks.
    auto bytes = fileSystemRepresentation(path);
    if (!bytes.length()) return { };
    int flags = _O_BINARY;
    switch (mode) {
    case FileOpenMode::Read: flags |= _O_RDONLY; break;
    case FileOpenMode::Truncate: flags |= _O_WRONLY | _O_CREAT | _O_TRUNC; break;
    case FileOpenMode::ReadWrite: flags |= _O_RDWR | _O_CREAT; break;
    default: return { };
    }
    if (exclusive) flags |= _O_CREAT | _O_EXCL;
    int descriptor = -1;
    // XDK's C++ _open overload uses MSVC C++ mangling. _sopen_s is its real
    // C ABI alternative, so no SDK C++ symbol crosses the Clang boundary.
    if (_sopen_s(&descriptor, bytes.data(), flags, _SH_DENYNO, _S_IREAD | _S_IWRITE)) return { };
    return FileHandle::adopt(descriptor);
}

FileHandle createDumpFile(StringView filename, StringView extension, StringView path)
{
    if (path.isEmpty()) {
        auto result = openTemporaryFile(filename, extension);
        return WTF::move(result.second);
    }
    return openFile(pathByAppendingComponent(path, makeString(filename, extension)), FileOpenMode::ReadWrite);
}

} // namespace WTF::FileSystemImpl
