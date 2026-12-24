#pragma once

#include <string>
#include <vector>

#include "theme.h"

// Themed modal dialogs (borderless custom windows, never MessageBoxW).
// dialog_message: returns the index of the clicked button (-1 on Esc/close).
// danger_button: index drawn as a destructive action, or -1.
// primary_button: index drawn as the accent/default (Enter) action; -1 keeps
// the legacy behaviour (last button is primary/default, Esc returns last).
int dialog_message(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& message, const std::vector<std::wstring>& buttons,
                   int danger_button = -1, int primary_button = -1);

// Single-line text prompt. Returns true when confirmed with non-empty text.
bool dialog_prompt(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                   const std::wstring& label, const std::wstring& initial, std::wstring& out,
                   const std::wstring& ok_label = L"OK");

// Clipboard text helpers used by prompts and inputs.
std::wstring clipboard_get_text();
void clipboard_set_text(const std::wstring& text);
