#define WIN32_LEAN_AND_MEAN
#include "audio_bridge.h"

#include <windows.h>
#include <commctrl.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr CLSID kMmDeviceEnumeratorClsid = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};

constexpr int kMinimumVolume = 0;
constexpr int kMaximumVolume = 200;
constexpr int kVolumeStep = 5;
constexpr UINT_PTR kRefreshTimer = 1;
constexpr UINT kRefreshIntervalMs = 700;
constexpr UINT_PTR kDeviceRefreshTimer = 2;
constexpr UINT kDeviceRefreshIntervalMs = 2000;
constexpr UINT_PTR kSettingsSaveTimer = 3;
constexpr UINT kSettingsSaveDelayMs = 300;
constexpr UINT kTrayCallbackMessage = WM_APP + 1;
constexpr UINT kTrayIconId = 1;
constexpr UINT kTrayOpenCommand = 301;
constexpr UINT kTrayAutoStartCommand = 302;
constexpr UINT kTrayExitCommand = 303;
constexpr int kMicrophonePicker = 100;
constexpr int kSpeakerPicker = 101;
constexpr int kMicrophoneSlider = 102;
constexpr int kSpeakerSlider = 103;
constexpr int kMicrophoneValue = 104;
constexpr int kSpeakerValue = 105;
constexpr int kMicrophoneUp = 106;
constexpr int kMicrophoneDown = 107;
constexpr int kSpeakerUp = 108;
constexpr int kSpeakerDown = 109;
constexpr int kMicrophoneNoise = 110;
constexpr int kSpeakerNoise = 111;
constexpr int kAboutButton = 112;
constexpr int kThemeButton = 115;
constexpr int kStatus = 113;
constexpr int kDeviceNote = 114;
constexpr int kAboutDonate = 201;
constexpr int kAboutGithub = 202;
constexpr int kAboutVoiceMeeter = 203;
constexpr int kAboutVoiceMeeterDonate = 204;
constexpr int kSoundLevelIconResource = 101;
constexpr int kDefaultClientWidth = 460;
constexpr int kDefaultClientHeight = 400;
constexpr int kHeaderHeight = 60;
constexpr int kCardTop = 74;
constexpr int kCardHeight = 258;

struct ThemeColors {
    COLORREF background;
    COLORREF header;
    COLORREF card;
    COLORREF border;
    COLORREF accent;
    COLORREF accentDark;
    COLORREF text;
    COLORREF mutedText;
    COLORREF button;
    COLORREF buttonPressed;
    COLORREF buttonBorder;
    COLORREF footer;
    COLORREF noiseArea;
    COLORREF shadow;
    COLORREF buttonText;
    COLORREF disabled;
    COLORREF disabledBorder;
};

constexpr ThemeColors kLightTheme{
    RGB(243, 246, 250), RGB(23, 38, 59), RGB(255, 255, 255),
    RGB(224, 231, 239), RGB(35, 177, 158), RGB(24, 132, 121),
    RGB(30, 41, 59), RGB(100, 116, 139), RGB(232, 246, 244),
    RGB(207, 235, 231), RGB(210, 230, 227), RGB(232, 239, 247),
    RGB(246, 249, 252), RGB(231, 236, 243), RGB(24, 132, 121),
    RGB(236, 239, 243), RGB(222, 226, 232)
};
constexpr ThemeColors kDarkTheme{
    RGB(17, 24, 39), RGB(11, 18, 32), RGB(31, 41, 55),
    RGB(55, 65, 81), RGB(45, 212, 191), RGB(20, 184, 166),
    RGB(243, 244, 246), RGB(156, 163, 175), RGB(38, 52, 68),
    RGB(48, 68, 84), RGB(55, 82, 91), RGB(28, 39, 54),
    RGB(36, 48, 63), RGB(10, 15, 25), RGB(94, 234, 212),
    RGB(42, 49, 61), RGB(65, 75, 89)
};

constexpr wchar_t kVoiceMeeterUrl[] = L"https://vb-audio.com/Voicemeeter/banana.htm";
constexpr wchar_t kVoiceMeeterLicenseUrl[] = L"https://vb-audio.com/Services/licensing.htm";
constexpr wchar_t kSoundLevelDonateUrl[] = L"";
constexpr wchar_t kSoundLevelGithubUrl[] = L"https://github.com/SCP1715/SoundLevel";
constexpr wchar_t kSettingsRegistryPath[] = LR"(Software\SoundLevel)";

struct AudioDevice {
    std::wstring id;
    std::wstring name;
};

struct EndpointPair {
    std::wstring appPlayback;
    std::wstring micInjection;
    std::wstring appMicrophone;
};

template <typename T>
class ComPtr {
public:
    ~ComPtr() { reset(); }
    T* get() const { return value_; }
    T** put() {
        reset();
        return &value_;
    }
    T* operator->() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }
    void reset() {
        if (value_) {
            value_->Release();
            value_ = nullptr;
        }
    }

private:
    T* value_ = nullptr;
};

HWND g_window = nullptr;
HWND g_aboutWindow = nullptr;
HWND g_inputLabel = nullptr;
HWND g_outputLabel = nullptr;
HWND g_microphonePicker = nullptr;
HWND g_speakerPicker = nullptr;

HWND g_microphoneSlider = nullptr;
HWND g_speakerSlider = nullptr;
HWND g_microphoneValue = nullptr;
HWND g_speakerValue = nullptr;
HWND g_microphoneNoise = nullptr;
HWND g_speakerNoise = nullptr;
HWND g_status = nullptr;
HWND g_deviceNote = nullptr;
HWND g_aboutButton = nullptr;
HWND g_themeButton = nullptr;
HFONT g_font = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_sectionFont = nullptr;
HFONT g_valueFont = nullptr;
HFONT g_smallFont = nullptr;
HBRUSH g_backgroundBrush = nullptr;
HBRUSH g_cardBrush = nullptr;
std::vector<AudioDevice> g_microphones;
std::vector<AudioDevice> g_speakers;
std::wstring g_voiceMeeterError;
EndpointPair g_virtualEndpoints;
AudioBridge g_microphoneBridge;
AudioBridge g_speakerBridge;
int g_microphonePercent = 100;
int g_speakerPercent = 100;
bool g_updatingControls = false;
bool g_voiceMeeterReady = false;
bool g_virtualEndpointsReady = false;
bool g_darkTheme = true;
bool g_trayIconAdded = false;
UINT g_taskbarCreatedMessage = 0;
bool g_microphoneNoiseEnabled = false;
bool g_speakerNoiseEnabled = false;
std::wstring g_preferredMicrophoneId;
std::wstring g_preferredSpeakerId;

bool ReadDwordSetting(HKEY key, const wchar_t* name, DWORD* value) {
    DWORD type = 0;
    DWORD size = sizeof(*value);
    return RegQueryValueExW(key, name, nullptr, &type,
                            reinterpret_cast<BYTE*>(value), &size) == ERROR_SUCCESS &&
           type == REG_DWORD && size == sizeof(*value);
}

bool ReadStringSetting(HKEY key, const wchar_t* name, std::wstring* value) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        type != REG_SZ || size < sizeof(wchar_t) || size > 65536 ||
        size % sizeof(wchar_t) != 0) {
        return false;
    }
    std::vector<wchar_t> buffer(size / sizeof(wchar_t));
    if (RegQueryValueExW(key, name, nullptr, &type,
                         reinterpret_cast<BYTE*>(buffer.data()), &size) != ERROR_SUCCESS ||
        type != REG_SZ || buffer.back() != L'\0') {
        return false;
    }
    *value = buffer.data();
    return true;
}

void LoadSettings() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsRegistryPath, 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }

    DWORD value = 0;
    if (ReadDwordSetting(key, L"MicrophoneVolume", &value)) {
        g_microphonePercent = static_cast<int>(std::clamp(
            value, static_cast<DWORD>(kMinimumVolume),
            static_cast<DWORD>(kMaximumVolume)));
    }
    if (ReadDwordSetting(key, L"SpeakerVolume", &value)) {
        g_speakerPercent = static_cast<int>(std::clamp(
            value, static_cast<DWORD>(kMinimumVolume),
            static_cast<DWORD>(kMaximumVolume)));
    }
    if (ReadDwordSetting(key, L"DarkTheme", &value)) {
        g_darkTheme = value != 0;
    }
    if (ReadDwordSetting(key, L"MicrophoneNoiseSuppression", &value)) {
        g_microphoneNoiseEnabled = value != 0;
    }
    if (ReadDwordSetting(key, L"SpeakerNoiseSuppression", &value)) {
        g_speakerNoiseEnabled = value != 0;
    }
    ReadStringSetting(key, L"MicrophoneDeviceId", &g_preferredMicrophoneId);
    ReadStringSetting(key, L"SpeakerDeviceId", &g_preferredSpeakerId);
    RegCloseKey(key);
}

void SaveSettings() {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsRegistryPath, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }

    const auto writeDword = [key](const wchar_t* name, DWORD value) {
        RegSetValueExW(key, name, 0, REG_DWORD,
                       reinterpret_cast<const BYTE*>(&value), sizeof(value));
    };
    const auto writeString = [key](const wchar_t* name, const std::wstring& value) {
        const DWORD size = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(key, name, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(value.c_str()), size);
    };

    writeDword(L"MicrophoneVolume", static_cast<DWORD>(g_microphonePercent));
    writeDword(L"SpeakerVolume", static_cast<DWORD>(g_speakerPercent));
    writeDword(L"DarkTheme", g_darkTheme ? 1 : 0);
    writeDword(L"MicrophoneNoiseSuppression", g_microphoneNoiseEnabled ? 1 : 0);
    writeDword(L"SpeakerNoiseSuppression", g_speakerNoiseEnabled ? 1 : 0);
    writeString(L"MicrophoneDeviceId", g_preferredMicrophoneId);
    writeString(L"SpeakerDeviceId", g_preferredSpeakerId);
    RegCloseKey(key);
}

void ScheduleSettingsSave() {
    if (g_window) {
        KillTimer(g_window, kSettingsSaveTimer);
        SetTimer(g_window, kSettingsSaveTimer, kSettingsSaveDelayMs, nullptr);
    } else {
        SaveSettings();
    }
}

const ThemeColors& CurrentTheme() {
    return g_darkTheme ? kDarkTheme : kLightTheme;
}

void UpdateThemeBrushes() {
    const ThemeColors& theme = CurrentTheme();
    if (g_backgroundBrush) {
        DeleteObject(g_backgroundBrush);
    }
    if (g_cardBrush) {
        DeleteObject(g_cardBrush);
    }
    g_backgroundBrush = CreateSolidBrush(theme.background);
    g_cardBrush = CreateSolidBrush(theme.card);
}

std::wstring Lowercase(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return text;
}

bool IsVirtualEndpointName(const std::wstring& name) {
    const std::wstring lower = Lowercase(name);
    return lower.find(L"voicemeeter") != std::wstring::npos ||
           lower.find(L"vb-audio") != std::wstring::npos ||
           lower.find(L"cable") != std::wstring::npos ||
           lower.find(L"soundlevel") != std::wstring::npos;
}

void SetControlFont(HWND control) {
    if (control && g_font) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
}

HWND CreateChild(HWND parent,
                 DWORD extendedStyle,
                 const wchar_t* className,
                 const wchar_t* text,
                 DWORD style,
                 int controlId) {
    HWND control = CreateWindowExW(
        extendedStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 0, 0, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)),
        GetModuleHandleW(nullptr), nullptr);
    SetControlFont(control);
    return control;
}

void DrawRoundedRect(HDC dc, const RECT& rectangle, COLORREF fill,
                     COLORREF border, int radius) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ previousBrush = SelectObject(dc, brush);
    HGDIOBJ previousPen = SelectObject(dc, pen);
    RoundRect(dc, rectangle.left, rectangle.top, rectangle.right,
              rectangle.bottom, radius, radius);
    SelectObject(dc, previousBrush);
    SelectObject(dc, previousPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void DrawUiText(HDC dc, const wchar_t* text, RECT rectangle, HFONT font,
                COLORREF color, UINT flags) {
    HGDIOBJ previousFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &rectangle, flags);
    if (previousFont) {
        SelectObject(dc, previousFont);
    }
}

void PaintMainWindow(HWND window) {
    const ThemeColors& theme = CurrentTheme();
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(window, &paint);
    RECT client{};
    GetClientRect(window, &client);
    FillRect(dc, &client, g_backgroundBrush);

    RECT header{0, 0, client.right, kHeaderHeight};
    HBRUSH headerBrush = CreateSolidBrush(theme.header);
    FillRect(dc, &header, headerBrush);
    DeleteObject(headerBrush);
    RECT accent{0, kHeaderHeight - 3, client.right, kHeaderHeight};
    HBRUSH accentBrush = CreateSolidBrush(theme.accent);
    FillRect(dc, &accent, accentBrush);
    DeleteObject(accentBrush);

    HICON icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
    if (!icon) {
        icon = reinterpret_cast<HICON>(SendMessageW(window, WM_GETICON, ICON_BIG, 0));
    }
    if (icon) {
        DrawIconEx(dc, 13, 11, icon, 38, 38, 0, nullptr, DI_NORMAL);
    }
    DrawUiText(dc, L"SoundLevel", RECT{59, 7, 250, 32}, g_titleFont,
               RGB(255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawUiText(dc, L"Звук для микрофона и колонок",
               RECT{60, 33, 330, 53}, g_smallFont, theme.mutedText,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const int margin = 12;
    const int gap = 10;
    const int cardWidth = (client.right - margin * 2 - gap) / 2;
    for (int index = 0; index < 2; ++index) {
        const int x = margin + index * (cardWidth + gap);
        RECT shadow{x, kCardTop + 3, x + cardWidth, kCardTop + kCardHeight + 3};
        DrawRoundedRect(dc, shadow, theme.shadow, theme.shadow, 12);
        RECT card{x, kCardTop, x + cardWidth, kCardTop + kCardHeight};
        DrawRoundedRect(dc, card, theme.card, theme.border, 12);
        RECT headingAccent{x + 12, kCardTop + 12, x + 16, kCardTop + 32};
        HBRUSH headingBrush = CreateSolidBrush(theme.accent);
        FillRect(dc, &headingAccent, headingBrush);
        DeleteObject(headingBrush);
        RECT noiseArea{x + 7, kCardTop + kCardHeight - 40,
                       x + cardWidth - 7, kCardTop + kCardHeight - 8};
        DrawRoundedRect(dc, noiseArea, theme.noiseArea, theme.noiseArea, 7);
    }

    const int footerTop = kCardTop + kCardHeight + 10;
    RECT footer{margin, footerTop, client.right - margin, client.bottom - 10};
    DrawRoundedRect(dc, footer, theme.footer, theme.footer, 9);
    EndPaint(window, &paint);
}
void DrawButton(const DRAWITEMSTRUCT* item) {
    if (!item || !item->hwndItem) {
        return;
    }
    const ThemeColors& theme = CurrentTheme();
    const bool isAbout = item->CtlID == kAboutButton;
    const bool isTheme = item->CtlID == kThemeButton;
    const bool isMicrophoneNoise = item->CtlID == kMicrophoneNoise;
    const bool isSpeakerNoise = item->CtlID == kSpeakerNoise;
    const bool disabled = (item->itemState & ODS_DISABLED) != 0;
    const bool pressed = (item->itemState & ODS_SELECTED) != 0;

    if (isMicrophoneNoise || isSpeakerNoise) {
        const bool checked = isMicrophoneNoise
            ? g_microphoneNoiseEnabled : g_speakerNoiseEnabled;
        RECT checkbox{item->rcItem.left + 2, item->rcItem.top + 2,
                      item->rcItem.left + 20, item->rcItem.top + 20};
        const COLORREF checkFill = checked ? theme.accent : theme.card;
        const COLORREF checkBorder = checked ? theme.accent : theme.border;
        DrawRoundedRect(item->hDC, checkbox, checkFill, checkBorder, 5);
        if (checked) {
            DrawUiText(item->hDC, L"✓", checkbox, g_font,
                       RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        wchar_t label[64]{};
        GetWindowTextW(item->hwndItem, label, static_cast<int>(std::size(label)));
        RECT labelRectangle = item->rcItem;
        labelRectangle.left += 27;
        DrawUiText(item->hDC, label, labelRectangle, g_font,
                   disabled ? theme.mutedText : theme.text,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if ((item->itemState & ODS_FOCUS) != 0) {
            RECT focus = item->rcItem;
            InflateRect(&focus, -2, -2);
            DrawFocusRect(item->hDC, &focus);
        }
        return;
    }

    const COLORREF fill = disabled ? theme.disabled :
        isAbout ? (pressed ? theme.accentDark : theme.accent) :
        (pressed ? theme.buttonPressed : theme.button);
    const COLORREF border = disabled ? theme.disabledBorder :
        isAbout ? theme.accent : theme.buttonBorder;
    const COLORREF textColor = disabled ? theme.mutedText :
        isAbout ? RGB(255, 255, 255) : theme.buttonText;
    RECT rectangle = item->rcItem;
    InflateRect(&rectangle, -1, -1);
    DrawRoundedRect(item->hDC, rectangle, fill, border, 8);

    wchar_t text[64]{};
    if (isTheme) {
        std::wcscpy(text, g_darkTheme ? L"☀" : L"☾");
    } else {
        GetWindowTextW(item->hwndItem, text, static_cast<int>(std::size(text)));
    }
    DrawUiText(item->hDC, text, item->rcItem,
        isTheme ? g_sectionFont : (isAbout ? g_font : g_sectionFont), textColor,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item->itemState & ODS_FOCUS) != 0) {
        RECT focus = item->rcItem;
        InflateRect(&focus, -5, -5);
        DrawFocusRect(item->hDC, &focus);
    }
}
void DrawComboItem(const DRAWITEMSTRUCT* item) {
    if (!item || !item->hwndItem) {
        return;
    }
    const ThemeColors& theme = CurrentTheme();
    const bool editField = (item->itemState & ODS_COMBOBOXEDIT) != 0;
    const bool selected = (item->itemState & ODS_SELECTED) != 0 && !editField;
    const COLORREF background = selected ? theme.accentDark : theme.card;
    const COLORREF foreground = selected ? RGB(255, 255, 255) : theme.text;
    HBRUSH brush = CreateSolidBrush(background);
    FillRect(item->hDC, &item->rcItem, brush);
    DeleteObject(brush);

    UINT itemIndex = item->itemID;
    if (itemIndex == static_cast<UINT>(-1)) {
        const LRESULT selection = SendMessageW(item->hwndItem, CB_GETCURSEL, 0, 0);
        if (selection == CB_ERR) {
            return;
        }
        itemIndex = static_cast<UINT>(selection);
    }
    wchar_t text[512]{};
    SendMessageW(item->hwndItem, CB_GETLBTEXT, itemIndex,
                 reinterpret_cast<LPARAM>(text));
    RECT textRectangle = item->rcItem;
    InflateRect(&textRectangle, -7, 0);
    DrawUiText(item->hDC, text, textRectangle, g_font, foreground,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if ((item->itemState & ODS_FOCUS) != 0) {
        DrawFocusRect(item->hDC, &item->rcItem);
    }
}
int VolumeFromSlider(HWND slider) {
    const int position = static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0));
    return std::clamp(kMinimumVolume + kMaximumVolume - position,
                      kMinimumVolume, kMaximumVolume);
}

LRESULT CALLBACK TrackbarTooltipProcedure(HWND slider, UINT message, WPARAM wParam,
                                          LPARAM lParam, UINT_PTR subclassId,
                                          DWORD_PTR referenceData) {
    (void)subclassId;
    (void)referenceData;
    if (message == WM_PAINT && g_darkTheme) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(slider, &paint);
        RECT client{};
        RECT thumb{};
        GetClientRect(slider, &client);
        FillRect(dc, &client, g_cardBrush);

        const ThemeColors& theme = CurrentTheme();
        const int centerX = client.right / 2;
        const int trackTop = 10;
        const int trackBottom = std::max(trackTop + 2, static_cast<int>(client.bottom) - 10);
        SendMessageW(slider, TBM_GETTHUMBRECT, 0,
                     reinterpret_cast<LPARAM>(&thumb));
        int centerY = (thumb.top + thumb.bottom) / 2;
        if (IsRectEmpty(&thumb) || centerY < trackTop || centerY > trackBottom) {
            const int position = std::clamp(
                static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0)),
                kMinimumVolume, kMaximumVolume);
            const int range = std::max(1, kMaximumVolume - kMinimumVolume);
            centerY = trackTop + static_cast<int>(
                static_cast<long long>(position - kMinimumVolume) *
                (trackBottom - trackTop) / range);
        }

        RECT track{centerX - 2, trackTop, centerX + 3, trackBottom + 1};
        DrawRoundedRect(dc, track, theme.border, theme.border, 5);
        RECT activeTrack{centerX - 2, centerY, centerX + 3, trackBottom + 1};
        if (activeTrack.top < activeTrack.bottom) {
            DrawRoundedRect(dc, activeTrack, theme.accentDark,
                            theme.accentDark, 5);
        }
        RECT thumbShape{centerX - 9, centerY - 10, centerX + 10, centerY + 11};
        DrawRoundedRect(dc, thumbShape, theme.accent, theme.accent, 9);
        EndPaint(slider, &paint);
        return 0;
    }
    if (message == WM_NOTIFY) {
        auto* information = reinterpret_cast<NMTTDISPINFOW*>(lParam);
        if (information->hdr.code == TTN_GETDISPINFOW) {
            std::swprintf(information->szText, std::size(information->szText),
                          L"%d%%", VolumeFromSlider(slider));
            information->lpszText = information->szText;
            return 0;
        }
    }
    return DefSubclassProc(slider, message, wParam, lParam);
}
void CreateUiResources() {
    g_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_titleFont = CreateFontW(-21, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_sectionFont = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_valueFont = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_smallFont = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    UpdateThemeBrushes();
}

void DestroyUiResources() {
    if (g_font) DeleteObject(g_font);
    if (g_titleFont) DeleteObject(g_titleFont);
    if (g_sectionFont) DeleteObject(g_sectionFont);
    if (g_valueFont) DeleteObject(g_valueFont);
    if (g_smallFont) DeleteObject(g_smallFont);
    if (g_backgroundBrush) DeleteObject(g_backgroundBrush);
    if (g_cardBrush) DeleteObject(g_cardBrush);
}
std::vector<AudioDevice> EnumerateDevices(EDataFlow flow, bool physicalOnly,
                                          bool* querySucceeded = nullptr) {
    std::vector<AudioDevice> devices;
    if (querySucceeded) {
        *querySucceeded = false;
    }
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(CoCreateInstance(kMmDeviceEnumeratorClsid, nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(enumerator.put()))) ||
        FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE,
                                              collection.put()))) {
        return devices;
    }

    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return devices;
    }
    if (querySucceeded) {
        *querySucceeded = true;
    }
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> properties;
        if (FAILED(collection->Item(index, device.put())) ||
            FAILED(device->OpenPropertyStore(STGM_READ, properties.put()))) {
            continue;
        }

        LPWSTR id = nullptr;
        if (FAILED(device->GetId(&id)) || !id) {
            continue;
        }

        PROPVARIANT value;
        PropVariantInit(&value);
        std::wstring name;
        if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) &&
            value.vt == VT_LPWSTR && value.pwszVal) {
            name = value.pwszVal;
        }
        PropVariantClear(&value);
        if (name.empty()) {
            name = L"Аудиоустройство";
        }
        if (!physicalOnly || !IsVirtualEndpointName(name)) {
            devices.push_back({id, std::move(name)});
        }
        CoTaskMemFree(id);
    }

    ComPtr<IMMDevice> defaultDevice;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole,
                                                       defaultDevice.put()))) {
        LPWSTR defaultId = nullptr;
        if (SUCCEEDED(defaultDevice->GetId(&defaultId)) && defaultId) {
            const auto found = std::find_if(devices.begin(), devices.end(),
                [defaultId](const AudioDevice& candidate) {
                    return candidate.id == defaultId;
                });
            if (found != devices.end() && found != devices.begin()) {
                std::rotate(devices.begin(), found, found + 1);
            }
            CoTaskMemFree(defaultId);
        }
    }
    return devices;
}

std::wstring FindEndpoint(EDataFlow flow, const std::wstring& namePart) {
    const auto devices = EnumerateDevices(flow, false);
    const std::wstring wanted = Lowercase(namePart);
    const auto found = std::find_if(devices.begin(), devices.end(),
        [&wanted](const AudioDevice& device) {
            return Lowercase(device.name).find(wanted) != std::wstring::npos;
        });
    return found == devices.end() ? L"" : found->id;
}

std::wstring FindEndpointAny(EDataFlow flow,
                             const std::vector<std::wstring>& nameParts) {
    for (const auto& namePart : nameParts) {
        std::wstring endpoint = FindEndpoint(flow, namePart);
        if (!endpoint.empty()) {
            return endpoint;
        }
    }
    return L"";
}

DWORD FindVoiceMeeterProcessId() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }

    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    DWORD processId = 0;
    if (Process32FirstW(snapshot, &process)) {
        do {
            const std::wstring name = Lowercase(process.szExeFile);
            if (name == L"voicemeeterpro.exe" ||
                name == L"voicemeeterpro_x64.exe") {
                processId = process.th32ProcessID;
                break;
            }
        } while (Process32NextW(snapshot, &process));
    }
    CloseHandle(snapshot);
    return processId;
}

BOOL CALLBACK HideVoiceMeeterWindow(HWND window, LPARAM processId) {
    DWORD windowProcessId = 0;
    GetWindowThreadProcessId(window, &windowProcessId);
    if (windowProcessId == static_cast<DWORD>(processId) &&
        GetWindow(window, GW_OWNER) == nullptr) {
        ShowWindow(window, SW_HIDE);
    }
    return TRUE;
}

void HideVoiceMeeterInterface() {
    const DWORD processId = FindVoiceMeeterProcessId();
    if (processId != 0) {
        EnumWindows(HideVoiceMeeterWindow, static_cast<LPARAM>(processId));
    }
}

class VoiceMeeterRemote {
public:
    using LoginFn = long(__stdcall*)();
    using LogoutFn = long(__stdcall*)();
    using RunFn = long(__stdcall*)(long);
    using IsParametersDirtyFn = long(__stdcall*)();
    using GetFloatFn = long(__stdcall*)(char*, float*);
    using SetFloatFn = long(__stdcall*)(char*, float);

    ~VoiceMeeterRemote() { Disconnect(); }

    bool Connect(std::wstring* error) {
        if (!Load(error)) {
            return false;
        }

        const long loginResult = login_();
        if (loginResult < 0) {
            *error = L"Не удалось подключиться к Voicemeeter Banana. Код API: " +
                     std::to_wstring(loginResult);
            return false;
        }
        loggedIn_ = true;

        if (loginResult > 0) {
            const long runResult = run_(5);
            if (runResult < 0) {
                *error = L"Не удалось запустить Voicemeeter Banana. Код API: " +
                         std::to_wstring(runResult);
                Disconnect();
                return false;
            }
            for (int attempt = 0; attempt < 10; ++attempt) {
                HideVoiceMeeterInterface();
                Sleep(100);
            }
        } else {
            HideVoiceMeeterInterface();
        }
        isParametersDirty_();

        bool routesRead = false;
        std::wstring routeReadError;
        for (int attempt = 0; attempt < 50; ++attempt) {
            if (SaveStrip(3, vaioRoutes_, &routeReadError) &&
                SaveStrip(4, auxRoutes_, &routeReadError)) {
                routesRead = true;
                break;
            }
            Sleep(200);
        }
        if (!routesRead) {
            HideVoiceMeeterInterface();
            *error = routeReadError.empty()
                ? L"Remote API не смог прочитать маршруты Voicemeeter."
                : routeReadError;
            Disconnect();
            return false;
        }
        if (!ApplySoundLevelRoutes()) {
            HideVoiceMeeterInterface();
            *error = L"Remote API не смог настроить маршруты Voicemeeter.";
            RestoreRoutes();
            Disconnect();
            return false;
        }
        routesChanged_ = true;
        HideVoiceMeeterInterface();
        return true;
    }

    void Disconnect() {
        if (routesChanged_) {
            RestoreRoutes();
            routesChanged_ = false;
        }
        if (loggedIn_ && logout_) {
            logout_();
        }
        loggedIn_ = false;
        if (module_) {
            FreeLibrary(module_);
            module_ = nullptr;
        }
        login_ = nullptr;
        logout_ = nullptr;
        run_ = nullptr;
        getFloat_ = nullptr;
        isParametersDirty_ = nullptr;
        setFloat_ = nullptr;
    }

private:
    HMODULE module_ = nullptr;
    LoginFn login_ = nullptr;
    LogoutFn logout_ = nullptr;
    RunFn run_ = nullptr;
    GetFloatFn getFloat_ = nullptr;
    IsParametersDirtyFn isParametersDirty_ = nullptr;
    SetFloatFn setFloat_ = nullptr;
    std::array<float, 5> vaioRoutes_{};
    std::array<float, 5> auxRoutes_{};
    bool loggedIn_ = false;
    bool routesChanged_ = false;

    bool Load(std::wstring* error) {
        wchar_t programFiles[32768]{};
        const DWORD length = GetEnvironmentVariableW(L"ProgramFiles(x86)",
                                                      programFiles,
                                                      static_cast<DWORD>(std::size(programFiles)));
        std::vector<std::wstring> candidates;
        if (length > 0 && length < std::size(programFiles)) {
            candidates.emplace_back(std::wstring(programFiles, length) +
                                    L"\\VB\\Voicemeeter\\VoicemeeterRemote64.dll");
        }
        const DWORD nativeLength = GetEnvironmentVariableW(L"ProgramFiles",
                                                            programFiles,
                                                            static_cast<DWORD>(std::size(programFiles)));
        if (nativeLength > 0 && nativeLength < std::size(programFiles)) {
            candidates.emplace_back(std::wstring(programFiles, nativeLength) +
                                    L"\\VB\\Voicemeeter\\VoicemeeterRemote64.dll");
        }
        for (const auto& candidate : candidates) {
            module_ = LoadLibraryW(candidate.c_str());
            if (module_) {
                break;
            }
        }
        if (!module_) {
            *error = L"Не найден VoicemeeterRemote64.dll. Установите Voicemeeter Banana и перезагрузите ПК.";
            return false;
        }

        login_ = reinterpret_cast<LoginFn>(GetProcAddress(module_, "VBVMR_Login"));
        logout_ = reinterpret_cast<LogoutFn>(GetProcAddress(module_, "VBVMR_Logout"));
        run_ = reinterpret_cast<RunFn>(GetProcAddress(module_, "VBVMR_RunVoicemeeter"));
        getFloat_ = reinterpret_cast<GetFloatFn>(
            GetProcAddress(module_, "VBVMR_GetParameterFloat"));
        isParametersDirty_ = reinterpret_cast<IsParametersDirtyFn>(
            GetProcAddress(module_, "VBVMR_IsParametersDirty"));
        setFloat_ = reinterpret_cast<SetFloatFn>(
            GetProcAddress(module_, "VBVMR_SetParameterFloat"));
        if (!login_ || !logout_ || !run_ || !isParametersDirty_ ||
            !getFloat_ || !setFloat_) {
            *error = L"В установленном Voicemeeter отсутствуют необходимые функции Remote API.";
            Disconnect();
            return false;
        }
        return true;
    }

    bool SaveStrip(int strip,
                   std::array<float, 5>& routes,
                   std::wstring* error) {
        const wchar_t* routeNames[] = {L"A1", L"A2", L"A3", L"B1", L"B2"};
        for (size_t index = 0; index < routes.size(); ++index) {
            const std::wstring wide = L"Strip[" + std::to_wstring(strip) + L"]." +
                                      routeNames[index];
            std::string name(wide.begin(), wide.end());
            const long result = getFloat_(name.data(), &routes[index]);
            if (result != 0) {
                *error = L"Remote API не прочитал " + wide + L" (код " +
                         std::to_wstring(result) + L").";
                return false;
            }
        }
        return true;
    }

    bool SetStripRoutes(int strip, const std::array<float, 5>& routes) {
        const char* routeNames[] = {"A1", "A2", "A3", "B1", "B2"};
        for (size_t index = 0; index < routes.size(); ++index) {
            std::string name = "Strip[" + std::to_string(strip) + "]." + routeNames[index];
            if (setFloat_(name.data(), routes[index] >= 0.5f ? 1.0f : 0.0f) != 0) {
                return false;
            }
        }
        return true;
    }

    bool ApplySoundLevelRoutes() {
        const std::array<float, 5> noRoute{0, 0, 0, 0, 0};
        const std::array<float, 5> microphoneRoute{0, 0, 0, 0, 1};
        return SetStripRoutes(3, noRoute) && SetStripRoutes(4, microphoneRoute);
    }

    void RestoreRoutes() {
        SetStripRoutes(3, vaioRoutes_);
        SetStripRoutes(4, auxRoutes_);
    }
};

VoiceMeeterRemote g_voiceMeeter;

std::wstring GetComboDeviceId(HWND combo, const std::vector<AudioDevice>& devices) {
    const LRESULT selected = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (selected == CB_ERR) {
        return L"";
    }
    const LRESULT item = SendMessageW(combo, CB_GETITEMDATA, selected, 0);
    if (item < 0 || static_cast<size_t>(item) >= devices.size()) {
        return L"";
    }
    return devices[static_cast<size_t>(item)].id;
}

void FillDevicePicker(HWND combo, const std::vector<AudioDevice>& devices) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (size_t index = 0; index < devices.size(); ++index) {
        const LRESULT item = SendMessageW(combo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(devices[index].name.c_str()));
        if (item != CB_ERR && item != CB_ERRSPACE) {
            SendMessageW(combo, CB_SETITEMDATA, item, static_cast<LPARAM>(index));
        }
    }
    if (!devices.empty()) {
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
    }
}

void AddTooltip(HWND control, const wchar_t* text) {
    HWND tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, g_window, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (!tooltip) {
        return;
    }
    TOOLINFOW information{};
    information.cbSize = sizeof(information);
    information.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    information.hwnd = g_window;
    information.uId = reinterpret_cast<UINT_PTR>(control);
    information.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(tooltip, TTM_ADDTOOLW, 0,
                 reinterpret_cast<LPARAM>(&information));
}

void CreateControls() {
    g_inputLabel = CreateChild(g_window, 0, L"STATIC", L"Микрофон",
                               SS_LEFT, 0);
    g_outputLabel = CreateChild(g_window, 0, L"STATIC", L"Колонки",
                                SS_LEFT, 0);
    g_microphonePicker = CreateChild(g_window, 0, WC_COMBOBOXW, L"",
        CBS_DROPDOWNLIST | CBS_HASSTRINGS | CBS_OWNERDRAWFIXED | WS_VSCROLL | WS_TABSTOP,
        kMicrophonePicker);
    g_speakerPicker = CreateChild(g_window, 0, WC_COMBOBOXW, L"",
        CBS_DROPDOWNLIST | CBS_HASSTRINGS | CBS_OWNERDRAWFIXED | WS_VSCROLL | WS_TABSTOP,
        kSpeakerPicker);
    g_aboutButton = CreateChild(g_window, 0, L"BUTTON", L"О программе",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kAboutButton);
    g_themeButton = CreateChild(g_window, 0, L"BUTTON", L"Тема",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kThemeButton);

    g_microphoneSlider = CreateChild(g_window, 0, TRACKBAR_CLASSW, L"",
        TBS_VERT | TBS_REVERSED | TBS_NOTICKS | TBS_TOOLTIPS | WS_TABSTOP,
        kMicrophoneSlider);
    g_speakerSlider = CreateChild(g_window, 0, TRACKBAR_CLASSW, L"",
        TBS_VERT | TBS_REVERSED | TBS_NOTICKS | TBS_TOOLTIPS | WS_TABSTOP,
        kSpeakerSlider);
    SendMessageW(g_microphoneSlider, TBM_SETRANGE, TRUE,
                 MAKELONG(kMinimumVolume, kMaximumVolume));
    SendMessageW(g_speakerSlider, TBM_SETRANGE, TRUE,
                 MAKELONG(kMinimumVolume, kMaximumVolume));
    SetWindowSubclass(g_microphoneSlider, TrackbarTooltipProcedure,
                      kMicrophoneSlider, 0);
    SetWindowSubclass(g_speakerSlider, TrackbarTooltipProcedure,
                      kSpeakerSlider, 0);

    CreateChild(g_window, 0, L"BUTTON", L"▲",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kMicrophoneUp);
    CreateChild(g_window, 0, L"BUTTON", L"▼",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kMicrophoneDown);
    CreateChild(g_window, 0, L"BUTTON", L"▲",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kSpeakerUp);
    CreateChild(g_window, 0, L"BUTTON", L"▼",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kSpeakerDown);
    g_microphoneValue = CreateChild(g_window, WS_EX_CLIENTEDGE, L"EDIT", L"100",
        ES_NUMBER | ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, kMicrophoneValue);
    g_speakerValue = CreateChild(g_window, WS_EX_CLIENTEDGE, L"EDIT", L"100",
        ES_NUMBER | ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, kSpeakerValue);
    g_microphoneNoise = CreateChild(g_window, 0, L"BUTTON", L"Шумоподавление",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kMicrophoneNoise);
    g_speakerNoise = CreateChild(g_window, 0, L"BUTTON", L"Шумоподавление",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, kSpeakerNoise);
    g_deviceNote = CreateChild(g_window, 0, L"STATIC", L"",
                               SS_LEFT | SS_NOPREFIX, kDeviceNote);
    g_status = CreateChild(g_window, 0, L"STATIC", L"",
                           SS_LEFT | SS_NOPREFIX, kStatus);

    SendMessageW(g_inputLabel, WM_SETFONT, reinterpret_cast<WPARAM>(g_sectionFont), TRUE);
    SendMessageW(g_outputLabel, WM_SETFONT, reinterpret_cast<WPARAM>(g_sectionFont), TRUE);
    SendMessageW(g_microphoneValue, WM_SETFONT, reinterpret_cast<WPARAM>(g_valueFont), TRUE);
    SendMessageW(g_speakerValue, WM_SETFONT, reinterpret_cast<WPARAM>(g_valueFont), TRUE);
    SendMessageW(g_deviceNote, WM_SETFONT, reinterpret_cast<WPARAM>(g_smallFont), TRUE);
    SendMessageW(g_status, WM_SETFONT, reinterpret_cast<WPARAM>(g_smallFont), TRUE);
}
void LayoutControls(int width, int height) {
    const int margin = 12;
    const int gap = 10;
    const int availableWidth = std::max(400, width - margin * 2);
    const int cardWidth = (availableWidth - gap) / 2;
    const int leftX = margin;
    const int rightX = margin + cardWidth + gap;
    const int pickerY = kCardTop + 39;
    const int sliderY = kCardTop + 77;
    const int sliderHeight = kCardHeight - 128;
    const int sliderWidth = 34;
    const int actionInset = 50;
    const int actionWidth = std::max(86, cardWidth - actionInset - 12);
    const int buttonHeight = 32;
    const int editHeight = 32;
    const int actionTop = kCardTop + 92;
    const int actionGap = 4;
    const int valueWidth = std::min(82, actionWidth);
    const int checkboxY = kCardTop + kCardHeight - 34;
    const int footerTop = kCardTop + kCardHeight + 10;

    HDWP defer = BeginDeferWindowPos(18);
    auto place = [&defer](HWND control, int x, int y, int w, int h) {
        if (!control) return;
        if (defer) {
            defer = DeferWindowPos(defer, control, nullptr, x, y, w, h,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            SetWindowPos(control, nullptr, x, y, w, h,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
    };

    place(g_inputLabel, leftX + 20, kCardTop + 8, cardWidth - 34, 24);
    place(g_outputLabel, rightX + 20, kCardTop + 8, cardWidth - 34, 24);
    place(g_microphonePicker, leftX + 12, pickerY, cardWidth - 24, 28);
    place(g_speakerPicker, rightX + 12, pickerY, cardWidth - 24, 28);
    place(g_aboutButton, width - margin - 92, 15, 92, 30);
    place(g_themeButton, width - margin - 92 - 6 - 34, 15, 34, 30);
    place(g_microphoneSlider, leftX + 9, sliderY, sliderWidth, sliderHeight);
    place(g_speakerSlider, rightX + 9, sliderY, sliderWidth, sliderHeight);

    place(GetDlgItem(g_window, kMicrophoneUp), leftX + actionInset, actionTop,
          actionWidth, buttonHeight);
    place(g_microphoneValue, leftX + actionInset + (actionWidth - valueWidth) / 2,
          actionTop + buttonHeight + actionGap, valueWidth, editHeight);
    place(GetDlgItem(g_window, kMicrophoneDown), leftX + actionInset,
          actionTop + buttonHeight + actionGap + editHeight + actionGap,
          actionWidth, buttonHeight);
    place(GetDlgItem(g_window, kSpeakerUp), rightX + actionInset, actionTop,
          actionWidth, buttonHeight);
    place(g_speakerValue, rightX + actionInset + (actionWidth - valueWidth) / 2,
          actionTop + buttonHeight + actionGap, valueWidth, editHeight);
    place(GetDlgItem(g_window, kSpeakerDown), rightX + actionInset,
          actionTop + buttonHeight + actionGap + editHeight + actionGap,
          actionWidth, buttonHeight);
    place(g_microphoneNoise, leftX + 12, checkboxY, cardWidth - 24, 22);
    place(g_speakerNoise, rightX + 12, checkboxY, cardWidth - 24, 22);
    place(g_deviceNote, margin + 10, footerTop + 5, availableWidth - 20, 26);
    place(g_status, margin + 10, footerTop + 33, availableWidth - 20, 15);
    if (defer) {
        EndDeferWindowPos(defer);
    }
}
void SetVolumeControls(int microphone, int speakers) {
    g_updatingControls = true;
    g_microphonePercent = std::clamp(microphone, kMinimumVolume, kMaximumVolume);
    g_speakerPercent = std::clamp(speakers, kMinimumVolume, kMaximumVolume);
    SendMessageW(g_microphoneSlider, TBM_SETPOS, TRUE,
                 kMinimumVolume + kMaximumVolume - g_microphonePercent);
    SendMessageW(g_speakerSlider, TBM_SETPOS, TRUE,
                 kMinimumVolume + kMaximumVolume - g_speakerPercent);
    SetWindowTextW(g_microphoneValue, std::to_wstring(g_microphonePercent).c_str());
    SetWindowTextW(g_speakerValue, std::to_wstring(g_speakerPercent).c_str());
    g_microphoneBridge.SetGainPercent(g_microphonePercent);
    g_speakerBridge.SetGainPercent(g_speakerPercent);
    g_updatingControls = false;
}

void UpdateStatus() {
    std::wstring status;
    if (!g_voiceMeeterReady) {
        status = g_voiceMeeterError;
    } else {
        status = L"Микрофон: " + g_microphoneBridge.Status() +
                 L"   Колонки: " + g_speakerBridge.Status();
    }
    SetWindowTextW(g_status, status.c_str());
}

void RestartAudioBridges() {
    g_microphoneBridge.Stop();
    g_speakerBridge.Stop();
    if (!g_virtualEndpointsReady) {
        UpdateStatus();
        return;
    }

    const std::wstring microphoneId = GetComboDeviceId(g_microphonePicker, g_microphones);
    const std::wstring speakerId = GetComboDeviceId(g_speakerPicker, g_speakers);
    if (microphoneId.empty() || speakerId.empty()) {
        SetWindowTextW(g_status, L"Выберите физический микрофон и устройство вывода.");
        return;
    }

    g_microphoneBridge.SetGainPercent(g_microphonePercent);
    g_microphoneBridge.SetNoiseSuppression(g_microphoneNoiseEnabled);
    g_speakerBridge.SetGainPercent(g_speakerPercent);
    g_speakerBridge.SetNoiseSuppression(g_speakerNoiseEnabled);
    g_microphoneBridge.Start(microphoneId, g_virtualEndpoints.micInjection, false);
    g_speakerBridge.Start(g_virtualEndpoints.appPlayback, speakerId, true);
    UpdateStatus();
}

bool DeviceListsEqual(const std::vector<AudioDevice>& left,
                      const std::vector<AudioDevice>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t index = 0; index < left.size(); ++index) {
        if (left[index].id != right[index].id ||
            left[index].name != right[index].name) {
            return false;
        }
    }
    return true;
}

bool SelectDeviceById(HWND combo, const std::vector<AudioDevice>& devices,
                      const std::wstring& id) {
    const auto found = std::find_if(devices.begin(), devices.end(),
        [&id](const AudioDevice& device) { return device.id == id; });
    if (found == devices.end()) {
        return false;
    }
    const auto index = std::distance(devices.begin(), found);
    return SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0) !=
           CB_ERR;
}

void RefreshDevicePickers() {
    bool microphonesQueried = false;
    bool speakersQueried = false;
    auto microphones = EnumerateDevices(eCapture, true, &microphonesQueried);
    auto speakers = EnumerateDevices(eRender, true, &speakersQueried);
    if (!microphonesQueried || !speakersQueried) {
        return;
    }
    if (DeviceListsEqual(g_microphones, microphones) &&
        DeviceListsEqual(g_speakers, speakers)) {
        return;
    }

    const std::wstring previousMicrophone =
        GetComboDeviceId(g_microphonePicker, g_microphones);
    const std::wstring previousSpeaker =
        GetComboDeviceId(g_speakerPicker, g_speakers);
    g_microphones = std::move(microphones);
    g_speakers = std::move(speakers);

    FillDevicePicker(g_microphonePicker, g_microphones);
    FillDevicePicker(g_speakerPicker, g_speakers);
    if (!SelectDeviceById(g_microphonePicker, g_microphones,
                          g_preferredMicrophoneId)) {
        SelectDeviceById(g_microphonePicker, g_microphones, previousMicrophone);
    }
    if (!SelectDeviceById(g_speakerPicker, g_speakers, g_preferredSpeakerId)) {
        SelectDeviceById(g_speakerPicker, g_speakers, previousSpeaker);
    }

    const std::wstring currentMicrophone =
        GetComboDeviceId(g_microphonePicker, g_microphones);
    const std::wstring currentSpeaker =
        GetComboDeviceId(g_speakerPicker, g_speakers);
    if (currentMicrophone != previousMicrophone ||
        currentSpeaker != previousSpeaker) {
        RestartAudioBridges();
    }
}
void SetOneVolume(bool microphone, int percent) {
    percent = std::clamp(percent, kMinimumVolume, kMaximumVolume);
    if (microphone) {
        g_microphonePercent = percent;
        g_microphoneBridge.SetGainPercent(percent);
        g_updatingControls = true;
        SendMessageW(g_microphoneSlider, TBM_SETPOS, TRUE,
                     kMinimumVolume + kMaximumVolume - percent);
        InvalidateRect(g_microphoneSlider, nullptr, FALSE);
        SetWindowTextW(g_microphoneValue, std::to_wstring(percent).c_str());
        g_updatingControls = false;
    } else {
        g_speakerPercent = percent;
        g_speakerBridge.SetGainPercent(percent);
        g_updatingControls = true;
        SendMessageW(g_speakerSlider, TBM_SETPOS, TRUE,
                     kMinimumVolume + kMaximumVolume - percent);
        InvalidateRect(g_speakerSlider, nullptr, FALSE);
        SetWindowTextW(g_speakerValue, std::to_wstring(percent).c_str());
        g_updatingControls = false;
    }
    ScheduleSettingsSave();
}

void CommitValueField(bool microphone) {
    HWND edit = microphone ? g_microphoneValue : g_speakerValue;
    wchar_t buffer[16]{};
    GetWindowTextW(edit, buffer, static_cast<int>(std::size(buffer)));
    if (buffer[0] == L'\0') {
        SetOneVolume(microphone, 100);
        return;
    }
    wchar_t* end = nullptr;
    const long parsed = std::wcstol(buffer, &end, 10);
    if (end == buffer || *end != L'\0') {
        SetOneVolume(microphone, 100);
        return;
    }
    SetOneVolume(microphone, static_cast<int>(std::clamp(
        parsed, static_cast<long>(kMinimumVolume), static_cast<long>(kMaximumVolume))));
}

LRESULT CALLBACK VolumeEditSubclass(HWND control, UINT message, WPARAM wParam,
                                     LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data) {
    (void)subclassId;
    (void)lParam;
    if (message == WM_KEYDOWN && wParam == VK_RETURN) {
        CommitValueField(data != 0);
        SetFocus(g_window);
        return 0;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

void OpenLinkOrExplain(HWND owner, const wchar_t* url, const wchar_t* explanation) {
    if (url && url[0] != L'\0') {
        ShellExecuteW(owner, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        MessageBoxW(owner, explanation, L"SoundLevel", MB_OK | MB_ICONINFORMATION);
    }
}

LRESULT CALLBACK AboutWindowProcedure(HWND window, UINT message,
                                      WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE: {
        HWND description = CreateChild(window, 0, L"STATIC",
            L"SoundLevel 1.0.1\n\nОткрытая библиотека SpeexDSP обрабатывает микрофон и звук звонка.\nVoicemeeter Banana от VB-Audio предоставляет виртуальные устройства и распространяется как donationware.",
            SS_LEFT, 0);
        HWND buttons[] = {
            CreateChild(window, 0, L"BUTTON", L"Поддержать SoundLevel",
                        BS_PUSHBUTTON | WS_TABSTOP, kAboutDonate),
            CreateChild(window, 0, L"BUTTON", L"GitHub проекта",
                        BS_PUSHBUTTON | WS_TABSTOP, kAboutGithub),
            CreateChild(window, 0, L"BUTTON", L"Voicemeeter Banana",
                        BS_PUSHBUTTON | WS_TABSTOP, kAboutVoiceMeeter),
            CreateChild(window, 0, L"BUTTON", L"Лицензия и донат VB-Audio",
                        BS_PUSHBUTTON | WS_TABSTOP, kAboutVoiceMeeterDonate)
        };
        SetWindowPos(description, nullptr, 18, 18, 350, 98,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        for (size_t index = 0; index < std::size(buttons); ++index) {
            SetWindowPos(buttons[index], nullptr, 18, 128 + static_cast<int>(index) * 38,
                         350, 30, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kAboutDonate:
            OpenLinkOrExplain(window, kSoundLevelDonateUrl,
                L"Ссылка на донат SoundLevel появится после выбора площадки.");
            return 0;
        case kAboutGithub:
            OpenLinkOrExplain(window, kSoundLevelGithubUrl,
                L"Ссылка на GitHub появится после публикации проекта.");
            return 0;
        case kAboutVoiceMeeter:
            OpenLinkOrExplain(window, kVoiceMeeterUrl, L"");
            return 0;
        case kAboutVoiceMeeterDonate:
            OpenLinkOrExplain(window, kVoiceMeeterLicenseUrl, L"");
            return 0;
        default:
            break;
        }
        break;
    case WM_CLOSE:
        EnableWindow(g_window, TRUE);
        SetActiveWindow(g_window);
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        g_aboutWindow = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void ShowAbout() {
    if (g_aboutWindow) {
        SetForegroundWindow(g_aboutWindow);
        return;
    }
    const wchar_t className[] = L"SoundLevelAboutWindow";
    g_aboutWindow = CreateWindowExW(WS_EX_DLGMODALFRAME, className, L"О программе",
        WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 400, 350,
        g_window, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_aboutWindow) {
        RECT parent{};
        RECT child{};
        GetWindowRect(g_window, &parent);
        GetWindowRect(g_aboutWindow, &child);
        SetWindowPos(g_aboutWindow, nullptr,
            parent.left + ((parent.right - parent.left) - (child.right - child.left)) / 2,
            parent.top + ((parent.bottom - parent.top) - (child.bottom - child.top)) / 2,
            0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        EnableWindow(g_window, FALSE);
        ShowWindow(g_aboutWindow, SW_SHOW);
    }
}

bool IsAutoStartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            LR"(Software\Microsoft\Windows\CurrentVersion\Run)",
            0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD size = 0;
    const LONG result = RegQueryValueExW(key, L"SoundLevel", nullptr,
                                         &type, nullptr, &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_SZ && size > 0;
}

bool SetAutoStartEnabled(bool enabled) {
    constexpr wchar_t runKey[] =
        LR"(Software\Microsoft\Windows\CurrentVersion\Run)";
    constexpr wchar_t runValue[] = L"SoundLevel";
    HKEY key = nullptr;
    if (!enabled) {
        const LONG opened = RegOpenKeyExW(HKEY_CURRENT_USER, runKey, 0,
                                          KEY_SET_VALUE, &key);
        if (opened == ERROR_FILE_NOT_FOUND) {
            return true;
        }
        if (opened != ERROR_SUCCESS) {
            return false;
        }
        const LONG deleted = RegDeleteValueW(key, runValue);
        RegCloseKey(key);
        return deleted == ERROR_SUCCESS || deleted == ERROR_FILE_NOT_FOUND;
    }

    const LONG created = RegCreateKeyExW(
        HKEY_CURRENT_USER, runKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE, nullptr, &key, nullptr);
    if (created != ERROR_SUCCESS) {
        return false;
    }

    std::array<wchar_t, 32768> executable{};
    const DWORD length = GetModuleFileNameW(
        nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length >= executable.size()) {
        RegCloseKey(key);
        return false;
    }
    std::wstring command(1, static_cast<wchar_t>(34));
    command.append(executable.data(), length);
    command.push_back(static_cast<wchar_t>(34));
    command += L" --tray";
    const DWORD bytes = static_cast<DWORD>(
        (command.size() + 1) * sizeof(wchar_t));
    const LONG written = RegSetValueExW(
        key, runValue, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()), bytes);
    RegCloseKey(key);
    return written == ERROR_SUCCESS;
}

bool AddTrayIcon(HWND window) {
    NOTIFYICONDATAW information{};
    information.cbSize = sizeof(information);
    information.hWnd = window;
    information.uID = kTrayIconId;
    information.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    information.uCallbackMessage = kTrayCallbackMessage;
    information.hIcon = reinterpret_cast<HICON>(
        GetClassLongPtrW(window, GCLP_HICONSM));
    if (!information.hIcon) {
        information.hIcon = reinterpret_cast<HICON>(
            GetClassLongPtrW(window, GCLP_HICON));
    }
    std::wcsncpy(information.szTip, L"SoundLevel",
                 std::size(information.szTip) - 1);
    g_trayIconAdded = Shell_NotifyIconW(NIM_ADD, &information) != FALSE;
    return g_trayIconAdded;
}

void RemoveTrayIcon(HWND window) {
    if (!g_trayIconAdded) {
        return;
    }
    NOTIFYICONDATAW information{};
    information.cbSize = sizeof(information);
    information.hWnd = window;
    information.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &information);
    g_trayIconAdded = false;
}

void ShowMainWindow(HWND window) {
    ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}

void ExitApplication(HWND window) {
    KillTimer(window, kRefreshTimer);
    KillTimer(window, kDeviceRefreshTimer);
    KillTimer(window, kSettingsSaveTimer);
    SaveSettings();
    RemoveTrayIcon(window);
    if (g_aboutWindow) {
        EnableWindow(window, TRUE);
        DestroyWindow(g_aboutWindow);
        g_aboutWindow = nullptr;
    }
    g_microphoneBridge.Stop();
    g_speakerBridge.Stop();
    g_voiceMeeter.Disconnect();
    DestroyWindow(window);
}

void ShowTrayMenu(HWND window) {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    AppendMenuW(menu, MF_STRING, kTrayOpenCommand, L"Открыть SoundLevel");
    AppendMenuW(menu, MF_STRING |
        (IsAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED),
        kTrayAutoStartCommand, L"Запускать при входе в Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExitCommand, L"Выход");

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(window);
    const UINT command = TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
        cursor.x, cursor.y, 0, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (command) {
    case kTrayOpenCommand:
        ShowMainWindow(window);
        break;
    case kTrayAutoStartCommand:
        if (!SetAutoStartEnabled(!IsAutoStartEnabled())) {
            MessageBoxW(window, L"Не удалось изменить параметр автозапуска.",
                        L"SoundLevel", MB_OK | MB_ICONERROR);
        }
        break;
    case kTrayExitCommand:
        ExitApplication(window);
        break;
    default:
        break;
    }
}
void InitializeAudio() {
    g_voiceMeeterReady = g_voiceMeeter.Connect(&g_voiceMeeterError);

    g_virtualEndpoints.appPlayback = FindEndpointAny(
        eRender, {L"Voicemeeter Input", L"Voicemeeter In 6"});
    g_virtualEndpoints.micInjection = FindEndpointAny(
        eRender, {L"Voicemeeter AUX Input", L"Voicemeeter In 7"});
    g_virtualEndpoints.appMicrophone = FindEndpointAny(
        eCapture, {L"Voicemeeter.out B2", L"Voicemeeter AUX Output",
                   L"Voicemeeter Out B2"});
    g_virtualEndpointsReady = !g_virtualEndpoints.appPlayback.empty() &&
                              !g_virtualEndpoints.micInjection.empty() &&
                              !g_virtualEndpoints.appMicrophone.empty();
    if (!g_virtualEndpointsReady) {
        g_voiceMeeterError =
            L"Не найдены Voicemeeter Input/AUX Input (вывод) или Voicemeeter Out B2 (микрофон). Проверьте драйверы и перезагрузите Windows.";
        if (g_voiceMeeterReady) {
            g_voiceMeeter.Disconnect();
        }
        g_voiceMeeterReady = false;
    }

    g_microphones = EnumerateDevices(eCapture, true);
    g_speakers = EnumerateDevices(eRender, true);
    FillDevicePicker(g_microphonePicker, g_microphones);
    FillDevicePicker(g_speakerPicker, g_speakers);
    SelectDeviceById(g_microphonePicker, g_microphones, g_preferredMicrophoneId);
    SelectDeviceById(g_speakerPicker, g_speakers, g_preferredSpeakerId);

    EnableWindow(g_microphoneNoise, g_virtualEndpointsReady);
    EnableWindow(g_speakerNoise, g_virtualEndpointsReady);
    SetWindowTextW(g_deviceNote,
        L"В звонке: микрофон — Voicemeeter Out B2 (AUX Output).\n"
        L"Вывод звонка — Voicemeeter Input (воспроизведение; иногда In 6).");
    RestartAudioBridges();
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message,
                                 WPARAM wParam, LPARAM lParam) {
    if (g_taskbarCreatedMessage != 0 &&
        message == g_taskbarCreatedMessage) {
        g_trayIconAdded = false;
        AddTrayIcon(window);
        return 0;
    }
    switch (message) {
    case WM_CREATE: {
        g_window = window;
        CreateControls();
        LayoutControls(kDefaultClientWidth, kDefaultClientHeight);
        SetVolumeControls(g_microphonePercent, g_speakerPercent);
        const wchar_t* tooltip =
            L"SpeexDSP подавляет постоянный фон. Обработка добавляет небольшую задержку и может менять звучание.";
        AddTooltip(g_microphoneNoise, tooltip);
        AddTooltip(g_speakerNoise, tooltip);
        AddTooltip(g_themeButton, L"Переключить тему");
        InitializeAudio();
        SetTimer(window, kRefreshTimer, kRefreshIntervalMs, nullptr);
        SetTimer(window, kDeviceRefreshTimer, kDeviceRefreshIntervalMs, nullptr);
        UpdateStatus();
        AddTrayIcon(window);
        return 0;
    }
    case kTrayCallbackMessage:
        if (wParam != kTrayIconId) {
            return 0;
        }
        switch (static_cast<UINT>(lParam)) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            ShowMainWindow(window);
            return 0;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowTrayMenu(window);
            return 0;
        default:
            return 0;
        }
    case WM_SIZE:
        LayoutControls(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        RECT rectangle{0, 0, kDefaultClientWidth, kDefaultClientHeight};
        AdjustWindowRectEx(&rectangle,
            static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)),
            FALSE, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)));
        limits->ptMinTrackSize.x = rectangle.right - rectangle.left;
        limits->ptMinTrackSize.y = rectangle.bottom - rectangle.top;
        return 0;
    }
    case WM_VSCROLL: {
        HWND slider = reinterpret_cast<HWND>(lParam);
        if (g_updatingControls) return 0;
        if (slider == g_microphoneSlider) {
            SetOneVolume(true, VolumeFromSlider(slider));
        } else if (slider == g_speakerSlider) {
            SetOneVolume(false, VolumeFromSlider(slider));
        }
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const int notification = HIWORD(wParam);
        if ((id == kMicrophonePicker || id == kSpeakerPicker) &&
            notification == CBN_SELCHANGE) {
            if (id == kMicrophonePicker) {
                g_preferredMicrophoneId =
                    GetComboDeviceId(g_microphonePicker, g_microphones);
            } else {
                g_preferredSpeakerId =
                    GetComboDeviceId(g_speakerPicker, g_speakers);
            }
            ScheduleSettingsSave();
            RestartAudioBridges();
            return 0;
        }
        if (notification == BN_CLICKED) {
            switch (id) {
            case kAboutButton:
                ShowAbout();
                return 0;
            case kThemeButton:
                g_darkTheme = !g_darkTheme;
                UpdateThemeBrushes();
                ScheduleSettingsSave();
                RedrawWindow(window, nullptr, nullptr,
                    RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
                return 0;
            case kMicrophoneUp: SetOneVolume(true, g_microphonePercent + kVolumeStep); return 0;
            case kMicrophoneDown: SetOneVolume(true, g_microphonePercent - kVolumeStep); return 0;
            case kSpeakerUp: SetOneVolume(false, g_speakerPercent + kVolumeStep); return 0;
            case kSpeakerDown: SetOneVolume(false, g_speakerPercent - kVolumeStep); return 0;
            case kMicrophoneNoise:
                g_microphoneNoiseEnabled = !g_microphoneNoiseEnabled;
                g_microphoneBridge.SetNoiseSuppression(g_microphoneNoiseEnabled);
                ScheduleSettingsSave();
                InvalidateRect(g_microphoneNoise, nullptr, TRUE);
                return 0;
            case kSpeakerNoise:
                g_speakerNoiseEnabled = !g_speakerNoiseEnabled;
                g_speakerBridge.SetNoiseSuppression(g_speakerNoiseEnabled);
                ScheduleSettingsSave();
                InvalidateRect(g_speakerNoise, nullptr, TRUE);
                return 0;
            default:
                break;
            }
        }
        if ((id == kMicrophoneValue || id == kSpeakerValue) &&
            notification == EN_KILLFOCUS) {
            CommitValueField(id == kMicrophoneValue);
            return 0;
        }
        return 0;
    }
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lParam);
        if (header && header->code == TTN_GETDISPINFOW) {
            HWND microphoneTip = reinterpret_cast<HWND>(
                SendMessageW(g_microphoneSlider, TBM_GETTOOLTIPS, 0, 0));
            HWND speakerTip = reinterpret_cast<HWND>(
                SendMessageW(g_speakerSlider, TBM_GETTOOLTIPS, 0, 0));
            const bool microphone = header->idFrom ==
                    reinterpret_cast<UINT_PTR>(g_microphoneSlider) ||
                header->idFrom == kMicrophoneSlider || header->hwndFrom == microphoneTip;
            const bool speaker = header->idFrom ==
                    reinterpret_cast<UINT_PTR>(g_speakerSlider) ||
                header->idFrom == kSpeakerSlider || header->hwndFrom == speakerTip;
            if (microphone || speaker) {
                auto* information = reinterpret_cast<NMTTDISPINFOW*>(lParam);
                const int percent = VolumeFromSlider(
                    microphone ? g_microphoneSlider : g_speakerSlider);
                if (percent == 0) {
                    std::swprintf(information->szText,
                                  std::size(information->szText), L"0%% (тишина)");
                } else {
                    const float decibels = (percent - 100) * 0.2f;
                    std::swprintf(information->szText,
                                  std::size(information->szText),
                                  L"%d%% (%+.1f дБ)", percent, decibels);
                }
                information->lpszText = information->szText;
                return 0;
            }
        }
        break;
    }
    case WM_PAINT:
        PaintMainWindow(window);
        return 0;
    case WM_ERASEBKGND:
        if (g_backgroundBrush) {
            RECT client{};
            GetClientRect(window, &client);
            FillRect(reinterpret_cast<HDC>(wParam), &client, g_backgroundBrush);
            return 1;
        }
        break;
    case WM_DRAWITEM: {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item->CtlType == ODT_COMBOBOX) {
            DrawComboItem(item);
        } else {
            DrawButton(item);
        }
        return TRUE;
    }
    case WM_MEASUREITEM: {
        auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (item->CtlType == ODT_COMBOBOX) {
            item->itemHeight = 24;
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const ThemeColors& theme = CurrentTheme();
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, theme.text);
        return reinterpret_cast<LRESULT>(g_cardBrush);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        const ThemeColors& theme = CurrentTheme();
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, theme.card);
        SetTextColor(dc, theme.text);
        return reinterpret_cast<LRESULT>(g_cardBrush);
    }
    case WM_TIMER:
        if (wParam == kDeviceRefreshTimer) {
            RefreshDevicePickers();
            return 0;
        }
        if (wParam == kRefreshTimer) {
            UpdateStatus();
            return 0;
        }
        if (wParam == kSettingsSaveTimer) {
            KillTimer(window, kSettingsSaveTimer);
            SaveSettings();
            return 0;
        }
        break;
    case WM_CLOSE:
        if (g_trayIconAdded) {
            ShowWindow(window, SW_HIDE);
        } else {
            ExitApplication(window);
        }
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wParam != 0) {
            ExitApplication(window);
        }
        return 0;
    case WM_DESTROY:
        RemoveTrayIcon(window);
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

bool RegisterMainWindowClass(HINSTANCE instance) {
    const wchar_t className[] = L"SoundLevelWindow";
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = className;
    windowClass.hIcon = static_cast<HICON>(LoadImageW(
        instance, MAKEINTRESOURCEW(kSoundLevelIconResource), IMAGE_ICON,
        48, 48, LR_DEFAULTCOLOR));
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(
        instance, MAKEINTRESOURCEW(kSoundLevelIconResource), IMAGE_ICON,
        16, 16, LR_DEFAULTCOLOR));
    if (!windowClass.hIcon) {
        windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    if (!windowClass.hIconSm) {
        windowClass.hIconSm = windowClass.hIcon;
    }
    return RegisterClassExW(&windowClass) != 0;
}

bool RegisterAboutWindowClass(HINSTANCE instance) {
    const wchar_t className[] = L"SoundLevelAboutWindow";
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = AboutWindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = className;
    return RegisterClassExW(&windowClass) != 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine,
                    int showCommand) {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(comResult)) {
        MessageBoxW(nullptr, L"Не удалось запустить Windows Audio API.",
                    L"SoundLevel", MB_OK | MB_ICONERROR);
        return 1;
    }

    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    LoadSettings();
    INITCOMMONCONTROLSEX commonControls{sizeof(INITCOMMONCONTROLSEX), ICC_BAR_CLASSES};
    InitCommonControlsEx(&commonControls);
    CreateUiResources();

    if (!RegisterMainWindowClass(instance) || !RegisterAboutWindowClass(instance)) {
        DestroyUiResources();
        CoUninitialize();
        return 1;
    }

    RECT bounds{0, 0, kDefaultClientWidth, kDefaultClientHeight};
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&bounds, style, FALSE, 0);
    HWND window = CreateWindowExW(0, L"SoundLevelWindow", L"SoundLevel",
        style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    if (!window) {
        DestroyUiResources();
        CoUninitialize();
        return 1;
    }

    const bool startInTray = commandLine &&
        std::wcscmp(commandLine, L"--tray") == 0 && g_trayIconAdded;
    ShowWindow(window, startInTray ? SW_HIDE : showCommand);
    UpdateWindow(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    DestroyUiResources();
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
