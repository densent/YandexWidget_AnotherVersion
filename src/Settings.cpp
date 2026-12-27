#include "Settings.h"

#include "Json.h"
#include "Util.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

const wchar_t* LayoutModeName(LayoutMode mode) {
    switch (mode) {
        case LayoutMode::Expanded: return L"Развёрнутый";
        case LayoutMode::Compact: return L"Компактный";
        case LayoutMode::Mini: return L"Мини";
    }
    return L"Развёрнутый";
}

LayoutMode ParseLayoutMode(const std::string& value, LayoutMode fallback) {
    if (value == "expanded" || value == "full") return LayoutMode::Expanded;
    if (value == "compact" || value == "standard") return LayoutMode::Compact;
    if (value == "mini" || value == "minimal") return LayoutMode::Mini;
    return fallback;
}

const wchar_t* IdleBehaviorName(IdleBehavior behavior) {
    switch (behavior) {
        case IdleBehavior::Placeholder: return L"Заглушка";
        case IdleBehavior::Icon: return L"Иконка";
        case IdleBehavior::Hide: return L"Скрыть";
    }
    return L"Заглушка";
}

IdleBehavior ParseIdleBehavior(const std::string& value, IdleBehavior fallback) {
    if (value == "placeholder" || value == "full") return IdleBehavior::Placeholder;
    if (value == "icon" || value == "mini") return IdleBehavior::Icon;
    if (value == "hide" || value == "hidden") return IdleBehavior::Hide;
    return fallback;
}

Settings Settings::Defaults() {
    return Settings{};
}

void Settings::Sanitize() {
    if (theme != "dark" && theme != "light" && theme != "auto") {
        theme = "auto";
    }
    const auto isHex = [](const std::string& color) {
        if (color.size() != 7 || color.front() != '#') return false;
        for (size_t i = 1; i < color.size(); ++i) {
            const char c = color[i];
            const bool digit = c >= '0' && c <= '9';
            const bool lower = c >= 'a' && c <= 'f';
            const bool upper = c >= 'A' && c <= 'F';
            if (!digit && !lower && !upper) return false;
        }
        return true;
    };
    if (accentColor != "auto" && !isHex(accentColor)) {
        accentColor = "#8B6CF6";
    }
    if (session.empty()) {
        session = "auto";
    }

    panelOpacity = std::clamp(panelOpacity, 0.50, 1.0);
    expandedWidth = std::clamp(expandedWidth, 320, 440);
    animationSpeed = std::clamp(animationSpeed, 0.25, 3.0);
    offsetFromTray = std::clamp(offsetFromTray, 0, 64);
    verticalMargin = std::clamp(verticalMargin, 0, 8);
    showWhenIdle = idleBehavior != IdleBehavior::Hide;
}

Settings Settings::Load(const std::filesystem::path& path, bool* existed, std::string* error) {
    Settings settings = Defaults();
    if (existed != nullptr) {
        *existed = false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return settings;
    }
    if (existed != nullptr) {
        *existed = true;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();
    std::string parseError;
    const auto root = Json::Parse(text, &parseError);
    if (!root || !root->IsObject()) {
        if (error != nullptr) {
            *error = parseError.empty() ? "root value must be an object" : parseError;
        }
        return settings;
    }

    const auto readString = [&](const char* key, std::string& target) {
        if (const Json* value = root->Find(key); value != nullptr && value->IsString()) {
            target = value->AsString();
        }
    };
    const auto readBool = [&](const char* key, bool& target) {
        if (const Json* value = root->Find(key); value != nullptr && value->IsBool()) {
            target = value->AsBool();
        }
    };
    const auto readDouble = [&](const char* key, double& target) {
        if (const Json* value = root->Find(key); value != nullptr && value->IsNumber()) {
            target = value->AsNumber();
        }
    };
    const auto readInt = [&](const char* key, int& target) {
        if (const Json* value = root->Find(key); value != nullptr && value->IsNumber()) {
            target = value->AsInt();
        }
    };

    readString("theme", settings.theme);
    readString("accentColor", settings.accentColor);
    readDouble("panelOpacity", settings.panelOpacity);
    readInt("expandedWidth", settings.expandedWidth);
    readBool("showWaveform", settings.showWaveform);
    readBool("showProgress", settings.showProgress);

    if (const Json* layoutValue = root->Find("layout"); layoutValue != nullptr && layoutValue->IsString()) {
        const std::string layoutName = layoutValue->AsString();
        if (layoutName == "auto") {
            settings.autoLayout = true;
            settings.layout = LayoutMode::Expanded;
        } else {
            settings.autoLayout = false;
            settings.layout = ParseLayoutMode(layoutName, LayoutMode::Expanded);
        }
    }
    readBool("rememberLayout", settings.rememberLayout);

    // idleBehavior supersedes the legacy showWhenIdle flag when present.
    if (const Json* idle = root->Find("idleBehavior"); idle != nullptr && idle->IsString()) {
        settings.idleBehavior = ParseIdleBehavior(idle->AsString(), IdleBehavior::Placeholder);
    } else {
        readBool("showWhenIdle", settings.showWhenIdle);
        settings.idleBehavior = settings.showWhenIdle ? IdleBehavior::Placeholder : IdleBehavior::Hide;
    }

    readString("session", settings.session);
    readBool("animations", settings.animations);
    readDouble("animationSpeed", settings.animationSpeed);
    readInt("offsetFromTray", settings.offsetFromTray);
    readInt("verticalMargin", settings.verticalMargin);
    readBool("autoHideOnFullscreen", settings.autoHideOnFullscreen);
    readBool("middleClickPlayPause", settings.middleClickPlayPause);
    readBool("trayIcon", settings.trayIcon);

    settings.Sanitize();
    return settings;
}

bool Settings::Save(const std::filesystem::path& path, std::string* error) const {
    Json root = Json::MakeObject();
    root.Set("theme", theme);
    root.Set("accentColor", accentColor);
    root.Set("panelOpacity", std::round(panelOpacity * 100.0) / 100.0);
    root.Set("expandedWidth", expandedWidth);
    root.Set("showWaveform", showWaveform);
    root.Set("showProgress", showProgress);
    if (autoLayout) {
        root.Set("layout", "auto");
    } else {
        switch (layout) {
            case LayoutMode::Expanded: root.Set("layout", "expanded"); break;
            case LayoutMode::Compact: root.Set("layout", "compact"); break;
            case LayoutMode::Mini: root.Set("layout", "mini"); break;
        }
    }
    root.Set("rememberLayout", rememberLayout);
    switch (idleBehavior) {
        case IdleBehavior::Placeholder: root.Set("idleBehavior", "placeholder"); break;
        case IdleBehavior::Icon: root.Set("idleBehavior", "icon"); break;
        case IdleBehavior::Hide: root.Set("idleBehavior", "hide"); break;
    }
    root.Set("showWhenIdle", idleBehavior != IdleBehavior::Hide);
    root.Set("session", session);
    root.Set("animations", animations);
    root.Set("animationSpeed", std::round(animationSpeed * 100.0) / 100.0);
    root.Set("offsetFromTray", offsetFromTray);
    root.Set("verticalMargin", verticalMargin);
    root.Set("autoHideOnFullscreen", autoHideOnFullscreen);
    root.Set("middleClickPlayPause", middleClickPlayPause);
    root.Set("trayIcon", trayIcon);

    if (!util::EnsureParentDirectory(path)) {
        if (error != nullptr) *error = "cannot create settings directory";
        return false;
    }

    const std::string text = root.Dump(2) + "\n";
    const std::filesystem::path temporary = path.wstring() + L".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            if (error != nullptr) *error = "cannot open temporary settings file";
            return false;
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.flush();
        if (!file.good()) {
            if (error != nullptr) *error = "cannot write settings file";
            return false;
        }
    }

    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec;
        std::filesystem::remove(temporary, ec);
        if (error != nullptr) *error = "cannot replace settings file";
        return false;
    }
    return true;
}
