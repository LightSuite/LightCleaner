#pragma once

#include <memory>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

class MainWindow;

class App {
public:
    App();
    ~App();
    bool init(HINSTANCE instance, bool start_minimized, bool start_silent, std::wstring* error);
    void run();
    void shutdown();
    MainWindow* window() const { return window_.get(); }

private:
    std::unique_ptr<MainWindow> window_;
};
