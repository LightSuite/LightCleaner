#pragma once

#include <string>
#include <vector>

// Per-user Windows default-app association writer (ported from LightCompressor).
//
// Windows 10/11 protect the effective file association behind the UserChoice /
// UserChoiceLatest keys. This module computes the matching hash (including the
// newer UserChoiceLatest scheme 1 used by Windows 11 24H2+) and writes the
// per-user keys directly so a pick in the Integrations page associates an
// extension or URL scheme with the chosen app without any system dialog. It
// never raises UAC and never writes outside HKCU. When the OS reports an
// unknown hash scheme or the built-in self-check cannot reproduce an existing
// live choice hash, it refuses to write and returns false so the caller can
// fall back to a manual picker.
//
// Parameterized root: file extensions use
//   Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\<assoc>
// and URL schemes (http/https) use
//   Software\Microsoft\Windows\Shell\Associations\UrlAssociations\<scheme>.
// The hash input uses the assoc string exactly as passed (e.g. L".mp3" or
// L"http"), matching the key name under the chosen root.
//
// UserChoiceLatest hash algorithm and lookup tables adapted from
// cssxn/UserChoiceLatestHash and the PS-SFTA UserChoiceLatest fork (MIT).
// Legacy UserChoice hash algorithm from Danysys PS-SFTA (MIT).
namespace assoc_hash {

// Pure hash engines (exposed for unit tests).
std::string compute_userchoice_latest_hash(const std::wstring& canonical_input);
std::string compute_legacy_hash(const std::wstring& base_info);

// Writes the UserChoiceLatest and/or legacy UserChoice keys so assoc (e.g.
// L".zip" or L"http") opens with progid for the current user. is_url selects
// the UrlAssociations root instead of FileExts. Also writes the per-user
// HKCU\Software\Classes\<assoc> fallback default when possible. Returns true
// when at least the authoritative key for this machine was written.
bool set_default(const wchar_t* assoc, const std::wstring& progid, bool is_url = false);

// Removes the per-user default choice for assoc only when it currently points
// at progid, so the association falls back to the system/registered default.
bool clear_default(const wchar_t* assoc, const std::wstring& progid, bool is_url = false);

// Batched form: computes the current-user SID, hash scheme, machine id and
// existing UserChoiceLatest verification ONCE for the whole list, applies every
// request in order and emits at most ONE SHChangeNotify at the end (unless
// notify=false so the caller can emit its own single refresh). results is
// parallel to requests (enable: default write succeeded; disable: key removed).
struct DefaultRequest {
    std::wstring ext; // extension (".mp3") or URL scheme ("http")
    std::wstring progid;
    bool enable = true;
    bool is_url = false;
};
bool apply_defaults_batch(const std::vector<DefaultRequest>& requests,
                          std::vector<bool>& results, bool notify = true);

} // namespace assoc_hash
