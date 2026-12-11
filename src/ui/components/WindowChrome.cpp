#include "AmberTheme.h"

#if JUCE_WINDOWS
 #include <windows.h>
 #include <dwmapi.h>
 #pragma comment(lib, "dwmapi.lib")
#endif

namespace nam::ui
{
void useDarkTitleBar(juce::Component& window)
{
   #if JUCE_WINDOWS
    auto* peer = window.getPeer();
    if (peer == nullptr)
        return;
    const auto handle = static_cast<HWND>(peer->getNativeHandle());
    if (handle == nullptr)
        return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE: 20 since Windows 10 2004, 19 on the builds before.
    const BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(handle, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(handle, 19, &dark, sizeof(dark));
    if (IsWindowVisible(handle))
        SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
   #else
    juce::ignoreUnused(window);
   #endif
}
} // namespace nam::ui
