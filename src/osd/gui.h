// ██╗  ██╗███████╗██╗███████╗██╗  ██╗ ██████╗
// ██║ ██╔╝██╔════╝██║██╔════╝██║  ██║██╔═══██╗
// █████╔╝ █████╗  ██║███████╗███████║██║   ██║
// ██╔═██╗ ██╔══╝  ██║╚════██║██╔══██║██║   ██║
// ██║  ██╗███████╗██║███████║██║  ██║╚██████╔╝
// ╚═╝  ╚═╝╚══════╝╚═╝╚══════╝╚═╝  ╚═╝ ╚═════╝
//            継 承  ( k e i s h ō )
//
// A Sega Model 1, 2 & 3 arcade emulator.
// Copyright (c) 2025+ Daniel Martin (dmanlfc)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This header must not be removed. Keisho is licensed under the GNU General
// Public License, version 3 or later, with additional terms under section 7 of
// that licence. See LICENSE and NOTICE.
//
#pragma once

#include "core/config.h"
#include "core/types.h"
#include "osd/drive.h"
#include "osd/ui/kit.h"
#include "osd/audio.h"
#include "render/backend.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct SDL_Window;

namespace sm2::osd {

class Scraper;
class Updater;
struct FolderScan;

/// ImGui overlay drawn on top of the emulator's output.
///
/// Shown on F1 or when launched without a ROM: settings that persist to
/// keisho.ini and a game browser. Owns ImGui's context and SDL3 platform backend
/// only; render::Backend::draw_overlay() renders the draw data.
class Gui {
public:
    Gui() = default;
    ~Gui();

    Gui(const Gui&) = delete;
    Gui& operator=(const Gui&) = delete;

    /// Initialise ImGui and its SDL3 platform backend, with the overlay in
    /// `language` (see Config::language).
    ///
    /// Call once the window exists. The render backend initialises its own
    /// ImGui renderer backend separately, after this.
    [[nodiscard]] bool init(SDL_Window* window, const std::string& language);

    void shutdown();

    /// Begin a new ImGui frame. Call once per frame before draw(), after the
    /// render backend's own new-frame call for its ImGui renderer backend.
    void new_frame();

    /// Draw the always-on FPS counter, plus the settings overlay when visible.
    /// Always returns true, so the caller always opens a draw_overlay() scope.
    [[nodiscard]] bool draw(Config& config,
                            const std::vector<std::string>& gpu_names,
                            float measured_hz,
                            const char* renderer_label,
                            class Input* input);

    /// Finish this frame's ImGui build. Call once, after draw(), before the
    /// render backend submits ImGui's draw data.
    void end_frame();

    /// Toggle the overlay on/off.
    void toggle() { if (!m_roms_fixed) m_visible = !m_visible; }

    /// Escape pressed with the overlay open: closes it, unless a popup of its
    /// own (a list, the folder picker) takes the key first.
    void escape();

    /// Whether the overlay is currently shown. When visible, the emulator
    /// should still run but input is captured by ImGui.
    [[nodiscard]] bool visible() const { return m_visible; }

    /// Force the overlay visible (e.g. when launched with no ROM).
    void show() { if (!m_roms_fixed) m_visible = true; }

    /// In-game pause menu, toggled by L3+R3. Only while a game is running, never
    /// over the game list, so the list stays free of any menu. A small panel,
    /// separate from the full settings overlay (which it can open in turn).
    void open_ingame_menu()
    {
        if (!m_picker_enabled && !m_visible) {
            m_pause_open = !m_pause_open;
        }
    }
    [[nodiscard]] bool pause_menu_open() const { return m_pause_open; }
    /// Operator (cabinet) controls driven from the pause menu, fed to the machine
    /// each frame. Service is momentary (one service credit per menu selection, a
    /// short pulse); Test is a toggle (enter/leave the operator menu).
    [[nodiscard]] bool take_service_frame()
    {
        if (m_service_pulse > 0) {
            --m_service_pulse;
            return true;
        }
        return false;
    }
    [[nodiscard]] bool operator_test() const { return m_op_test; }

    /// Where the Save button writes. Set to the path the config was loaded from
    /// so a saved file goes back to the same place (including a --config path).
    void set_config_path(std::string path) { m_config_path = std::move(path); }
    /// Tells which board (1, 2 or 3, or 0 for none) a set name belongs to, so
    /// the folder browser can count the games in a folder and find them.
    void set_set_classifier(std::function<int(std::string_view)> board_of) { m_set_board = std::move(board_of); }
    /// ROMs are at a fixed, bundled location (the PS5 package): the settings
    /// hide the ROM folders and "Find my ROMs" is not offered.
    void set_roms_fixed(bool fixed) { m_roms_fixed = fixed; }

    /// What Save writes for the live settings (command-line values held back).
    void set_save_filter(std::function<Config(const Config&)> filter)
    {
        m_save_filter = std::move(filter);
    }

    /// The renderer names this build offers, for the Settings dropdown.
    void set_available_renderers(std::vector<std::string> names)
    {
        m_available_renderers = std::move(names);
    }

    /// Live cabinet-link state for the Network tab, fed each frame so the GUI
    /// need not depend on the hw:: types. All zero/false when unloaded or off.
    struct LinkStatus {
        bool active  = false;  ///< a LAN transport is attached (link enabled)
        bool enabled = false;  ///< the game has switched the board on
        bool alive   = false;  ///< the ring has settled and frames flow
        u32  node    = 0;      ///< this cabinet's negotiated link id
        u32  count   = 0;      ///< cabinets the ring settled on
    };
    void set_link_status(const LinkStatus& status) { m_link_status = status; }

    // -- per-game settings -------------------------------------------------

    /// A game family, the unit per-game volume and gamepad layouts are kept by.
    struct GameFamily {
        std::string key;    ///< parent set name, the per-game settings key
        std::string title;  ///< the parent's title, shown in lists
        bool        gun     = false;
        bool        missile = false;
        u32         inputs  = 0;  ///< rom::InputFlags of its sets
        /// Which pad controls the family reads: its analogue controls on the
        /// aim stick, pedals and right lever, and a gear shift.
        bool        aim     = false;
        bool        accel   = false;
        bool        brake   = false;
        bool        lever   = false;
        bool        gears   = false;
        /// What the cabinet puts under the player's hands, for its picture.
        enum class Steer { None, Wheel, Handlebar, Stick, Gun, Board, Rod };
        Steer steer    = Steer::None;
        bool  joystick = false;  ///< a digital joystick
        bool  bat      = false;  ///< a baseball bat swung on the accelerator's trigger
        bool  tilt     = false;  ///< a wheel or handlebar whose second axis is an elevation (Desert Tank's turret)
        u32   vr       = 0;      ///< the view buttons a driving cabinet declares
        bool  gate     = false;  ///< an H-gate shifter
        bool  shift    = false;  ///< shift up / down buttons or paddles
    };

    void set_game_families(std::vector<GameFamily> families)
    {
        m_families = std::move(families);
    }

    /// The aspect the frame is shown at, which is 4:3 when 16:9 is chosen but
    /// the renderer cannot widen the frame.
    void set_shown_aspect(AspectMode aspect) { m_shown_aspect = aspect; }

    /// The running game's family, empty when none is loaded.
    void set_current_family(std::string key) { m_current_family = std::move(key); }

    void set_current_game(std::string name) { m_current_game = std::move(name); }
    void set_current_system(std::string system) { m_current_system = std::move(system); }
    void set_model3_running(bool running) { m_model3_running = running; }
    void set_picker_can_return(bool can_return) { m_picker_can_return = can_return; }
    [[nodiscard]] bool take_return_to_picker_request();
    [[nodiscard]] bool take_rescan_request();
    [[nodiscard]] bool take_quit_request();
    [[nodiscard]] const GameFamily* current_family_info() const;
    /// Label for a cabinet slot on `family`, or nullptr if unused.
    [[nodiscard]] static const char* cabinet_slot_label(const GameFamily& family,
                                                        const char*       slot_name);
    [[nodiscard]] float ui_scale() const { return m_ui_scale > 0.0f ? m_ui_scale : 1.0f; }

    [[nodiscard]] render::PictureArea picture_area() const { return m_present_area; }

    // -- save states -------------------------------------------------------

    /// One save-state slot for the States tab, fed each frame so the GUI need
    /// not depend on the hw:: types (mirrors hw::SlotInfo).
    struct StateSlot {
        std::string label;       ///< "Quick", "Slot 1", ...
        std::string slot;        ///< the slot key: "quick", "1", ...
        bool        occupied = false;
        std::string timestamp;   ///< local time when occupied, else empty
    };

    /// Feed this game's slots (and whether a game is loaded at all) each frame.
    /// An empty list / not-loaded hides the tab's contents.
    void set_state_slots(bool game_loaded, std::vector<StateSlot> slots)
    {
        m_state_game_loaded = game_loaded;
        m_state_slots       = std::move(slots);
    }

    /// A save/load/delete the user asked for via the States tab since the last
    /// call, or nullopt. Polled by the main loop and serviced between frames.
    struct StateRequest {
        enum class Action { Save, Load, Delete };
        Action      action = Action::Save;
        std::string slot;
    };
    [[nodiscard]] std::optional<StateRequest> take_pending_state_request()
    {
        auto out = m_pending_state_request;
        m_pending_state_request.reset();
        return out;
    }

    // -- on-screen notifications -------------------------------------------

    /// Show a brief top-centred message for a couple of seconds while gameplay
    /// continues (e.g. "State saved"). Gated by config.show_notifications in
    /// draw(); calling this is harmless when they are off.
    /// `scale` enlarges the text, for a message that has to be read from the
    /// sofa and not just glanced at; it is reduced as needed to fit the width.
    void notify(std::string message, float seconds = 2.0f, float scale = 1.0f);

    /// A game that failed to start, shown in a dialog until dismissed.
    void show_load_error(std::string game, std::string message,
                         std::vector<std::string> missing);
    [[nodiscard]] bool load_error_open() const { return m_load_error.has_value(); }

    /// True while the System tab waits for a key to bind to a shortcut.
    [[nodiscard]] bool capturing_key() const { return m_capture_hotkey >= 0; }
    /// Binds `key` (an SDL_Keycode) to the shortcut being captured; Escape
    /// cancels.
    void capture_key(Config& config, u32 key);

    /// GPU capabilities for gating the enhancement options, fed each frame so
    /// the GUI need not include the render backend header. Defaults leave the
    /// opt-in enhancements unavailable until a backend reports otherwise.
    void set_enhancement_caps(bool anisotropy, float max_anisotropy, bool blended_translucency)
    {
        m_caps_anisotropy     = anisotropy;
        m_caps_max_anisotropy = max_anisotropy;
        m_caps_blended        = blended_translucency;
    }

    /// No GPU presents: the software renderer draws and an SDL_Renderer shows it
    /// (a PS5). The GPU-only options are shown disabled, with the reason.
    void set_software_only(bool software_only) { m_software_only = software_only; }

    /// How many custom textures the running game has loaded, for the settings.
    void set_custom_texture_count(usize count) { m_custom_texture_count = count; }

    /// True once after the user asked for custom textures to be read again.
    [[nodiscard]] bool take_texture_reload_request()
    {
        const bool out = m_texture_reload_requested;
        m_texture_reload_requested = false;
        return out;
    }

    /// Pixel extent of the backend's overlay framebuffer; new_frame() scales
    /// ImGui to it so the overlay fills the presented image (see new_frame()).
    /// Zero leaves ImGui's own value alone.
    void set_framebuffer_size(u32 width, u32 height)
    {
        m_framebuffer_width  = width;
        m_framebuffer_height = height;
    }

    // -- game picker -------------------------------------------------------

    struct PickerEntry {
        std::string name;   ///< MAME short name: launch key + cache key.
        std::string title;
        std::string system; ///< "Model 1", "Model 2", "Model 3", "NAOMI", "NAOMI 2" or "Atomiswave": the list groups by it
        std::string year;
        std::string manufacturer;
        std::string description;

        /// One uploaded image: its texture and pixel size (size kept so the
        /// tile can letterbox rather than stretch).
        struct Art1 {
            render::Backend::TextureHandle handle = 0;
            float                          w      = 0.0f;
            float                          h      = 0.0f;
        };
        /// Local cover images matching the ROM archive stem in the system's artwork folder.
        std::vector<std::string> local_art_paths;

        /// Artwork in display order; the highlighted game cycles through it.
        std::vector<Art1> art;
        enum class Art { Unknown, Loaded, None } art_state = Art::Unknown;
        bool metadata_loaded = false;
    };

    /// The backend that uploads textures the settings tabs draw.
    void set_texture_backend(render::Backend* backend) { m_backend = backend; }

    /// Turn the picker on with the launchable games (sorted for display), the
    /// backend (main-thread texture create/destroy) and the scraper (polled
    /// each frame). A null scraper or empty list still lists/launches by title.
    void enable_picker(std::vector<PickerEntry> entries, render::Backend* backend,
                       Scraper* scraper);

    [[nodiscard]] bool picker_active() const { return m_picker_enabled; }

    /// The updater the System page shows and drives; null (the default) or one
    /// that is not supported() leaves the page without an Updates group.
    void set_updater(Updater* updater) { m_updater = updater; }
    /// The library sync the System page shows and drives; null (the default)
    /// hides it.
    void set_drive_sync(DriveSync* sync) { m_drive_sync = sync; }

    /// Turn the picker off (a game launched); entries are kept for re-showing.
    void hide_picker();

    /// The game chosen since the last call, or nullopt. Polled by the main loop.
    [[nodiscard]] std::optional<std::string> take_pending_launch();

    /// Escape pressed over the game list: clears a search in progress and
    /// says so, else false and the key means what it did before.
    bool picker_escape();

    /// Free every picker texture. Main thread, before the backend is destroyed.
    void release_picker_textures();

private:
    void apply_scale();
    void apply_language();
    void draw_picker(Config& config);
    /// The game list as a cover wheel (gui_wheel.cpp), Config::picker_layout "wheel".
    void draw_picker_wheel(Config& config);
    /// The system wheel before the games: Model 1, 2 and 3 with their story.
    void draw_system_wheel(Config& config);
    /// A system's backdrop (its picture, or a generated one) over the whole
    /// window at `alpha`, darkened by `dim`.
    void draw_system_backdrop(ImDrawList* list, int system, float alpha, float dim);
    /// Loads the systems' pictures once (systems/model1.jpg ...).
    void ensure_system_art();
    /// Loads the boot splash lockup once (branding/boot_logo.png).
    void ensure_boot_logo();
    /// The launch sequence before the list (gui_boot.cpp), once per start.
    void draw_launch_sequence(Config& config);
    /// The loading screen while a chosen game loads (gui_boot.cpp).
    void draw_launch_loading(const std::string& title);
    /// The small in-game pause menu (L3+R3): resume, states, operator, exit.
    void draw_pause_menu(Config& config);
    /// Upload an entry's artwork on first need, as the grid does.
    void ensure_picker_art(PickerEntry& entry);
    void poll_scraper_and_load_metadata();
    void apply_theme(const Config& config);
    void autosave(Config& config);
    void draw_menu(Config& config, const std::vector<std::string>& gpu_names, class Input* input,
                   float measured_hz);
    void page_display(ui::Kit& kit, Config& config, const std::vector<std::string>& gpu_names);
    void page_audio(ui::Kit& kit, Config& config);
    void page_input(ui::Kit& kit, Config& config, class Input* input);
    void page_hotkeys(ui::Kit& kit, Config& config);
    void page_link(ui::Kit& kit, Config& config);
    void page_paths(ui::Kit& kit, Config& config);
    void page_states(ui::Kit& kit, const Config& config);
    void page_system(ui::Kit& kit, Config& config);
    void drive_group(ui::Kit& kit, Config& config);
    void page_about(ui::Kit& kit);
    void page_gamepad(ui::Kit& kit, Config& config, class Input* input);
    void page_wheel(ui::Kit& kit, Config& config, class Input* input);
    void page_lightgun(ui::Kit& kit, Config& config, class Input* input);
    /// A wheel, pad or gun control is waiting for a press.
    [[nodiscard]] bool capturing_input() const;
    void               cancel_captures();
    void draw_dir_picker_popup(Config& config);
    void draw_fps_overlay(float measured_hz, const char* renderer_label);
    void draw_notification();
    void draw_crosshairs(const Config& config, const class Input* input);
    void draw_calibration_markers(const class Input* input);
    void draw_sinden_border(const Config& config);

    /// The systems of the wheel and the list: Model 1, 2, 3, NAOMI, NAOMI 2,
    /// Atomiswave.
    static constexpr int kSystemCount = 6;

    enum class DirPickerTarget {
        None,
        Model1RomDir,
        Model2RomDir,
        Model3RomDir,
        NaomiRomDir,
        Naomi2RomDir,
        AtomiswaveRomDir,
        Model1ArtworkDir,
        Model2ArtworkDir,
        Model3ArtworkDir,
        Model1BezelDir,
        Model2BezelDir,
        Model3BezelDir,
        NvramDir,
        ScreenshotDir,
        BezelDir,
        CrosshairDir,
    };

    static const char* dir_picker_target_name(DirPickerTarget target);
    void open_dir_picker(DirPickerTarget target, const std::string& initial);
    // The folder browser for a pad (gui_folders.cpp): drives as places, the
    // folders of the current one, its ROM count, "Find my ROMs".
    struct FolderPlace {
        std::string   label;
        std::string   path;
        ui::Kit::Icon icon = ui::Kit::Icon::Folder;
    };
    [[nodiscard]] std::vector<FolderPlace> folder_places() const;
    void open_folder_browser(DirPickerTarget target, const std::string& initial, bool search = false);
    void folder_browser_list();
    void start_rom_search();
    void draw_folder_browser(Config& config);
    /// The settings at Paths with "Find my ROMs" running (from the system wheel).
    void open_rom_search();

    /// Re-lists the subdirectories of m_dir_picker_path.
    void refresh_dir_picker_entries();

    SDL_Window* m_window      = nullptr;
    std::function<Config(const Config&)> m_save_filter;
    std::string m_config_path;  ///< where Save writes; empty -> default path.
    std::vector<std::string> m_available_renderers;  ///< for the Settings dropdown
    std::string              m_active_renderer;      ///< active running backend label ("OpenGL"/"Vulkan"/"Software")
    bool        m_visible     = false;
    bool        m_initialised = false;
    float       m_ui_scale    = 0.0f;  ///< applied overlay scale; 0 forces first-frame apply.
    ImGuiStyle  m_base_style;          ///< the style at scale 1, in the theme's colours
    const ui::Palette* m_palette = nullptr;  ///< the theme in use; set by apply_theme() before any drawing
    int         m_page        = 0;     ///< the settings page shown
    int         m_input_page  = 0;     ///< Input page: gamepad, wheel or light gun
    bool        m_popup_open  = false; ///< a popup of the menu was open this frame
    ui::NavState m_nav;                ///< where Up/Down focus is among the rows
    // Settings are saved a moment after they change (autosave()).
    std::optional<Config> m_saved_snapshot;
    float       m_dirty_seconds = 0.0f;
    float       m_saved_flash   = 0.0f;  ///< seconds left of the "Saved" note
    bool        m_was_visible   = false;
    bool        m_flush_save    = false;
    std::string m_language;            ///< Config::language as last applied
    bool        m_language_pending = false;  ///< m_language changed; rebuild before the next frame
    u32         m_framebuffer_width  = 0;  ///< overlay target extent; 0 = use ImGui's own.
    u32         m_framebuffer_height = 0;

    /// Whether the OS cursor is hidden for light-gun mode. Tracked so Hide/Show
    /// is only called on a change; polling SDL_CursorVisible() flickers.
    bool        m_cursor_hidden = false;
    bool        m_mouse_grabbed = false;

    /// The present-stage placement this frame, cached from draw()'s config so
    /// the crosshair and Sinden-border helpers frame the rectangle the backend
    /// draws the image into.
    AspectMode    m_present_aspect = AspectMode::FourThree;
    AspectMode    m_shown_aspect   = AspectMode::FourThree;
    ScalingMethod m_present_method = ScalingMethod::SharpBilinear;
    render::PictureArea m_present_area;

    /// GPU capabilities for gating the enhancement options (set each frame).
    bool  m_caps_anisotropy     = false;
    bool  m_software_only       = false;
    float m_caps_max_anisotropy = 1.0F;
    bool  m_caps_blended        = false;

    usize m_custom_texture_count     = 0;
    bool  m_texture_reload_requested = false;

    // -- wheel calibration capture state -----------------------------------
    // Which control (if any) is currently waiting for the user to operate it,
    // and the axis baseline captured when an axis calibration began.
    enum class Capture { None, Button, Axis };
    Capture m_capture       = Capture::None;
    u32     m_capture_role  = 0;   ///< Config::WheelRole being bound, when Button.
    int     m_capture_axis  = 0;   ///< which analogue control, when Axis (0=steer,1=accel,2=brake).
    std::array<s16, 16> m_axis_baseline{};

    // Gun-button bind capture: which (player, role) awaits a press, or -1.
    int m_gun_capture_player = -1;
    u32 m_gun_capture_role   = 0;

    // Button capture: the (player, role) awaiting a press, or -1, and the
    // player being edited.
    int m_pad_capture_player = -1;
    u32 m_pad_capture_role   = 0;
    int m_pad_edit_player    = 0;
    int  m_capture_hotkey     = -1;     ///< Config::Hotkey waiting for a key, or -1
    int  m_device_channels = -1;  ///< the default output device's channels, asked on the Audio page; -1 not yet
    int  m_pad_view     = 0;      ///< the Gamepad page's picture: 0 pad (the default), 1 cabinet, 2 shortcuts
    bool m_pad_show_all = false;  ///< the slots a cabinet has no control for, too
    // Map all, and a single capture: the slots to ask for, which one now,
    // how long it has waited.
    std::vector<u32> m_map_queue;
    usize            m_map_at      = 0;
    float            m_map_seconds = 0.0f;
    bool             m_map_all     = false;
    int              m_map_slot    = -1;  ///< the slot being captured, or -1

    // Axis capture: the (player, role) awaiting a move, or -1, and the rest
    // position when it began.
    int                 m_pad_axis_capture_player = -1;
    u32                 m_pad_axis_capture_role   = 0;
    std::array<s16, 16> m_pad_axis_baseline{};

    // -- cabinet link status -----------------------------------------------
    LinkStatus m_link_status;

    // -- per-game settings -------------------------------------------------
    std::vector<GameFamily> m_families;
    std::string             m_current_family;
    char                    m_volume_filter[64] = {};

    /// The family whose layout the Gamepad tab edits, empty for the default. Follows
    /// the running game when that changes.
    std::string m_pad_family;
    std::string m_pad_family_followed;
    char        m_pad_family_filter[64] = {};

    // -- save-state slots (States tab) -------------------------------------
    bool                        m_state_game_loaded = false;
    std::vector<StateSlot>      m_state_slots;
    std::optional<StateRequest> m_pending_state_request;

    // -- on-screen notification (transient top-centred toast) -------------
    std::string m_notify_text;
    float       m_notify_seconds_left = 0.0f;  ///< counts down by DeltaTime
    float       m_notify_scale        = 1.0f;

    struct LoadErrorDialog {
        std::string              game;
        std::string              message;
        std::vector<std::string> missing;
        bool                     opened = false;
    };
    std::optional<LoadErrorDialog> m_load_error;
    void draw_load_error();
#if defined(__ANDROID__)
    void touch_drag_scroll(bool horizontal = false);
    void draw_mobile_topbar(const ui::Palette& p, ui::Kit& kit, const Config& config,
                            ImVec2 at, float width, bool in_picker, float* out_height);
    void draw_mobile_bottombar(const ui::Palette& p, ui::Kit& kit, Config& config,
                               ImVec2 at, float width, bool in_picker, float* out_top);
    void draw_saves_modal(const ui::Palette& p, Config& config);
    void draw_rom_folders_modal(const ui::Palette& p, Config& config);
#endif

    // -- directory picker state (Paths tab "Browse..." buttons) -------------
    // Self-drawn (std::filesystem only), avoiding a native-dialog dependency.
    struct DirEntry {
        std::string name;
        bool        is_dir = true;
    };
    DirPickerTarget           m_dir_picker_target     = DirPickerTarget::None;
    std::vector<FolderPlace>     m_fb_places;
    std::vector<std::string>     m_fb_dirs;
    std::array<int, 4>           m_fb_counts{};   ///< sets in the folder: unknown, Model 1, 2, 3
    bool                         m_fb_unreadable = false;
    int                          m_fb_column     = 1;  ///< 0: the places, 1: the folders
    int                          m_fb_place      = 0;
    int                          m_fb_row        = 0;
    int                          m_fb_first      = 0;  ///< the first row shown
    std::shared_ptr<FolderScan>  m_fb_scan;
    bool                         m_fb_results    = false;
    int                          m_folder_closed_frame = -1;
    std::function<int(std::string_view)> m_set_board;  ///< a set's board, 1 to 3, or 0
    bool                         m_roms_fixed    = false;  ///< ROMs bundled, folders hidden
    std::string               m_dir_picker_path;       ///< editable path field
    std::vector<DirEntry>     m_dir_picker_entries;    ///< immediate subdirectories & .zip/.7z files
    bool                      m_dir_picker_unreadable  = false;
    bool                      m_rescan_requested       = false;
    bool                      m_quit_requested         = false;
#if defined(__ANDROID__)
    bool                      m_saves_modal_open       = false;
    bool                      m_rom_folders_modal_open = false;
    bool                      m_picker_find_open       = false;
    unsigned int              m_touch_scroll_window    = 0;
    bool                      m_touch_scrolling        = false;
    float                     m_touch_scroll_vel       = 0.0f;
#endif

    /// BeginTabItem() overrides the ID stack, so OpenPopup() must be issued
    /// from draw_dir_picker_popup() (after EndTabBar()) instead of here.
    bool                      m_dir_picker_request_open = false;

    // -- gamepad diagram ---------------------------------------------------
    /// The pad picture, decoded and uploaded on first use.
    struct PadArt {
        render::Backend::TextureHandle handle = 0;
        float                          w      = 0.0f;
        float                          h      = 0.0f;
        bool                           tried  = false;
    };
    PadArt           m_pad_art;
    render::Backend* m_backend = nullptr;
    [[nodiscard]] const PadArt* pad_art();
    void                        release_pad_art();

    // -- bezel -------------------------------------------------------------
    struct Bezel {
        std::string                    path;
        render::Backend::TextureHandle handle = 0;
        float                          w      = 0.0f;
        float                          h      = 0.0f;
        float                          window_x = 0.0f;
        float                          window_y = 0.0f;
        float                          window_w = 0.0f;
        float                          window_h = 0.0f;
    };
    Bezel       m_bezel;
    std::string m_bezel_lookup;
    std::string m_current_game;
    std::string m_current_system;
    bool        m_model3_running = false;
    void draw_bezel(const Config& config);
    void load_bezel(const std::string& path);
    void release_bezel();

    struct CrosshairImage {
        std::string                    path;
        render::Backend::TextureHandle handle = 0;
        float                          w      = 0.0f;
        float                          h      = 0.0f;
    };
    std::array<CrosshairImage, 2> m_crosshair_images;
    std::string                   m_crosshair_lookup;
    void update_crosshair_images(const Config& config);
    void release_crosshair_images();

    // -- game picker state -------------------------------------------------
    bool                       m_picker_enabled = false;
    std::vector<PickerEntry>   m_picker_entries;
    render::Backend*           m_picker_backend = nullptr;
    Scraper*                   m_picker_scraper = nullptr;
    Updater*                   m_updater = nullptr;
    DriveSync*                 m_drive_sync = nullptr;
    std::vector<DriveSync::Game> m_drive_games;       ///< The sync's games, as last listed.
    u64                        m_drive_generation = ~u64{0};
    std::vector<char>          m_drive_pick;          ///< Parallel to m_drive_games: chosen for download.
    bool                       m_drive_choose = false;
    /// The channel build the "update available" notice was last shown for, so
    /// it is said once per build and not at every frame.
    std::string                m_update_announced;
    int                        m_picker_selected = 0;
    std::optional<std::string> m_pending_launch;
    std::string                m_picker_last_launched;  ///< reselect on return
    float                      m_picker_scroll = 0.0f;   ///< seconds since the pick (scroll clock)
    bool                       m_picker_scroll_to_sel = false;
    float                      m_picker_art_timer = 0.0f;
    int                        m_picker_art_index = 0;
    char                       m_picker_search[64] = {};     ///< the search typed
    int                        m_picker_system     = 0;      ///< 0 all, else 1..kSystemCount
    bool                       m_picker_focus_search = false; ///< a letter was typed: the field takes it
    bool                       m_picker_searching    = false; ///< the search field is being typed in
    bool                       m_picker_drop_search  = false; ///< Escape: leave the field
    bool                       m_picker_can_return   = false;

    // The cover wheel (gui_wheel.cpp): position and velocity in covers, the
    // cover it springs to, and the details panel.
    bool  m_wheel_ready         = false;
    int   m_wheel_count         = 0;
    int   m_wheel_entry         = -1;  ///< m_picker_selected as the wheel last saw it
    float m_wheel_pos           = 0.0f;
    float m_wheel_vel           = 0.0f;
    float m_wheel_target        = 0.0f;
    bool  m_wheel_scrubbing     = false;
    bool  m_wheel_stick_armed   = false;  ///< the stick was seen at rest

    // The launch sequence (gui_boot.cpp): shown the first time the list is.
    bool  m_boot_done       = false;
    bool  m_boot_leaving    = false;
    float m_boot_time       = 0.0f;
    float m_boot_leave_time = 0.0f;
    bool  m_wheel_details       = false;
    float m_wheel_open_anim     = 0.0f;
    bool  m_wheel_quit_open     = false;  ///< "Quit Keisho?" is up over the wheel
    float m_wheel_quit_anim     = 0.0f;
    int   m_wheel_frame         = -1;     ///< the ImGui frame the wheel last drew in
    int   m_wheel_stage         = 0;      ///< 0: the systems, 1: the games of one
    float m_sys_pos             = 1.0f;   ///< the system wheel, Model 2 in front at first
    float m_sys_vel             = 0.0f;
    float m_sys_target          = 1.0f;
    bool  m_sys_stick_held      = false;
    struct SystemArt {
        u64   handle = 0;
        float w = 0.0f, h = 0.0f;
    };
    std::array<SystemArt, kSystemCount> m_system_art{};
    std::array<SystemArt, kSystemCount> m_system_logo{};  ///< systems/model1_logo.png ...: the badge on the card
    bool                     m_system_art_tried = false;
    SystemArt                m_boot_logo{};          ///< branding/boot_logo.png: the splash lockup
    bool                     m_boot_logo_tried = false;
    bool                     m_pause_open  = false;  ///< the in-game pause menu is up
    int                      m_pause_sel   = 0;      ///< highlighted pause-menu row
    int                      m_service_pulse = 0;    ///< frames the Service input stays asserted (momentary)
    bool                     m_op_test     = false;  ///< operator Test held (toggle, pause menu)
    float m_wheel_caption       = 0.0f;  ///< the caption's opacity
    int   m_wheel_caption_entry = -1;    ///< the entry the caption names
    bool                       m_pending_return_to_picker = false;
};

}  // namespace sm2::osd
