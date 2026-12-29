#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

// One [section] of a Winapp2-style INI file. Keys are stored upper-cased in
// source order; values keep their original case.
struct IniEntry {
    std::wstring name; // section name inside the brackets, trimmed
    std::vector<std::pair<std::wstring, std::wstring>> key_values;
    int line_number = 0;
};

struct IniDocument {
    std::vector<IniEntry> entries;
    std::vector<std::wstring> warnings;
    int version = 0;          // from a "; Version: NNNNNN" header comment when present
    int declared_entries = 0; // from a "; # of entries: N" header comment when present
};

// Parses UTF-16 wide text. Tolerant: BOM already stripped, CRLF/LF, blank
// lines, ';' or '#' comment lines, key lines without '=' are ignored with a
// warning. Key names are trimmed and upper-cased.
IniDocument parse_ini_text(const std::wstring& text);

// Streaming parser used by the rule loader: parses the document without
// materializing every section at once and hands each finished entry to
// on_entry. Version/declared-entry headers and warnings match parse_ini_text.
void parse_ini_text_stream(const std::wstring& text,
                           const std::function<void(IniEntry&&)>& on_entry,
                           int* version_out = nullptr,
                           int* declared_entries_out = nullptr,
                           std::vector<std::wstring>* warnings_out = nullptr);

// True when the section name looks like a Winapp2 entry ("Name *" suffix).
bool ini_name_has_winapp_suffix(const std::wstring& name);
// Removes a trailing " *" marker from a Winapp2 section name.
std::wstring ini_strip_winapp_suffix(const std::wstring& name);

// Returns the numeric suffix of keys like "FileKey12" for key kind "FILEKEY"
// (0 when the key has no numeric suffix and the kind matches exactly; -1 when
// the key is a different kind). "Detect" and "DetectFile" accept both bare and
// numbered forms.
int ini_key_index(const std::wstring& upper_key, const std::wstring& kind);
