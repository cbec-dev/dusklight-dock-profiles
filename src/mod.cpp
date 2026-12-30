#include "mods/service.hpp"
#include "mods/svc/config.h"
#include "mods/svc/log.h"
#include "mods/svc/ui.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

DEFINE_MOD();
IMPORT_SERVICE(LogService, svc_log);
IMPORT_SERVICE(ConfigService, svc_config);
IMPORT_SERVICE(UiService, svc_ui);

// Direct host exports from Alek's Ultimate NX Edition (exported via DM1-b game_surface):
//   - dusk::display::mode()            -> src/dusk/switch_display.cpp
//   - dusk::config::load_arg_override  -> src/dusk/config.cpp
// Using only these two functions avoids any dependency on UserSettings or ConfigVar struct layouts.
namespace dusk::respol {
enum class Mode { Handheld = 0, Flip = 1, Docked = 2 };
}

namespace dusk::display {
respol::Mode mode();
}

namespace dusk::config {
void load_arg_override(std::string_view name, std::string_view value);
}

namespace {

// Option indices for handheld_mode / docked_mode config vars.
enum ModeChoice : int64_t {
    kModeLeaveUnchanged = 0,
    kModeOff30 = 1,
    kModeCapped = 2,
    kModeUnlimited = 3,
};

constexpr const char* kModeOptions[] = {
    "Leave Unchanged",
    "Off (30 FPS)",
    "Capped",
    "Unlimited",
};
constexpr size_t kModeOptionCount = sizeof(kModeOptions) / sizeof(kModeOptions[0]);

// Option indices for handheld_resolution / docked_resolution config vars.
// Maps to game.internalResolutionScale values (see resolution_ladder.hpp):
//   0 = Auto, 13 = 540p, 14 = 720p, 15 = 900p, 16 = 1080p
enum ResChoice : int64_t {
    kResLeaveUnchanged = 0,
    kResAuto = 1,
    kRes540p = 2,
    kRes720p = 3,
    kRes900p = 4,
    kRes1080p = 5,
};

constexpr const char* kHandheldResOptions[] = {
    "Leave Unchanged",
    "Auto",
    "540p",
    "720p",
};
constexpr size_t kHandheldResOptionCount =
    sizeof(kHandheldResOptions) / sizeof(kHandheldResOptions[0]);

constexpr const char* kDockedResOptions[] = {
    "Leave Unchanged",
    "Auto",
    "540p",
    "720p",
    "900p",
    "1080p",
};
constexpr size_t kDockedResOptionCount =
    sizeof(kDockedResOptions) / sizeof(kDockedResOptions[0]);

constexpr int64_t kMinFps = 30;
constexpr int64_t kMaxFps = 540;
constexpr int64_t kDefaultHandheldCap = 60;
constexpr int64_t kDefaultDockedCap = 120;

struct State {
    ConfigVarHandle handheld_mode = 0;
    ConfigVarHandle handheld_cap = 0;
    ConfigVarHandle handheld_res = 0;
    ConfigVarHandle docked_mode = 0;
    ConfigVarHandle docked_cap = 0;
    ConfigVarHandle docked_res = 0;
    ConfigVarHandle show_toast = 0;

    UiElementHandle status_elem = 0;

    bool initialized = false;
    bool has_applied = false;
    bool last_docked = false;
    int last_raw_mode = -1;
};

State g_state{};

// Tiny dependency-free string buffer (avoids libc snprintf / libstdc++ std::string imports).
struct Buf {
    char data[256];
    size_t len = 0;

    void append(const char* s) {
        if (!s) {
            return;
        }
        while (*s != '\0' && len + 1 < sizeof(data)) {
            data[len++] = *s++;
        }
        data[len] = '\0';
    }

    void append_int(int64_t v) {
        char tmp[24];
        size_t n = 0;
        uint64_t uv = 0;
        if (v < 0) {
            append("-");
            uv = static_cast<uint64_t>(-(v + 1)) + 1u;
        } else {
            uv = static_cast<uint64_t>(v);
        }
        do {
            tmp[n++] = static_cast<char>('0' + (uv % 10u));
            uv /= 10u;
        } while (uv != 0u && n < sizeof(tmp));
        while (n > 0 && len + 1 < sizeof(data)) {
            data[len++] = tmp[--n];
        }
        data[len] = '\0';
    }

    std::string_view view() const {
        return std::string_view(data, len);
    }

    const char* c_str() const {
        return data;
    }
};

int64_t clamp_fps(int64_t fps) {
    if (fps < kMinFps) {
        return kMinFps;
    }
    if (fps > kMaxFps) {
        return kMaxFps;
    }
    return fps;
}

int64_t clamp_mode(int64_t m) {
    if (m < kModeLeaveUnchanged || m > kModeUnlimited) {
        return kModeCapped;
    }
    return m;
}

int64_t clamp_res(int64_t r, bool docked) {
    const int64_t max_choice = docked ? kRes1080p : kRes720p;
    if (r < kResLeaveUnchanged || r > max_choice) {
        return kResLeaveUnchanged;
    }
    return r;
}

const char* res_scale_arg(int64_t res_choice) {
    switch (res_choice) {
    case kResAuto:
        return "0";
    case kRes540p:
        return "13";
    case kRes720p:
        return "14";
    case kRes900p:
        return "15";
    case kRes1080p:
        return "16";
    case kResLeaveUnchanged:
    default:
        return nullptr;
    }
}

const char* res_label(int64_t res_choice) {
    if (res_choice >= kResAuto && res_choice <= kRes1080p) {
        return kDockedResOptions[res_choice];
    }
    return nullptr;
}

int64_t read_int(ConfigVarHandle var, int64_t fallback) {
    int64_t v = fallback;
    if (var != 0 && svc_config->get_int(mod_ctx, var, &v) == MOD_OK) {
        return v;
    }
    return fallback;
}

bool read_bool(ConfigVarHandle var, bool fallback) {
    bool v = fallback;
    if (var != 0 && svc_config->get_bool(mod_ctx, var, &v) == MOD_OK) {
        return v;
    }
    return fallback;
}

const char* display_mode_label(dusk::respol::Mode m) {
    switch (m) {
    case dusk::respol::Mode::Docked:
        return "Docked";
    case dusk::respol::Mode::Flip:
        return "Flip Grip (Handheld)";
    case dusk::respol::Mode::Handheld:
    default:
        return "Handheld";
    }
}

void format_active_summary(Buf& out, dusk::respol::Mode display_mode) {
    const bool docked = (display_mode == dusk::respol::Mode::Docked);
    const int64_t choice = clamp_mode(read_int(
        docked ? g_state.docked_mode : g_state.handheld_mode, kModeCapped));
    const int64_t cap = clamp_fps(read_int(
        docked ? g_state.docked_cap : g_state.handheld_cap,
        docked ? kDefaultDockedCap : kDefaultHandheldCap));
    const int64_t res = clamp_res(read_int(
        docked ? g_state.docked_res : g_state.handheld_res, kResLeaveUnchanged), docked);

    out.append(display_mode_label(display_mode));
    out.append(": ");
    switch (choice) {
    case kModeOff30:
        out.append("Off (30 FPS)");
        break;
    case kModeUnlimited:
        out.append("Unlimited");
        break;
    case kModeLeaveUnchanged:
        out.append("Cap ");
        out.append_int(cap);
        out.append(" FPS");
        break;
    case kModeCapped:
    default:
        out.append("Capped at ");
        out.append_int(cap);
        out.append(" FPS");
        break;
    }

    if (const char* rl = res_label(res)) {
        out.append(", ");
        out.append(rl);
    }
}

void apply_for_mode(dusk::respol::Mode display_mode, bool allow_toast) {
    const bool docked = (display_mode == dusk::respol::Mode::Docked);
    const int64_t choice = clamp_mode(read_int(
        docked ? g_state.docked_mode : g_state.handheld_mode, kModeCapped));
    const int64_t cap = clamp_fps(read_int(
        docked ? g_state.docked_cap : g_state.handheld_cap,
        docked ? kDefaultDockedCap : kDefaultHandheldCap));
    const int64_t res = clamp_res(read_int(
        docked ? g_state.docked_res : g_state.handheld_res, kResLeaveUnchanged), docked);

    // Apply FrameInterpMode override if requested:
    // FrameInterpMode: 0 = Off, 1 = Capped, 2 = Unlimited
    if (choice == kModeOff30) {
        dusk::config::load_arg_override("game.enableFrameInterpolation", "0");
    } else if (choice == kModeCapped) {
        dusk::config::load_arg_override("game.enableFrameInterpolation", "1");
    } else if (choice == kModeUnlimited) {
        dusk::config::load_arg_override("game.enableFrameInterpolation", "2");
    }

    // Apply video.maxFrameRate whenever Capped or Leave Unchanged is selected.
    if (choice == kModeCapped || choice == kModeLeaveUnchanged) {
        Buf fps_str{};
        fps_str.append_int(cap);
        dusk::config::load_arg_override("video.maxFrameRate", fps_str.view());
    }

    // Apply game.internalResolutionScale override if requested.
    // dusk::display::poll() runs each frame and applies the new resolved height automatically.
    if (const char* res_arg = res_scale_arg(res)) {
        dusk::config::load_arg_override("game.internalResolutionScale", res_arg);
    }

    g_state.has_applied = true;
    g_state.last_docked = docked;
    g_state.last_raw_mode = static_cast<int>(display_mode);

    Buf summary{};
    format_active_summary(summary, display_mode);

    Buf log_msg{};
    log_msg.append("[dock_profiles] ");
    log_msg.append(summary.c_str());
    svc_log->info(mod_ctx, log_msg.c_str());

    if (allow_toast && read_bool(g_state.show_toast, true)) {
        UiToastDesc toast = UI_TOAST_DESC_INIT;
        toast.title_rml = "Display Profile Switched";
        toast.body_rml = summary.c_str();
        toast.duration_ms = 2500u;
        svc_ui->push_toast(mod_ctx, &toast);
    }
}

void on_config_changed(ModContext*, ConfigVarHandle, const ConfigVarValue*, const ConfigVarValue*, void*) {
    if (!g_state.initialized) {
        return;
    }
    apply_for_mode(dusk::display::mode(), false);
}

bool is_handheld_cap_disabled(ModContext*, void*) {
    const int64_t m = clamp_mode(read_int(g_state.handheld_mode, kModeCapped));
    return m == kModeOff30 || m == kModeUnlimited;
}

bool is_docked_cap_disabled(ModContext*, void*) {
    const int64_t m = clamp_mode(read_int(g_state.docked_mode, kModeCapped));
    return m == kModeOff30 || m == kModeUnlimited;
}

void refresh_status_text() {
    if (g_state.status_elem == 0) {
        return;
    }
    Buf status{};
    status.append("Active - ");
    format_active_summary(status, dusk::display::mode());
    svc_ui->elem_set_text(mod_ctx, g_state.status_elem, status.c_str());
}

ModResult build_mods_panel(ModContext* ctx, UiElementHandle pane, void*, ModError*) {
    g_state.status_elem = 0;

    svc_ui->pane_add_section(ctx, pane, "Status");
    svc_ui->pane_add_text(ctx, pane, "Active - ...", &g_state.status_elem);
    refresh_status_text();

    svc_ui->pane_add_section(ctx, pane, "Handheld Mode");
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_DROPDOWN;
        desc.label = "Handheld Framerate Mode";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.handheld_mode;
        desc.options = kModeOptions;
        desc.option_count = kModeOptionCount;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_NUMBER;
        desc.label = "Handheld FPS Cap";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.handheld_cap;
        desc.min = kMinFps;
        desc.max = kMaxFps;
        desc.step = 1;
        desc.suffix = " FPS";
        desc.is_disabled = is_handheld_cap_disabled;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_DROPDOWN;
        desc.label = "Handheld Resolution";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.handheld_res;
        desc.options = kHandheldResOptions;
        desc.option_count = kHandheldResOptionCount;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }

    svc_ui->pane_add_section(ctx, pane, "Docked Mode");
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_DROPDOWN;
        desc.label = "Docked Framerate Mode";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.docked_mode;
        desc.options = kModeOptions;
        desc.option_count = kModeOptionCount;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_NUMBER;
        desc.label = "Docked FPS Cap";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.docked_cap;
        desc.min = kMinFps;
        desc.max = kMaxFps;
        desc.step = 1;
        desc.suffix = " FPS";
        desc.is_disabled = is_docked_cap_disabled;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_DROPDOWN;
        desc.label = "Docked Resolution";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.docked_res;
        desc.options = kDockedResOptions;
        desc.option_count = kDockedResOptionCount;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }

    svc_ui->pane_add_section(ctx, pane, "Notifications");
    {
        UiControlDesc desc = UI_CONTROL_DESC_INIT;
        desc.kind = UI_CONTROL_TOGGLE;
        desc.label = "Toast on Dock/Undock";
        desc.binding = UI_BINDING_CONFIG_VAR;
        desc.config_var = g_state.show_toast;
        svc_ui->pane_add_control(ctx, pane, &desc, nullptr);
    }

    return MOD_OK;
}

ModResult update_mods_panel(ModContext*, void*, ModError*) {
    refresh_status_text();
    return MOD_OK;
}

ModResult register_int_var(const char* name, int64_t def, ConfigVarHandle* out) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = CONFIG_VAR_INT;
    desc.default_int = def;
    ModResult r = svc_config->register_var(mod_ctx, &desc, out);
    if (r != MOD_OK) {
        return r;
    }
    return svc_config->subscribe(mod_ctx, *out, on_config_changed, nullptr, nullptr);
}

ModResult register_bool_var(const char* name, bool def, ConfigVarHandle* out) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = CONFIG_VAR_BOOL;
    desc.default_bool = def;
    return svc_config->register_var(mod_ctx, &desc, out);
}

}  // namespace

extern "C" {

MOD_EXPORT ModResult mod_initialize(ModError*) {
    g_state = State{};

    ModResult r = register_int_var("handheld_mode", kModeCapped, &g_state.handheld_mode);
    if (r != MOD_OK) {
        return r;
    }
    r = register_int_var("handheld_cap", kDefaultHandheldCap, &g_state.handheld_cap);
    if (r != MOD_OK) {
        return r;
    }
    r = register_int_var("handheld_resolution", kResLeaveUnchanged, &g_state.handheld_res);
    if (r != MOD_OK) {
        return r;
    }
    r = register_int_var("docked_mode", kModeCapped, &g_state.docked_mode);
    if (r != MOD_OK) {
        return r;
    }
    r = register_int_var("docked_cap", kDefaultDockedCap, &g_state.docked_cap);
    if (r != MOD_OK) {
        return r;
    }
    r = register_int_var("docked_resolution", kResLeaveUnchanged, &g_state.docked_res);
    if (r != MOD_OK) {
        return r;
    }
    r = register_bool_var("show_toast", true, &g_state.show_toast);
    if (r != MOD_OK) {
        return r;
    }

    UiModsPanelDesc panel = UI_MODS_PANEL_DESC_INIT;
    panel.build = build_mods_panel;
    panel.update = update_mods_panel;
    r = svc_ui->register_mods_panel(mod_ctx, &panel);
    if (r != MOD_OK) {
        return r;
    }

    g_state.initialized = true;
    apply_for_mode(dusk::display::mode(), false);
    return MOD_OK;
}

MOD_EXPORT ModResult mod_update(ModError*) {
    if (!g_state.initialized) {
        return MOD_OK;
    }
    const dusk::respol::Mode current = dusk::display::mode();
    const bool docked = (current == dusk::respol::Mode::Docked);
    if (!g_state.has_applied || docked != g_state.last_docked) {
        apply_for_mode(current, g_state.has_applied);
    }
    return MOD_OK;
}

MOD_EXPORT ModResult mod_shutdown(ModError*) {
    svc_log->info(mod_ctx, "[dock_profiles] shutting down");
    g_state = State{};
    return MOD_OK;
}

}  // extern "C"
