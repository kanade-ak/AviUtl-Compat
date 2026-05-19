#pragma once

#include "WinUtil.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace compat {

struct PeImageInfo {
    bool file_read = false;
    bool valid_pe = false;
    bool is_pe32 = false;
    bool is_pe64 = false;
    bool is_i386 = false;
    uint16_t machine = 0;
    std::string error;
    std::vector<std::string> exports;
    std::vector<std::string> import_dlls;
};

inline bool read_file_all(const std::wstring& path, std::vector<uint8_t>& bytes, std::string& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = wide_to_utf8(last_error_message(GetLastError()));
        return false;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 512LL * 1024LL * 1024LL) {
        error = "failed to get file size or file is too large";
        CloseHandle(file);
        return false;
    }

    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    bool ok = true;
    if (!bytes.empty()) {
        ok = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) != FALSE && read == bytes.size();
    }
    CloseHandle(file);
    if (!ok) {
        error = "failed to read file";
        return false;
    }
    return true;
}

inline bool checked_range(size_t size, uint32_t offset, uint32_t count) {
    return static_cast<size_t>(offset) <= size && static_cast<size_t>(count) <= size - static_cast<size_t>(offset);
}

inline uint32_t rva_to_offset(const std::vector<uint8_t>& bytes, const IMAGE_FILE_HEADER& file_header, const IMAGE_SECTION_HEADER* sections, uint32_t rva) {
    for (int i = 0; i < file_header.NumberOfSections; ++i) {
        const IMAGE_SECTION_HEADER& section = sections[i];
        const uint32_t va = section.VirtualAddress;
        const uint32_t raw = section.PointerToRawData;
        const uint32_t raw_size = section.SizeOfRawData;
        const uint32_t virtual_size = section.Misc.VirtualSize != 0 ? section.Misc.VirtualSize : raw_size;
        const uint32_t span = virtual_size > raw_size ? virtual_size : raw_size;
        if (rva >= va && rva < va + span) {
            const uint32_t offset = raw + (rva - va);
            return checked_range(bytes.size(), offset, 1) ? offset : 0;
        }
    }
    return checked_range(bytes.size(), rva, 1) ? rva : 0;
}

inline std::string read_ascii_z(const std::vector<uint8_t>& bytes, uint32_t offset, size_t max_len = 4096) {
    std::string out;
    for (size_t i = 0; i < max_len && offset + i < bytes.size(); ++i) {
        const char c = static_cast<char>(bytes[offset + i]);
        if (c == '\0') {
            break;
        }
        out.push_back(c);
    }
    return out;
}

inline bool contains_string(const std::vector<std::string>& values, const char* target) {
    for (const auto& value : values) {
        if (value == target) {
            return true;
        }
    }
    return false;
}

inline void append_unique(std::vector<std::string>& values, std::string value) {
    if (value.empty() || contains_string(values, value.c_str())) {
        return;
    }
    values.push_back(std::move(value));
}

inline PeImageInfo read_pe_image_info(const std::wstring& path) {
    PeImageInfo info;
    std::vector<uint8_t> bytes;
    if (!read_file_all(path, bytes, info.error)) {
        return info;
    }
    info.file_read = true;

    if (!checked_range(bytes.size(), 0, sizeof(IMAGE_DOS_HEADER))) {
        info.error = "file is too small for DOS header";
        return info;
    }

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) {
        info.error = "missing MZ signature";
        return info;
    }

    const auto nt_offset = static_cast<uint32_t>(dos->e_lfanew);
    if (!checked_range(bytes.size(), nt_offset, sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER))) {
        info.error = "file is too small for NT headers";
        return info;
    }

    const uint8_t* nt_base = bytes.data() + nt_offset;
    const DWORD signature = *reinterpret_cast<const DWORD*>(nt_base);
    if (signature != IMAGE_NT_SIGNATURE) {
        info.error = "missing PE signature";
        return info;
    }

    const auto* file_header = reinterpret_cast<const IMAGE_FILE_HEADER*>(nt_base + sizeof(DWORD));
    info.valid_pe = true;
    info.machine = file_header->Machine;
    info.is_i386 = file_header->Machine == IMAGE_FILE_MACHINE_I386;

    if (!checked_range(bytes.size(), nt_offset, sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + file_header->SizeOfOptionalHeader)) {
        info.error = "optional header is truncated";
        return info;
    }

    const uint8_t* optional = nt_base + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    const WORD magic = *reinterpret_cast<const WORD*>(optional);
    info.is_pe32 = magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    info.is_pe64 = magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    if (!info.is_pe32 && !info.is_pe64) {
        info.error = "unknown optional header magic";
        return info;
    }

    const auto* sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(optional + file_header->SizeOfOptionalHeader);
    if (!checked_range(bytes.size(), static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(sections) - bytes.data()), sizeof(IMAGE_SECTION_HEADER) * file_header->NumberOfSections)) {
        info.error = "section table is truncated";
        return info;
    }

    const IMAGE_DATA_DIRECTORY* export_dir = nullptr;
    const IMAGE_DATA_DIRECTORY* import_dir = nullptr;
    if (info.is_pe32) {
        const auto* opt = reinterpret_cast<const IMAGE_OPTIONAL_HEADER32*>(optional);
        export_dir = &opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        import_dir = &opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    } else {
        const auto* opt = reinterpret_cast<const IMAGE_OPTIONAL_HEADER64*>(optional);
        export_dir = &opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        import_dir = &opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    }

    if (export_dir->VirtualAddress != 0 && export_dir->Size >= sizeof(IMAGE_EXPORT_DIRECTORY)) {
        const uint32_t export_offset = rva_to_offset(bytes, *file_header, sections, export_dir->VirtualAddress);
        if (export_offset != 0 && checked_range(bytes.size(), export_offset, sizeof(IMAGE_EXPORT_DIRECTORY))) {
            const auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(bytes.data() + export_offset);
            const uint32_t names_offset = rva_to_offset(bytes, *file_header, sections, exp->AddressOfNames);
            if (names_offset != 0 && checked_range(bytes.size(), names_offset, sizeof(uint32_t) * exp->NumberOfNames)) {
                const auto* names = reinterpret_cast<const uint32_t*>(bytes.data() + names_offset);
                for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
                    const uint32_t name_offset = rva_to_offset(bytes, *file_header, sections, names[i]);
                    if (name_offset != 0) {
                        append_unique(info.exports, read_ascii_z(bytes, name_offset));
                    }
                }
            }
        }
    }

    if (import_dir->VirtualAddress != 0 && import_dir->Size >= sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        const uint32_t import_offset = rva_to_offset(bytes, *file_header, sections, import_dir->VirtualAddress);
        if (import_offset != 0) {
            for (uint32_t offset = import_offset; checked_range(bytes.size(), offset, sizeof(IMAGE_IMPORT_DESCRIPTOR)); offset += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
                const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(bytes.data() + offset);
                if (desc->OriginalFirstThunk == 0 && desc->FirstThunk == 0 && desc->Name == 0) {
                    break;
                }
                const uint32_t name_offset = rva_to_offset(bytes, *file_header, sections, desc->Name);
                if (name_offset != 0) {
                    append_unique(info.import_dlls, read_ascii_z(bytes, name_offset));
                }
            }
        }
    }

    return info;
}

} // namespace compat

