// Implements shared cache-root identity and atomic CacheInfo compatibility handling.
#if defined(MODLOADER_CLIENT_BUILD)

#include "CacheRoot.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <string>

#include <windows.h>
#include <bcrypt.h>
#include <winver.h>

#pragma comment(lib, "bcrypt.lib")

namespace Services::CacheRoot
{
    namespace
    {
        constexpr char kCacheInfoMagic[8] = {'M', 'M', 'C', 'A', 'C', 'H', 'E', '1'};
    }

    /** Normalizes and admits the application root only after cache owners invalidate as required. */
    bool CacheRoot::Initialize(const std::filesystem::path& applicationRoot,
        const std::filesystem::path& executablePath, bool forceClear,
        ClearCaches clearCaches, const char*& failure)
    {
        std::filesystem::path normalizedApplicationRoot;
        _admitted.store(false, std::memory_order_release);
        _exitClearAttempted = false;
        _exitClearSucceeded = false;
        failure = nullptr;
        if (!MakeExtendedPath(applicationRoot, normalizedApplicationRoot))
        {
            failure = "absolute extended cache root normalization";
            return false;
        }

        Digest digest{};
        if (!CalculateExecutableFingerprint(executablePath, digest))
        {
            const bool admitted = HandleFingerprintFailure(normalizedApplicationRoot, clearCaches, failure);
            _admitted.store(admitted, std::memory_order_release);
            return admitted;
        }

        const CacheInfo current = MakeInfo(digest);
        const auto infoPath = normalizedApplicationRoot / L"CacheInfo";
        CacheInfo stored{};
        const bool incompatible = forceClear || !ReadInfo(infoPath, stored) ||
            stored.ExecutableDigest != digest;
        const bool graphicsChanged = !incompatible &&
            stored.GraphicsRevision != GraphicsRevision;
        if (incompatible || graphicsChanged)
        {
            if (!ReplaceIncompatibleCaches(normalizedApplicationRoot, current, clearCaches,
                incompatible, failure))
            {
                return false;
            }
        }

        _admitted.store(true, std::memory_order_release);
        return true;
    }

    /** Closes shared admission and performs one configured clear after plugin owners drain their work. */
    bool CacheRoot::ClearOnExit(bool clearOnExit, bool fileOperationsDrained,
        ClearCaches clearCaches, bool& clearAttempted)
    {
        clearAttempted = false;
        _admitted.store(false, std::memory_order_release);
        if (_exitClearAttempted)
        {
            return _exitClearSucceeded;
        }
        if (!clearOnExit)
        {
            return true;
        }
        if (!fileOperationsDrained)
        {
            return false;
        }

        _exitClearAttempted = true;
        clearAttempted = true;
        _exitClearSucceeded = clearCaches != nullptr && clearCaches();
        return _exitClearSucceeded;
    }

    /** Returns whether root compatibility has admitted the current plugin lifetime. */
    bool CacheRoot::IsAdmitted() const noexcept
    {
        return _admitted.load(std::memory_order_acquire);
    }

    /** Resets only lifecycle state; cache files and their owners are left untouched. */
    void CacheRoot::Reset() noexcept
    {
        _admitted.store(false, std::memory_order_release);
        _exitClearAttempted = false;
        _exitClearSucceeded = false;
    }

    /** Converts an absolute normalized filesystem path to the existing extended Windows form. */
    bool CacheRoot::MakeExtendedPath(const std::filesystem::path& absolute,
        std::filesystem::path& output)
    {
        std::filesystem::path normalized = absolute;
        normalized.make_preferred();
        normalized = normalized.lexically_normal();
        if (!normalized.is_absolute())
        {
            return false;
        }

        std::wstring text = normalized.wstring();
        if (text.compare(0, 4, L"\\\\.\\") == 0)
        {
            return false;
        }
        if (text.compare(0, 4, L"\\\\?\\") == 0)
        {
            output = std::filesystem::path(std::move(text));
            return true;
        }

        text = text.compare(0, 2, L"\\\\") == 0
            ? L"\\\\?\\UNC\\" + text.substr(2)
            : L"\\\\?\\" + text;
        output = std::filesystem::path(std::move(text));
        return true;
    }

    /** Reads the file length from one handle and returns an error-coded failure when unavailable. */
    std::uintmax_t CacheRoot::FileSize(const std::filesystem::path& path,
        std::error_code& error) noexcept
    {
        const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
            return std::uintmax_t(-1);
        }

        LARGE_INTEGER length{};
        const bool sized = GetFileSizeEx(file, &length) != FALSE;
        const DWORD code = sized ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (!sized || length.QuadPart < 0)
        {
            error = std::error_code(static_cast<int>(sized ? ERROR_INVALID_DATA : code),
                std::system_category());
            return std::uintmax_t(-1);
        }

        error.clear();
        return static_cast<std::uintmax_t>(length.QuadPart);
    }

    /** Reads one bounded byte range without trusting mapped PE offsets. */
    bool CacheRoot::ReadBytes(const std::uint8_t* data, std::size_t size,
        std::size_t offset, void* output, std::size_t bytes)
    {
        if (data == nullptr || output == nullptr || offset > size || bytes > size - offset)
        {
            return false;
        }
        std::memcpy(output, data + offset, bytes);
        return true;
    }

    /** Reads one bounded little-endian 16-bit VERSIONINFO field. */
    bool CacheRoot::ReadWord(const std::uint8_t* data, std::size_t size,
        std::size_t offset, std::uint16_t& value)
    {
        return ReadBytes(data, size, offset, &value, sizeof(value));
    }

    /** Checks root VERSIONINFO identity and its permitted resource alignment padding. */
    bool CacheRoot::ValidateRootVersionBlock(const std::uint8_t* data, std::size_t size,
        const VersionBlock& block)
    {
        constexpr wchar_t rootKey[] = L"VS_VERSION_INFO";
        std::size_t keyEnd = block.Start + 6;
        std::uint16_t keyWord = 1;
        while (keyEnd + 2 <= block.End && ReadWord(data, size, keyEnd, keyWord) && keyWord != 0)
        {
            keyEnd += 2;
        }
        if (block.Type != 0 || keyEnd + 2 - (block.Start + 6) != sizeof(rootKey) ||
            std::memcmp(data + block.Start + 6, rootKey, sizeof(rootKey)) != 0 ||
            (block.ValueBytes != 0 && block.ValueBytes != sizeof(VS_FIXEDFILEINFO)))
        {
            return false;
        }

        if (block.ValueBytes != 0)
        {
            VS_FIXEDFILEINFO fixed{};
            std::memcpy(&fixed, data + block.Value, sizeof(fixed));
            if (fixed.dwSignature != VS_FFI_SIGNATURE)
            {
                return false;
            }
        }

        if (size - block.End > 3)
        {
            return false;
        }
        for (std::size_t index = block.End; index < size; ++index)
        {
            if (data[index] != 0)
            {
                return false;
            }
        }
        return true;
    }

    /** Validates one VERSIONINFO node and appends its children to the explicit traversal stack. */
    bool CacheRoot::ValidateVersionBlock(const std::uint8_t* data, std::size_t size,
        std::size_t start, std::size_t limit,
        std::vector<std::pair<std::size_t, std::size_t>>& pending)
    {
        VersionBlock block{};
        return ReadVersionBlock(data, size, start, limit, block) &&
            AppendVersionChildren(data, size, block, pending);
    }

    /** Parses one bounded VERSIONINFO node and checks its value rules. */
    bool CacheRoot::ReadVersionBlock(const std::uint8_t* data, std::size_t size,
        std::size_t start, std::size_t limit, VersionBlock& block)
    {
        std::uint16_t length = 0;
        std::uint16_t valueLength = 0;
        std::uint16_t type = 0;
        if (limit > size || limit - start < 6 || !ReadWord(data, size, start, length) ||
            !ReadWord(data, size, start + 2, valueLength) || !ReadWord(data, size, start + 4, type) ||
            length < 8 || length > limit - start || type > 1)
        {
            return false;
        }

        block.Start = start;
        block.End = start + length;
        block.Type = type;
        std::size_t key = start + 6;
        std::uint16_t keyWord = 0;
        while (key + 2 <= block.End && ReadWord(data, size, key, keyWord) && keyWord != 0)
        {
            key += 2;
        }
        if (key + 2 > block.End || !ReadWord(data, size, key, keyWord) || keyWord != 0)
        {
            return false;
        }
        key += 2;
        block.Value = (std::min)((key + 3) & ~std::size_t(3), block.End);
        block.ValueBytes = static_cast<std::size_t>(valueLength) * (type == 1 ? 2 : 1);
        if (block.ValueBytes > block.End - block.Value)
        {
            return false;
        }
        if (start == 0 && !ValidateRootVersionBlock(data, size, block))
        {
            return false;
        }

        if (type == 1 && block.ValueBytes != 0)
        {
            std::uint16_t terminator = 1;
            if (!ReadWord(data, size, block.Value + block.ValueBytes - 2, terminator) || terminator != 0)
            {
                return false;
            }
        }
        return true;
    }

    /** Validates and queues the child VERSIONINFO nodes covered by one parsed block. */
    bool CacheRoot::AppendVersionChildren(const std::uint8_t* data, std::size_t size,
        const VersionBlock& block, std::vector<std::pair<std::size_t, std::size_t>>& pending)
    {
        const std::size_t children = (block.Value + block.ValueBytes + 3) & ~std::size_t(3);
        for (std::size_t child = children; child < block.End;)
        {
            std::uint16_t childLength = 0;
            if (block.End - child < 8 || child > size || !ReadWord(data, size, child, childLength) ||
                childLength < 8 || childLength > block.End - child)
            {
                return false;
            }
            pending.emplace_back(child, child + childLength);
            child = (child + childLength + 3) & ~std::size_t(3);
        }
        return true;
    }

    /** Validates all nested VERSIONINFO blocks while retaining unknown keys and values as valid data. */
    bool CacheRoot::ValidVersionInfo(const std::uint8_t* data, std::size_t size)
    {
        if (data == nullptr || size < 6)
        {
            return false;
        }
        std::vector<std::pair<std::size_t, std::size_t>> pending{{0, size}};
        while (!pending.empty())
        {
            const auto [start, limit] = pending.back();
            pending.pop_back();
            if (!ValidateVersionBlock(data, size, start, limit, pending))
            {
                return false;
            }
        }
        return true;
    }

    /** Maps the exact PE32+ resource directory used by the historical fingerprint algorithm. */
    bool CacheRoot::ReadResourceImage(const std::uint8_t* file, std::size_t size,
        ResourceImage& image)
    {
        IMAGE_DOS_HEADER dos{};
        DWORD signature = 0;
        IMAGE_FILE_HEADER header{};
        IMAGE_OPTIONAL_HEADER64 optional{};
        if (!ReadBytes(file, size, 0, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew <= 0 || !ReadBytes(file, size, static_cast<std::size_t>(dos.e_lfanew),
                &signature, sizeof(signature)) || signature != IMAGE_NT_SIGNATURE ||
            !ReadBytes(file, size, static_cast<std::size_t>(dos.e_lfanew) + 4, &header, sizeof(header)) ||
            header.SizeOfOptionalHeader < sizeof(optional) ||
            !ReadBytes(file, size, static_cast<std::size_t>(dos.e_lfanew) + 4 + sizeof(header),
                &optional, sizeof(optional)) || optional.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            optional.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_RESOURCE)
        {
            return false;
        }

        image.File = file;
        image.FileBytes = size;
        image.SectionHeadersOffset = static_cast<std::size_t>(dos.e_lfanew) + 4 + sizeof(header) +
            header.SizeOfOptionalHeader;
        image.SectionCount = header.NumberOfSections;
        const auto& directory = optional.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
        if (directory.VirtualAddress == 0 || directory.Size == 0 ||
            !ResolveResourceOffset(image, directory.VirtualAddress, directory.Size, image.RootOffset))
        {
            return false;
        }
        image.DirectoryBytes = directory.Size;
        return true;
    }

    /** Maps an RVA range into raw file bytes through one validated PE section entry. */
    bool CacheRoot::ResolveResourceOffset(const ResourceImage& image, std::uint32_t rva,
        std::size_t bytes, std::size_t& offset)
    {
        for (unsigned index = 0; index < image.SectionCount; ++index)
        {
            IMAGE_SECTION_HEADER section{};
            const std::size_t sectionOffset = image.SectionHeadersOffset +
                static_cast<std::size_t>(index) * sizeof(section);
            if (!ReadBytes(image.File, image.FileBytes, sectionOffset, &section, sizeof(section)))
            {
                return false;
            }
            if (rva < section.VirtualAddress)
            {
                continue;
            }
            const std::size_t relative = static_cast<std::size_t>(rva - section.VirtualAddress);
            if (relative > section.SizeOfRawData || bytes > section.SizeOfRawData - relative)
            {
                continue;
            }
            offset = static_cast<std::size_t>(section.PointerToRawData) + relative;
            return offset <= image.FileBytes && bytes <= image.FileBytes - offset;
        }
        return false;
    }

    /** Reads and validates all entries in one resource directory. */
    bool CacheRoot::ReadResourceEntries(const ResourceImage& image, std::uint32_t offset,
        std::vector<ResourceDirectoryEntry>& entries)
    {
        const std::uint8_t* directoryBytes = image.File + image.RootOffset;
        IMAGE_RESOURCE_DIRECTORY directory{};
        if (!ReadBytes(directoryBytes, image.DirectoryBytes, offset, &directory, sizeof(directory)))
        {
            return false;
        }
        const std::size_t count = static_cast<std::size_t>(directory.NumberOfNamedEntries) +
            directory.NumberOfIdEntries;
        const std::size_t begin = static_cast<std::size_t>(offset) + sizeof(directory);
        if (begin > image.DirectoryBytes ||
            count > (image.DirectoryBytes - begin) / sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY))
        {
            return false;
        }
        entries.resize(count);
        for (std::size_t index = 0; index < count; ++index)
        {
            IMAGE_RESOURCE_DIRECTORY_ENTRY source{};
            if (!ReadBytes(directoryBytes, image.DirectoryBytes,
                begin + index * sizeof(source), &source, sizeof(source)))
            {
                return false;
            }
            entries[index].Name = source.Name;
            entries[index].OffsetToData = source.OffsetToData;
            entries[index].Id = source.Id;
            entries[index].NameIsString = source.NameIsString != 0;
            entries[index].DataIsDirectory = source.DataIsDirectory != 0;
        }
        return true;
    }

    /** Preserves numeric or named resource identity from the exact resource directory entry. */
    bool CacheRoot::ReadVersionResourceName(const ResourceImage& image,
        const ResourceDirectoryEntry& nameEntry, VersionResource& resource)
    {
        resource.Named = nameEntry.NameIsString != 0;
        if (!resource.Named)
        {
            if (nameEntry.Name > UINT16_MAX)
            {
                return false;
            }
            resource.Id = nameEntry.Id;
            return true;
        }

        WORD length = 0;
        const std::size_t nameOffset = nameEntry.Name & 0x7FFFFFFFu;
        const std::uint8_t* directoryBytes = image.File + image.RootOffset;
        if (!ReadBytes(directoryBytes, image.DirectoryBytes, nameOffset, &length, sizeof(length)))
        {
            return false;
        }
        const std::size_t nameStart = nameOffset + sizeof(length);
        const std::size_t nameBytes = static_cast<std::size_t>(length) * sizeof(wchar_t);
        if (nameStart > image.DirectoryBytes || nameBytes > image.DirectoryBytes - nameStart)
        {
            return false;
        }
        resource.Name.resize(length);
        std::memcpy(resource.Name.data(), directoryBytes + nameStart, nameBytes);
        return true;
    }

    /** Validates one exact language leaf and appends its VERSIONINFO bytes. */
    bool CacheRoot::AppendVersionLanguage(const ResourceImage& image,
        const ResourceDirectoryEntry& languageEntry, VersionResource& resource,
        std::vector<VersionResource>& resources)
    {
        const std::uint8_t* directoryBytes = image.File + image.RootOffset;
        IMAGE_RESOURCE_DATA_ENTRY leaf{};
        std::size_t dataOffset = 0;
        if (languageEntry.NameIsString || languageEntry.Name > UINT16_MAX || languageEntry.DataIsDirectory ||
            !ReadBytes(directoryBytes, image.DirectoryBytes,
                languageEntry.OffsetToData & 0x7FFFFFFFu, &leaf, sizeof(leaf)) ||
            leaf.Size == 0 || !ResolveResourceOffset(image, leaf.OffsetToData, leaf.Size, dataOffset) ||
            !ValidVersionInfo(image.File + dataOffset, leaf.Size))
        {
            return false;
        }
        resource.Language = languageEntry.Id;
        resource.CodePage = leaf.CodePage;
        resource.Data = image.File + dataOffset;
        resource.Size = leaf.Size;
        resources.push_back(resource);
        return true;
    }

    /** Appends every language resource under one RT_VERSION name entry. */
    bool CacheRoot::AppendVersionName(const ResourceImage& image,
        const ResourceDirectoryEntry& nameEntry, std::vector<VersionResource>& resources)
    {
        std::vector<ResourceDirectoryEntry> languages;
        if (!nameEntry.DataIsDirectory || !ReadResourceEntries(
            image, nameEntry.OffsetToData & 0x7FFFFFFFu, languages) ||
            languages.empty())
        {
            return false;
        }
        VersionResource resource{};
        if (!ReadVersionResourceName(image, nameEntry, resource))
        {
            return false;
        }
        for (const auto& language : languages)
        {
            if (!AppendVersionLanguage(image, language, resource, resources))
            {
                return false;
            }
        }
        return true;
    }

    /** Walks only the executable RT_VERSION directory and validates every language leaf. */
    bool CacheRoot::ReadVersionResources(const std::uint8_t* file, std::size_t size,
        std::vector<VersionResource>& resources)
    {
        ResourceImage image{};
        std::vector<ResourceDirectoryEntry> types;
        if (!ReadResourceImage(file, size, image) || !ReadResourceEntries(image, 0, types))
        {
            return false;
        }
        bool found = false;
        for (const auto& type : types)
        {
            if (type.NameIsString || type.Id != reinterpret_cast<ULONG_PTR>(RT_VERSION))
            {
                continue;
            }
            if (found || !type.DataIsDirectory)
            {
                return false;
            }
            found = true;
            std::vector<ResourceDirectoryEntry> names;
            if (!ReadResourceEntries(image, type.OffsetToData & 0x7FFFFFFFu, names))
            {
                return false;
            }
            for (const auto& name : names)
            {
                if (!AppendVersionName(image, name, resources))
                {
                    return false;
                }
            }
        }
        return found && !resources.empty();
    }

    /** Adds one raw byte range to BCrypt's current SHA-256 stream. */
    bool CacheRoot::HashBytes(void* hash, const void* data, std::uint32_t size)
    {
        return BCryptHashData(hash, const_cast<PUCHAR>(static_cast<const std::uint8_t*>(data)), size, 0) >= 0;
    }

    /** Adds one integer as four little-endian bytes to the historical hash stream. */
    bool CacheRoot::HashNumber(void* hash, std::uint32_t value)
    {
        const std::uint8_t encoded[] = {
            static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8),
            static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
        return HashBytes(hash, encoded, sizeof(encoded));
    }

    /** Adds one named/numeric resource identity and exact VERSIONINFO bytes to the hash. */
    bool CacheRoot::HashVersionResource(void* hash, const VersionResource& resource)
    {
        if (resource.Name.size() > UINT32_MAX / sizeof(wchar_t) ||
            !HashNumber(hash, resource.Named ? 1 : 0) || !HashNumber(hash, resource.Id) ||
            !HashNumber(hash, static_cast<std::uint32_t>(resource.Name.size())))
        {
            return false;
        }
        const std::uint32_t nameBytes = static_cast<std::uint32_t>(
            resource.Name.size() * sizeof(wchar_t));
        if (resource.Named && !HashBytes(hash, resource.Name.data(), nameBytes))
        {
            return false;
        }
        return HashNumber(hash, resource.Language) && HashNumber(hash, resource.CodePage) &&
            HashNumber(hash, resource.Size) && HashBytes(hash, resource.Data, resource.Size);
    }

    /** Sorts by the historical identity fields and rejects duplicate language records. */
    bool CacheRoot::SortAndValidateVersionResources(std::vector<VersionResource>& resources)
    {
        std::sort(resources.begin(), resources.end(), [](const VersionResource& left, const VersionResource& right)
        {
            if (left.Named != right.Named)
            {
                return left.Named < right.Named;
            }
            if (left.Named && left.Name != right.Name)
            {
                return left.Name < right.Name;
            }
            if (!left.Named && left.Id != right.Id)
            {
                return left.Id < right.Id;
            }
            return left.Language < right.Language;
        });
        for (std::size_t index = 1; index < resources.size(); ++index)
        {
            const auto& previous = resources[index - 1];
            const auto& current = resources[index];
            if (previous.Named == current.Named && previous.Id == current.Id &&
                previous.Name == current.Name && previous.Language == current.Language)
            {
                return false;
            }
        }
        return true;
    }

    /** Preserves sorted record order and the historical MiniMap VERSIONINFO hash domain. */
    bool CacheRoot::HashVersionResources(std::vector<VersionResource>& resources, Digest& digest)
    {
        if (!SortAndValidateVersionResources(resources))
        {
            return false;
        }
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) < 0)
        {
            if (algorithm != nullptr)
            {
                BCryptCloseAlgorithmProvider(algorithm, 0);
            }
            return false;
        }
        constexpr char domain[] = "MiniMap VERSIONINFO";
        bool success = resources.size() <= UINT32_MAX && HashBytes(hash, domain, sizeof(domain)) &&
            HashNumber(hash, static_cast<std::uint32_t>(resources.size()));
        for (const auto& resource : resources)
        {
            if (!success || !HashVersionResource(hash, resource))
            {
                success = false;
                break;
            }
        }
        if (success)
        {
            success = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
        }
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return success;
    }

    /** Calculates a path-specific VERSIONINFO digest without process-global fingerprint memoization. */
    bool CacheRoot::CalculateExecutableFingerprint(const std::filesystem::path& executablePath,
        Digest& output)
    {
        output = {};
        std::filesystem::path executable;
        if (!MakeExtendedPath(executablePath, executable))
        {
            return false;
        }
        const HANDLE file = CreateFileW(executable.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        LARGE_INTEGER length{};
        const bool sized = GetFileSizeEx(file, &length) && length.QuadPart > 0 &&
            static_cast<std::uint64_t>(length.QuadPart) <= SIZE_MAX;
        const HANDLE mapping = sized ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
        const auto* data = mapping != nullptr
            ? static_cast<const std::uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0))
            : nullptr;
        if (data == nullptr)
        {
            if (mapping != nullptr)
            {
                CloseHandle(mapping);
            }
            CloseHandle(file);
            return false;
        }

        bool success = false;
        try
        {
            std::vector<VersionResource> resources;
            success = ReadVersionResources(data, static_cast<std::size_t>(length.QuadPart), resources) &&
                HashVersionResources(resources, output);
        }
        catch (...)
        {
            success = false;
        }
        UnmapViewOfFile(data);
        CloseHandle(mapping);
        CloseHandle(file);
        if (!success)
        {
            output = {};
        }
        return success;
    }

    /** Builds the packed root metadata with the unchanged serialization identifiers. */
    CacheRoot::CacheInfo CacheRoot::MakeInfo(const Digest& digest)
    {
        CacheInfo info{};
        std::memcpy(info.Magic, kCacheInfoMagic, sizeof(kCacheInfoMagic));
        info.FormatVersion = 1;
        info.ExecutableDigest = digest;
        info.GraphicsRevision = GraphicsRevision;
        return info;
    }

    /** Reads exact-size CacheInfo and validates its historical magic and format version. */
    bool CacheRoot::ReadInfo(const std::filesystem::path& path, CacheInfo& output)
    {
        output = {};
        std::error_code error;
        if (FileSize(path, error) != sizeof(CacheInfo) || error)
        {
            return false;
        }
        std::ifstream stream(path, std::ios::binary);
        stream.read(reinterpret_cast<char*>(&output), sizeof(output));
        return stream && !std::memcmp(output.Magic, kCacheInfoMagic, sizeof(kCacheInfoMagic)) &&
            output.FormatVersion == 1;
    }

    /** Writes a sibling temporary and publishes CacheInfo with replace/write-through semantics. */
    bool CacheRoot::WriteInfo(const std::filesystem::path& path, const CacheInfo& info)
    {
        const std::filesystem::path temporary = path.wstring() + L".tmp";
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            stream.write(reinterpret_cast<const char*>(&info), sizeof(info));
            stream.close();
            if (!stream)
            {
                std::error_code error;
                std::filesystem::remove(temporary, error);
                return false;
            }
        }
        if (MoveFileExW(temporary.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            return true;
        }
        std::error_code error;
        std::filesystem::remove(temporary, error);
        return false;
    }

    /** Clears both service-owned cache subtrees and retains the caller's established error text. */
    bool CacheRoot::ClearOwnedCaches(ClearCaches clearCaches, const char* failureDescription,
        const char*& failure)
    {
        if (clearCaches != nullptr && clearCaches())
        {
            return true;
        }
        failure = failureDescription;
        return false;
    }

    /** Preserves startup behavior when executable identity cannot be calculated. */
    bool CacheRoot::HandleFingerprintFailure(const std::filesystem::path& applicationRoot,
        ClearCaches clearCaches, const char*& failure)
    {
        if (!ClearOwnedCaches(clearCaches, "terrain cache invalidation failed", failure))
        {
            return false;
        }
        std::error_code error;
        std::filesystem::remove(applicationRoot / L"CacheInfo", error);
        if (error)
        {
            failure = "stale root CacheInfo removal failed";
            return false;
        }
        return true;
    }

    /** Clears owner subtrees before replacing root metadata after an identity/revision mismatch. */
    bool CacheRoot::ReplaceIncompatibleCaches(const std::filesystem::path& applicationRoot,
        const CacheInfo& current, ClearCaches clearCaches, bool executableChanged,
        const char*& failure)
    {
        const char* invalidationFailure = executableChanged
            ? "terrain cache invalidation failed"
            : "graphics cache invalidation failed";
        if (!ClearOwnedCaches(clearCaches, invalidationFailure, failure))
        {
            return false;
        }
        std::error_code error;
        std::filesystem::create_directories(applicationRoot, error);
        if (error || !WriteInfo(applicationRoot / L"CacheInfo", current))
        {
            failure = "root CacheInfo write failed";
            return false;
        }
        return true;
    }
}

#endif
