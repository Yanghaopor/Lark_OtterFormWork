#pragma once
// ============================================================
//  TextFileIO — 文本文件读写与编码嗅探
//
//  设计要点：
//   1. 中文用户的存量 txt 大量是 GBK，无 BOM 时必须先校验 UTF-8
//      合法性，不合法才按 GBK 解 —— 少了这条打开老文件就是乱码
//   2. 行尾统一成 LF 存进内存，保存时按载入时探测到的原样还原
//   3. 自动保存写旁路文件再 MoveFileExW 原子替换，避免写一半崩了
//      两头空
// ============================================================
#include <Windows.h>
#include <commdlg.h>   // WIN32_LEAN_AND_MEAN 会排掉它，文件对话框要显式引

#include <string>
#include <vector>
#include <cstdio>
#include <cwchar>

namespace Otter::Text
{

// ============================================================
//  文本编码与行尾
// ============================================================
enum class TextEncoding : uint8_t
{
    Utf8,        // 无 BOM
    Utf8Bom,
    Utf16Le,
    Utf16Be,
    Gbk
};

enum class LineEnding : uint8_t
{
    Lf,     // \n     —— Unix
    CrLf,   // \r\n   —— Windows（中文写作软件的主流）
    Cr      // \r     —— 老 Mac
};

inline const wchar_t* encoding_name(TextEncoding e)
{
    switch (e) {
    case TextEncoding::Utf8:    return L"UTF-8";
    case TextEncoding::Utf8Bom: return L"UTF-8 BOM";
    case TextEncoding::Utf16Le: return L"UTF-16 LE";
    case TextEncoding::Utf16Be: return L"UTF-16 BE";
    case TextEncoding::Gbk:     return L"GBK";
    default:                    return L"UTF-8";
    }
}

// 保存时的实际目标编码：UTF-16 LE 保持原格式，UTF-8 BOM 保留 BOM，
// 其余输入（包括 GBK / UTF-16 BE）统一转为 UTF-8。
inline TextEncoding save_encoding_for(TextEncoding source)
{
    if (source == TextEncoding::Utf16Le) return TextEncoding::Utf16Le;
    if (source == TextEncoding::Utf8Bom) return TextEncoding::Utf8Bom;
    return TextEncoding::Utf8;
}

// 状态栏显示用：左侧是载入时识别到的源编码，右侧是保存时的目标编码。
inline std::wstring encoding_conversion_name(TextEncoding source)
{
    std::wstring result = encoding_name(source);
    result += L" → ";
    result += encoding_name(save_encoding_for(source));
    return result;
}

inline const wchar_t* line_ending_name(LineEnding e)
{
    switch (e) {
    case LineEnding::CrLf: return L"CRLF";
    case LineEnding::Cr:   return L"CR";
    default:               return L"LF";
    }
}

// ============================================================
//  载入结果
// ============================================================
struct LoadResult
{
    bool         ok = false;
    std::wstring text;
    TextEncoding encoding   = TextEncoding::Utf8;
    LineEnding   lineEnding = LineEnding::CrLf;
    std::wstring error;
};

// ============================================================
//  UTF-8 合法性校验 —— 判定无 BOM 文件是 UTF-8 还是 GBK 的依据
// ============================================================
inline bool is_valid_utf8(const std::vector<char>& bytes)
{
    size_t i = 0;
    size_t n = bytes.size();
    bool sawMultiByte = false;

    while (i < n) {
        unsigned char c = static_cast<unsigned char>(bytes[i]);

        if (c < 0x80u) { ++i; continue; }

        int extra = 0;
        if      ((c & 0xE0u) == 0xC0u) { extra = 1; if (c < 0xC2u) return false; }
        else if ((c & 0xF0u) == 0xE0u) { extra = 2; }
        else if ((c & 0xF8u) == 0xF0u) { extra = 3; if (c > 0xF4u) return false; }
        else return false;   // 0x80-0xBF 开头或 0xF5+ 都不合法

        if (i + static_cast<size_t>(extra) >= n) return false;

        for (int k = 1; k <= extra; ++k) {
            unsigned char cc = static_cast<unsigned char>(bytes[i + static_cast<size_t>(k)]);
            if ((cc & 0xC0u) != 0x80u) return false;
        }

        sawMultiByte = true;
        i += static_cast<size_t>(extra) + 1u;
    }

    // 纯 ASCII 也算合法 UTF-8（此时 GBK 解码结果相同，无所谓）
    (void)sawMultiByte;
    return true;
}

// ============================================================
//  字节 -> 宽字符
// ============================================================
inline std::wstring decode_bytes(const std::vector<char>& bytes,
                                 size_t offset, UINT codePage)
{
    if (offset >= bytes.size()) return std::wstring();

    const char* p = bytes.data() + offset;
    int len = static_cast<int>(bytes.size() - offset);

    int need = MultiByteToWideChar(codePage, 0, p, len, nullptr, 0);
    if (need <= 0) return std::wstring();

    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(codePage, 0, p, len, &out[0], need);
    return out;
}

// ============================================================
//  行尾探测与归一
// ============================================================
inline LineEnding detect_line_ending(const std::wstring& s)
{
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            return (i + 1u < s.size() && s[i + 1u] == L'\n')
                       ? LineEnding::CrLf : LineEnding::Cr;
        }
        if (s[i] == L'\n') return LineEnding::Lf;
    }
    return LineEnding::CrLf;   // 没有换行时按 Windows 习惯
}

// 统一成 LF（内存里只存 LF，渲染和编辑都简单）
inline std::wstring normalize_to_lf(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            if (i + 1u < s.size() && s[i + 1u] == L'\n') ++i;   // 吞掉 \r\n 的 \r
            out.push_back(L'\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

// 从 LF 还原成目标行尾
inline std::wstring denormalize_from_lf(const std::wstring& s, LineEnding le)
{
    if (le == LineEnding::Lf) return s;

    std::wstring out;
    out.reserve(s.size() + s.size() / 16u);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n') {
            if (le == LineEnding::CrLf) { out.push_back(L'\r'); out.push_back(L'\n'); }
            else                        { out.push_back(L'\r'); }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

// ============================================================
//  读原始字节
// ============================================================
inline bool read_all_bytes(const std::wstring& path, std::vector<char>& out,
                           std::wstring& error)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = L"无法打开文件";
        return false;
    }

    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size)) {
        CloseHandle(h);
        error = L"无法读取文件大小";
        return false;
    }

    // 上限 256MB，超过的当异常输入拒掉（写作文档远不该这么大）
    if (size.QuadPart > 268435456LL) {
        CloseHandle(h);
        error = L"文件过大（超过 256MB）";
        return false;
    }

    out.resize(static_cast<size_t>(size.QuadPart));
    if (out.empty()) { CloseHandle(h); return true; }

    // ReadFile 单次上限 4GB，这里已经限到 256MB，一次读完即可
    DWORD got = 0;
    BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    CloseHandle(h);

    if (!ok) { error = L"读取文件失败"; return false; }
    out.resize(static_cast<size_t>(got));
    return true;
}

// ============================================================
//  载入文本（自动嗅探编码）
// ============================================================
inline LoadResult load_text_file(const std::wstring& path)
{
    LoadResult r;

    std::vector<char> bytes;
    if (!read_all_bytes(path, bytes, r.error)) return r;

    if (bytes.empty()) {
        r.ok = true;
        r.encoding = TextEncoding::Utf8;
        r.lineEnding = LineEnding::CrLf;
        return r;
    }

    size_t n = bytes.size();
    unsigned char b0 = static_cast<unsigned char>(bytes[0]);
    unsigned char b1 = n > 1u ? static_cast<unsigned char>(bytes[1]) : 0u;
    unsigned char b2 = n > 2u ? static_cast<unsigned char>(bytes[2]) : 0u;

    std::wstring raw;

    // ── 1. BOM 判定 ──
    if (n >= 3u && b0 == 0xEFu && b1 == 0xBBu && b2 == 0xBFu) {
        r.encoding = TextEncoding::Utf8Bom;
        raw = decode_bytes(bytes, 3u, CP_UTF8);
    }
    else if (n >= 2u && b0 == 0xFFu && b1 == 0xFEu) {
        r.encoding = TextEncoding::Utf16Le;
        size_t count = (n - 2u) / 2u;
        raw.assign(reinterpret_cast<const wchar_t*>(bytes.data() + 2), count);
    }
    else if (n >= 2u && b0 == 0xFEu && b1 == 0xFFu) {
        r.encoding = TextEncoding::Utf16Be;
        size_t count = (n - 2u) / 2u;
        raw.resize(count);
        const unsigned char* p = reinterpret_cast<const unsigned char*>(bytes.data() + 2);
        for (size_t i = 0; i < count; ++i) {
            // 大端：高字节在前，手动交换
            raw[i] = static_cast<wchar_t>((static_cast<unsigned>(p[i * 2u]) << 8)
                                        | static_cast<unsigned>(p[i * 2u + 1u]));
        }
    }
    // ── 2. 无 BOM：先验 UTF-8，不合法才按 GBK ──
    else if (is_valid_utf8(bytes)) {
        r.encoding = TextEncoding::Utf8;
        raw = decode_bytes(bytes, 0u, CP_UTF8);
    }
    else {
        r.encoding = TextEncoding::Gbk;
        raw = decode_bytes(bytes, 0u, 936u);   // 936 = GBK
        if (raw.empty()) {
            // GBK 也解不出来，退回 UTF-8 尽力而为
            r.encoding = TextEncoding::Utf8;
            raw = decode_bytes(bytes, 0u, CP_UTF8);
        }
    }

    r.lineEnding = detect_line_ending(raw);
    r.text = normalize_to_lf(raw);
    r.ok = true;
    return r;
}

// ============================================================
//  写原始字节（先写临时文件再原子替换）
// ============================================================
inline bool write_all_bytes_atomic(const std::wstring& path,
                                   const void* data, size_t size,
                                   std::wstring& error)
{
    std::wstring tmp = path + L".tmp";

    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = L"无法创建临时文件";
        return false;
    }

    bool ok = true;
    if (size > 0u) {
        DWORD written = 0;
        if (!WriteFile(h, data, static_cast<DWORD>(size), &written, nullptr)
            || written != static_cast<DWORD>(size)) {
            ok = false;
            error = L"写入失败";
        }
    }

    // 落盘后再替换，掉电也不会得到一个半截文件
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);

    if (!ok) { DeleteFileW(tmp.c_str()); return false; }

    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        error = L"替换目标文件失败";
        return false;
    }
    return true;
}

// ============================================================
//  保存文本
// ============================================================
inline bool save_text_file(const std::wstring& path, const std::wstring& text,
                           TextEncoding enc, LineEnding le, std::wstring& error)
{
    std::wstring body = denormalize_from_lf(text, le);
    TextEncoding target = save_encoding_for(enc);

    if (target == TextEncoding::Utf16Le) {
        std::vector<char> buf;
        buf.reserve(body.size() * 2u + 2u);
        buf.push_back(static_cast<char>(0xFF));
        buf.push_back(static_cast<char>(0xFE));
        const char* p = reinterpret_cast<const char*>(body.data());
        buf.insert(buf.end(), p, p + body.size() * sizeof(wchar_t));
        return write_all_bytes_atomic(path, buf.data(), buf.size(), error);
    }

    // 其余一律按 UTF-8 落盘（UTF-16BE / GBK 原文件也升级成 UTF-8，
    // 避免 GBK 存不下生僻字导致丢内容）
    UINT cp = CP_UTF8;
    int need = 0;
    if (!body.empty()) {
        need = WideCharToMultiByte(cp, 0, body.c_str(),
                                   static_cast<int>(body.size()),
                                   nullptr, 0, nullptr, nullptr);
        if (need <= 0) { error = L"编码转换失败"; return false; }
    }

    std::vector<char> buf;
    bool withBom = (target == TextEncoding::Utf8Bom);
    buf.reserve(static_cast<size_t>(need) + (withBom ? 3u : 0u));

    if (withBom) {
        buf.push_back(static_cast<char>(0xEF));
        buf.push_back(static_cast<char>(0xBB));
        buf.push_back(static_cast<char>(0xBF));
    }

    if (need > 0) {
        size_t base = buf.size();
        buf.resize(base + static_cast<size_t>(need));
        WideCharToMultiByte(cp, 0, body.c_str(), static_cast<int>(body.size()),
                            buf.data() + base, need, nullptr, nullptr);
    }

    return write_all_bytes_atomic(path, buf.data(), buf.size(), error);
}

// ============================================================
//  文件对话框
// ============================================================
inline bool open_file_dialog(HWND owner, std::wstring& outPath)
{
    wchar_t buf[MAX_PATH * 2];
    buf[0] = L'\0';

    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"文本文件 (*.txt;*.md)\0*.txt;*.md\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = MAX_PATH * 2;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;

    if (!GetOpenFileNameW(&ofn)) return false;
    outPath = buf;
    return true;
}

inline bool save_file_dialog(HWND owner, std::wstring& outPath,
                            const std::wstring& suggested)
{
    wchar_t buf[MAX_PATH * 2];
    buf[0] = L'\0';
    if (!suggested.empty()) {
        size_t n = suggested.size() < MAX_PATH ? suggested.size() : MAX_PATH - 1u;
        wmemcpy(buf, suggested.c_str(), n);
        buf[n] = L'\0';
    }

    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"文本文件 (*.txt)\0*.txt\0Markdown (*.md)\0*.md\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = MAX_PATH * 2;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;

    if (!GetSaveFileNameW(&ofn)) return false;
    outPath = buf;
    return true;
}

// ============================================================
//  路径辅助
// ============================================================
inline std::wstring file_name_of(const std::wstring& path)
{
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1u);
}

inline std::wstring autosave_path_of(const std::wstring& path)
{
    if (path.empty()) return std::wstring();
    return path + L".larkbook.autosave";
}

inline bool file_exists(const std::wstring& path)
{
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0u;
}

// autosave 比正文新 => 上次异常退出，有未保存内容
inline bool autosave_is_newer(const std::wstring& docPath)
{
    std::wstring as = autosave_path_of(docPath);
    if (!file_exists(as) || !file_exists(docPath)) return false;

    WIN32_FILE_ATTRIBUTE_DATA a;
    WIN32_FILE_ATTRIBUTE_DATA b;
    if (!GetFileAttributesExW(as.c_str(), GetFileExInfoStandard, &a)) return false;
    if (!GetFileAttributesExW(docPath.c_str(), GetFileExInfoStandard, &b)) return false;

    ULARGE_INTEGER ta;
    ULARGE_INTEGER tb;
    ta.LowPart  = a.ftLastWriteTime.dwLowDateTime;
    ta.HighPart = a.ftLastWriteTime.dwHighDateTime;
    tb.LowPart  = b.ftLastWriteTime.dwLowDateTime;
    tb.HighPart = b.ftLastWriteTime.dwHighDateTime;

    return ta.QuadPart > tb.QuadPart;
}

} // namespace Otter::Text
