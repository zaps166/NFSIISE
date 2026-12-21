#pragma once

#include <optional>
#include <string>

struct SDL_Window;

namespace nfs::platform {

struct WindowConfig
{
    std::string title = "NFS II SE";
    int width = 640;
    int height = 480;
    int minWidth = 0;
    int minHeight = 0;
    bool resizable = true;
    bool fullscreen = false;
};

class Window
{
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&& other) noexcept;
    Window& operator=(Window&& other) noexcept;

    static std::optional<Window> create(const WindowConfig& config, std::string& error);

    SDL_Window* handle() const;
    void sizeInPixels(int& width, int& height) const;
    bool toggleFullscreen();
    void close();

private:
    explicit Window(SDL_Window* handle);

    SDL_Window* m_handle = nullptr;
};

}
