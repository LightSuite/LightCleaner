#pragma once

#include <string>
#include <vector>

// Low-level deletion primitives (no rule logic). All paths are expected to be
// validated by clean_plan before reaching here.
bool fs_delete_file(const std::wstring& path, std::wstring& error);
bool fs_remove_empty_dir(const std::wstring& path, std::wstring& error);
// Sends files/dirs to the Recycle Bin (IFileOperation); falls back to permanent
// delete when recycling fails. Returns number of paths processed.
size_t fs_recycle_paths(HWND owner, const std::vector<std::wstring>& paths,
                        std::wstring& error);
// Recursively computes the size of a directory (no reparse traversal).
unsigned long long fs_dir_size(const std::wstring& dir, size_t* file_count = nullptr);
// Deletes an empty directory tree bottom-up, stopping at the first non-empty.
bool fs_prune_empty_dirs(const std::wstring& root);
