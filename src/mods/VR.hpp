#pragma once
#include "utility/ReleaseBuild.hpp" // [RELEASE SWITCH fix141] REVR_RELEASE, REVR_LOG

#include <chrono>
#include <bitset>
#include <memory>
#include <mutex>
#include <atomic>   // [UI_TRENNUNG 28.09.2026]
#include <string>
#include <unordered_map>
#include <shared_mutex>

#include <openvr.h>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi.h>
#include <wrl.h>

#include "utility/Patch.hpp"
#include "sdk/Math.hpp"
#include "sdk/helpers/NativeObject.hpp"
#include "sdk/Renderer.hpp"
#include "sdk/intrusive_ptr.hpp"
#include "vr/D3D11Component.hpp"
#include "vr/D3D12Component.hpp"
#include "vr/OverlayComponent.hpp"
#include "vr/runtimes/OpenXR.hpp"
#include "vr/runtimes/OpenVR.hpp"
#include "vr/CameraDuplicator.hpp"
#include "vr/QuadView.hpp"   // [QUADVIEW] shared state of the quad-view foveated rendering

#include "HookManager.hpp"

#include "Mod.hpp"

class REManagedObject;

class VR : public Mod {
public:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    // [UI_TRENNUNG 28.09.2026 -- Ansage des Users] Das VR-UI wird im Multipass
    // pro Auge zwischen "vor Overlay" und "vor PrepareOutput" ins PostMainTarget
    // gezeichnet (Schwarz-Test Stellen 3/4 belegt). Zwei Kopien pro Auge:
    // hudless = vor Overlay (ohne UI), final = vor PrepareOutput (mit UI).
    // Der Unterschied ist das UI -> D3D12Component nimmt es aus Nachbearbeitung
    // und Upscaler heraus. Engine-Texturen stehen fuer D3D12 in COMMON.
    struct UiCapture {
        sdk::intrusive_ptr<sdk::renderer::Texture> hudless{};
        sdk::intrusive_ptr<sdk::renderer::Texture> final_tex{};
        uint32_t width{0};
        uint32_t height{0};
        std::atomic<bool> hudless_ok{false};
        std::atomic<bool> final_ok{false};
        // [PAARE 28.09.2026] Nur Kopien AUS DEMSELBEN Frame passen zusammen --
        // gemischte Frames = Ghosting in bewegten Bereichen (Vegetation).
        std::atomic<uint64_t> hudless_frame{0};
        std::atomic<uint64_t> final_frame{0};
        std::atomic<uint64_t> used_frame{0};
        std::atomic<void*> scene_layer{nullptr};   // [UI_FARBE] passende Upscaler-Farbkopie finden
        // [UI CURVE 27.10.2026] the engine textures the copies were last taken from (dump report)
        std::atomic<void*> hudless_src{nullptr};
        std::atomic<void*> final_src{nullptr};
        // [UI COPIES 30.10.2026] the engine texture the two copies were cloned from and the generation they were cloned
        // in (m_ui_capture_generation): a device reset, another engine texture or refresh_ui_capture() makes them again.
        // The lock covers the copies themselves (the render threads make and fill them, the copier reads them).
        void* made_from{nullptr};
        uint32_t generation{0};
        uint64_t source_change_frame{0};
        std::mutex mtx{};
    };
    // [UI_REIHENFOLGE 28.09.2026] Sonde: Reihenfolge der Kopien im Frame, z. B. "H0H1F0F1"
    std::mutex m_ui_order_mtx{};
    std::string m_ui_order{};
    std::string m_ui_order_last{};
    // Sonde, PRO AUGE: Paar passte / Frames verschieden / Paar schon benutzt,
    // dazu wie oft jede Kopie geschrieben wurde (hudless/final).
    std::array<std::atomic<uint32_t>, 2> m_ui_pair_ok{};
    std::array<std::atomic<uint32_t>, 2> m_ui_pair_bad{};
    std::array<std::atomic<uint32_t>, 2> m_ui_pair_old{};
    std::array<std::atomic<uint32_t>, 2> m_ui_cap_hud{};
    std::array<std::atomic<uint32_t>, 2> m_ui_cap_fin{};
    // [0] / [1] the eyes; [2] [MONO UI] the shared wide view (multipass quad view with the shared periphery)
    static constexpr int UI_CAPTURE_CENTRE = 2;
    // [FOUR VIEWS fix185 25.12.2026] four views: [2] the left eye's wide view, [3] the right eye's
    static constexpr int UI_CAPTURE_WIDE_RIGHT = 3;
    std::array<UiCapture, 4> m_ui_capture{};
    // [MONO UI] the GUI copies of `index` (0 / 1 eyes, 2 shared wide view) from the same engine frame, or false
    bool ui_capture_pair(int index, ID3D12Resource*& hudless, ID3D12Resource*& final_tex, void*& scene_layer);
    float get_ui_distance() const;
    // [UI CURVE 27.10.2026] for the frame dump: the order of the interface copies in a frame and the engine textures they
    // were taken from, per view
    std::string ui_capture_report(); // the 2D UI distance option (m)
    // [UI COPIES 30.10.2026] every interface copy is cloned again at its next capture (the old ones live on a few frames:
    // work recorded before may still read them); the reason goes to the log
    void refresh_ui_capture(const char* reason);
    uint32_t ui_capture_refreshes() const { return m_ui_capture_refreshes.load(); }
    std::atomic<uint32_t> m_ui_capture_generation{1};
    std::atomic<uint32_t> m_ui_capture_refreshes{0};
    std::mutex m_ui_capture_old_mtx{};
    std::vector<std::pair<sdk::intrusive_ptr<sdk::renderer::Texture>, uint64_t>> m_ui_capture_old{};
    // [UI_MASKE_ROT 28.09.2026] Sichttest: erkannte UI-Pixel rot einfaerben
    // (Lua-Global __re4_uitest_clear == 6, auf dem Hauptthread uebernommen).
    std::atomic<bool> m_ui_debug_mask{false};
    void ui_capture(void* render_context, sdk::renderer::RenderLayer* scene_layer, bool final_pass);
    ID3D12Resource* ui_capture_resource(int eye, bool final_pass);
    

public:
    enum RenderingTechnique {
        ALTERNATING, // AFR
        SEQUENTIAL_FRAME, // Two frames, synchronized
        MULTIPASS // Native stereo rendering, single frame
        // ([AFW fix91 19.11.2026] 3 was ALTERNATE_FRAME_WARPING, AFW with its external plugin: gone)
    };

public:
    static std::shared_ptr<VR>& get();

public:
    std::string_view get_name() const override { return "VR"; }

    // Called when the mod is initialized
    std::optional<std::string> on_initialize_d3d_thread() override;

    void on_lua_state_created(sol::state& lua) override;

    void on_pre_imgui_frame() override;
    // Laeuft innerhalb des ImGui-Frames -- dort zeichnet OverlayComponent den Zeigerpunkt.
    void on_frame() override;
    void on_present() override;
    void on_post_present() override;
    void on_update_transform(RETransform* transform) override;
    void on_update_camera_controller(RopewayPlayerCameraController* controller) override;
    bool on_pre_gui_draw_element(REComponent* gui_element, void* primitive_context) override;
    void on_gui_draw_element(REComponent* gui_element, void* primitive_context) override;
    void on_pre_update_before_lock_scene(void* ctx) override;
    void on_pre_lightshaft_draw(void* shaft, void* render_context) override;
    void on_lightshaft_draw(void* shaft, void* render_context) override;

    void on_pre_application_entry(void* entry, const char* name, size_t hash) override;
    void on_application_entry(void* entry, const char* name, size_t hash) override;

    void on_draw_ui() override;
#if defined(RE4)
    // [CUT2D_AFW] Talemann's RE4VRUi asks for AFW while the canvas of a 2D cutscene is shown (in multipass the heads were
    // missing there, REFramework #1536). AFW is gone (fix91): the canvas is shown in Single Frame Multipass, so this does
    // nothing. Kept so that RE4VRUi.cpp stays as Talemann wrote it.
    void set_cutscene_afw(bool) {}

    // [CRAFT fix159 25.11.2026] how much farther from the eyes the attache case's "Crea" page shows its item (metres), the
    // option at the end of MOD OPTIONS (draw_craft_push_option, called by REFramework.cpp). It lived in RE4VRUi (fix128 /
    // fix129); moved here so that Talemann's files stay as he wrote them.
    float craft_push_m() const { return m_craft_push_cm->value() / 100.0f; }
    void draw_craft_push_option();
#endif
    // Bare "Recenter View" button, drawn at the very top of the REFramework window
    // (REFramework.cpp) because the whole VR tree is hidden by the mod filter in Mods.cpp.
    bool draw_recenter_button();   // true = Knopf wurde gezeichnet
    // [RESET VIEW 11.11.2026] "Mod Options" (games without the RE4 menu): the view recentred and the standing origin
    // set to where the headset is now, in one button
    void draw_reset_view_button();
    // Bare "Resolution Scale" slider, same reason as draw_recenter_button. OpenXR only.
    // Returns true when the config should be saved.
    bool draw_resolution_scale_slider();
    // [SYNC_MODE_CFG] Sync Mode als Dropdown in der Upscaler-Kategorie, speichert selbst.
    void draw_sync_mode_combo();
    // [USER_MONO 01.10.2026] "Enable Mono Rendering" oben in "Rendering". Der Wert geht
    // NICHT direkt an set_mono_rendering, sondern in den Mono-Broker (RE4VRUi::mono_apply)
    // -- so schaltet ein Raetsel beim Verlassen Mono nicht ab, solange der Toggle an ist.
    void draw_user_mono_toggle();
#if defined(RE4) || REVR_RELEASE
    bool is_user_mono() const { return false; } // [RELEASE fix132 23.11.2026] RE4: fixed off, no switch in the menu; [fix139] the release too
#else
    bool is_user_mono() const { return m_user_mono->value(); }
#endif
    // Arms the one-shot auto recenter; called at the end of both initialize_openvr/openxr.
    void arm_auto_recenter();
    // Neigung des Zeigestrahls in Grad (negativ = nach unten).
    float get_overlay_pointer_pitch() const {
        return m_overlay_pointer_pitch->value();
    }

    // [LUA 2026-08-15] Setter, damit der Wert aus einem Lua-Script kommen kann statt aus der
    // ImGui-UI -- im Headset ist ImGui nicht lesbar, eingestellt wird am Desktop bzw. per JSON.
    // Geklemmt auf denselben Bereich wie der Slider (-60 .. +60 Grad).
    void set_overlay_pointer_pitch(float deg) {
        if (deg < -60.0f) { deg = -60.0f; }
        if (deg >  60.0f) { deg =  60.0f; }
        m_overlay_pointer_pitch->value() = deg;
    }

    void on_device_reset() override;

    void on_config_load(const utility::Config& cfg) override;
    void on_config_save(utility::Config& cfg) override;

    // Application entries
    void on_pre_update_hid(void* entry);
    void on_update_hid(void* entry);
    void on_pre_begin_rendering(void* entry);
    void on_begin_rendering(void* entry);
    void on_pre_end_rendering(void* entry);
    void on_end_rendering(void* entry);
    void on_pre_wait_rendering(void* entry);
    void on_wait_rendering(void* entry);

    template<typename T = VRRuntime>
    T* get_runtime() const {
        return (T*)m_runtime.get();
    }

    auto get_hmd() const {
        return m_openvr->hmd;
    }

    auto& get_openvr_poses() const {
        return m_openvr->render_poses;
    }

    auto get_hmd_width() const {
        return get_runtime()->get_width();
    }

    auto get_hmd_height() const {
        return get_runtime()->get_height();
    }

    auto get_last_controller_update() const {
        return m_last_controller_update;
    }

    int32_t get_frame_count() const;
    int32_t get_game_frame_count() const;
    int32_t get_render_frame_count() const {
        return m_render_frame_count;
    }

    // [JITTER LATCH 10.11.2026] the frame number the scene layer updates run under (the one the per-frame latches are
    // keyed by; the upscaler looks them up with get_render_frame_count of the frame it composites)
    int32_t get_update_frame_count() const {
        return m_frame_count;
    }

    bool is_using_afr() const {
        return m_rendering_technique->value() == RenderingTechnique::ALTERNATING;
    }

    bool is_using_multipass() const {
        return m_rendering_technique->value() == RenderingTechnique::MULTIPASS;
    }

    // the eye-to-head transforms and projections as the runtime gives them (foveated rendering log)
    std::string describe_eyes() const;

#if !REVR_RELEASE // [RELEASE SWITCH fix141] debug build only
    // [LAYER TRACE 27.10.2026] the frame dump report lists the scene layers of the dumped frames (see layer_trace in VR.cpp)
    std::string layer_trace_frame_header(int render_frame);
    std::string layer_trace_layer_line(sdk::renderer::layer::Scene* layer);
#endif

    // [STEREO FOVEA 27.10.2026] quad view (multipass only): both eyes rendered every frame, each with its own fovea view,
    // the periphery from one shared wide view (or one per eye for comparison)
    bool is_stereo_fovea() const {
        return is_using_multipass() && quadview::State::get().requested();
    }

    bool is_quadview_requested() const {
        return is_stereo_fovea();
    }

    // [MONO PERIPHERY 27.10.2026] quad view in multipass with ONE wide view for both eyes (rendered from between the
    // eyes, reprojected to each eye) instead of one per eye: three scene layers instead of four
    bool is_mono_periphery() const {
        return is_stereo_fovea() && quadview::State::get().mono_periphery();
    }

    // [MONO PERIPHERY] pass / eye number of the shared wide view (0 = left, 1 = right)
    static constexpr int32_t CENTER_EYE = 2;

    // [FOUR VIEWS fix185 25.12.2026] The tri-view's other mode (option "Four views"): a wide view per eye, four scene layers.
    // Each eye's wide view is drawn from that eye's own place, so nothing has to be reprojected and nothing is missing
    // beside a near thing. Both have the frustum of the shared wide view (the one holding both eyes' frusta), and an eye
    // shows its part of it: the engine works some lights out once per frame, with the first view it draws (tests of
    // 18.11.2026, [LIGHTS fix85]), and the game lays its item names and markers out with the main camera's frustum. With
    // each eye's own, lopsided frustum the one eye had what belonged to the other's.
    bool is_four_views() const {
        return is_stereo_fovea() && !quadview::State::get().mono_periphery();
    }

    // the views run (three or four of them): the wide views have the frustum of both eyes, game logic gets the head's view
    bool is_wide_union() const {
        return is_stereo_fovea() && quadview::State::get().engaged();
    }

    // number of camera clones the current technique needs (CameraDuplicator)
    uint32_t wanted_camera_clones() const {
#if !defined(RE4)
        // [MENU CANVAS 12.11.2026] the canvas shows the frame the monitor would show: the game camera alone draws it
        // (with clones and the quad view the RE7 test of 12.11.2026 showed parts twice, parts missing and wrong sizes)
        if (m_flatscreen_overlay) {
            return 0u;
        }
#endif

        if (is_using_multipass()) {
            if (!quadview::State::get().requested()) {
                return 1u;
            }

            return quadview::State::get().mono_periphery() ? 2u : 3u;
        }

        return 0u;
    }

    // [STEREO FOVEA] the view a scene layer's camera renders: which eye and whether it is a fovea (inset) view.
    // Multipass + quad view, stereo periphery: primary = wide left, clone 0 = wide right, clone 1 = fovea left,
    // clone 2 = fovea right. Mono periphery: primary = wide view of both eyes (eye = CENTER_EYE), clone 0 = fovea left,
    // clone 1 = fovea right. Plain multipass: primary = left, clone 0 = right. Returns false for a camera that is none of
    // these (sniper scope etc.) and outside multipass.
    bool view_of_camera(const RECamera* camera, int32_t& eye, bool& fovea) const;

    // [FOVEA FOV TEST 06.11.2026 evening] the field of view (degrees, the camera's FOV property: vertical when vertical is set,
    // otherwise horizontal, for that aspect) of the narrowest frustum around the camera's axis that holds this eye's fovea
    // with a margin, never wider than max_fov; max_fov outside the quad view or without a fovea yet. Set in update_camera
    // (WaitRendering, the last write before the frame is rendered) for the fovea cameras during the GPU test.
    float fovea_cull_fov(int32_t eye, float max_fov, float aspect, bool vertical);

    // [MONO PERIPHERY] projection of the shared wide view: the smallest frustum that holds both eyes' frusta, and the
    // eye transform of its camera (between the eyes). Both follow the zoom like the eye ones.
    Matrix4x4f get_union_projection_matrix();
    // [NEAR CLIP 09.11.2026] the smallest near clip plane the VR cameras get (0 = the game's own); see m_near_clip_min
    float get_near_clip_min() const { return (std::max)(m_near_clip_min->value(), 0.0f); }
    Matrix4x4f get_center_eye_transform(bool flip = false);
    void publish_frusta(); // -> quadview::State (geometry for the reprojection shader), once per frame

    // a clone the technique does not use (left over from another setting): its scene layer is switched off
    bool is_skipped_layer_camera(const RECamera* camera) const;
    // switches the scene layers of skipped clones off (via.render.layer.Scene Enable) and the others on, once per frame
    void apply_layer_skips();
    uint32_t m_layers_switched_off{0}; // how many clone layers are off right now (log)

    RenderingTechnique get_rendering_technique() const {
        return (RenderingTechnique)m_rendering_technique->value();
    }

    // Functions that generally use a mutex or have more complex logic
    float get_standing_height();
    Vector4f get_standing_origin();

    // [ROOMSCALE-KAMERA 16.09.2026] Hoehe, die das Bein-IK gerade ueber Leons Kopf
    // uebernimmt (<= 0). Die Spielkamera haengt am Charakter und sinkt damit
    // schon mit -- ohne Ausgleich zoege der Headset-Versatz dieselbe Hoehe ein
    // zweites Mal ab. Gesetzt NUR von RE4VRMovement::roomscale(), sonst immer 0.
    void set_roomscale_camera_y_comp(float y) { m_roomscale_camera_y_comp = y; }
    float get_roomscale_camera_y_comp() const { return m_roomscale_camera_y_comp; }

    // [KAMERA-IST-HOEHE 16.09.2026] Hoehe von Leons Body-Transform, gemeldet von
    // roomscale(). Damit misst apply_hmd_transform, wie weit die Spielkamera
    // TATSAECHLICH unter ihrer Stehhoehe liegt -- statt das IK-Soll abzuziehen.
    // clear_* verwirft auch die gelernte Stehhoehe (Body kann gewechselt sein).
    void set_roomscale_body_y(float y) { m_rs_body_y = y; m_rs_body_y_valid = true; }
    void clear_roomscale_body() {
        m_rs_body_y_valid = false;
        m_rs_base_stand_valid = false;
        m_rs_drop_smooth = 0.0f;
        m_rs_drop_t_valid = false;
    }
    void set_standing_origin(const Vector4f& origin);

    // s. set_roomscale_camera_y_comp. 0 = kein Ausgleich (ohne Roomscale immer).
    float m_roomscale_camera_y_comp{0.0f};

    // [KAMERA-IST-HOEHE 16.09.2026] s. set_roomscale_body_y. Ohne Roomscale bleibt
    // m_rs_body_y_valid false -- dann rechnet die Kamera wie immer.
    float m_rs_body_y{0.0f};
    bool  m_rs_body_y_valid{false};
    float m_rs_base_stand{0.0f};
    bool  m_rs_base_stand_valid{false};

    // [KAMERA-LERP 16.09.2026 -- Ansage des Users: "lerpen, aber schneller, nah an
    // 1:1"] Geglaettet wird NUR der Ausgleich, nie die Kopfbewegung selbst.
    // Ueber echte Zeit, damit zwei Aufrufe pro Frame (je Auge) nicht doppelt
    // so schnell glaetten.
    float m_rs_drop_smooth{0.0f};
    std::chrono::steady_clock::time_point m_rs_drop_t{};
    bool  m_rs_drop_t_valid{false};

    glm::quat get_rotation_offset();
    void set_rotation_offset(const glm::quat& offset);
    void recenter_view();

    glm::quat get_gui_rotation_offset();
    void set_gui_rotation_offset(const glm::quat& offset);
    void recenter_gui(const glm::quat& from);

    Vector4f get_current_offset();

    Matrix4x4f get_current_eye_transform(bool flip = false);
    Matrix4x4f get_current_projection_matrix(bool flip = false);
    Matrix4x4f get_projection_matrix(uint32_t pass);
    Matrix4x4f get_eye_transform(uint32_t pass);

    auto& get_controllers() const {
        return m_controllers;
    }

    bool is_using_controllers() const {
        return !m_controllers.empty() && (std::chrono::steady_clock::now() - m_last_controller_update) <= std::chrono::seconds((int32_t)m_motion_controls_inactivity_timer->value());
    }

    bool is_hmd_active() const {
        return get_runtime()->ready();
    }
    
    bool is_openvr_loaded() const {
        return m_openvr != nullptr && m_openvr->loaded;
    }

    bool is_openxr_loaded() const {
        return m_openxr != nullptr && m_openxr->loaded;
    }

    bool is_using_hmd_oriented_audio() {
        return m_hmd_oriented_audio->value();
    }

    void toggle_hmd_oriented_audio() {
        m_hmd_oriented_audio->toggle();
    }

    // "Disable GUI Projection Matrix Override" checkbox, exposed to Lua
    bool is_gui_projection_matrix_override_disabled() const {
        return m_disable_gui_camera_projection_matrix_override;
    }

    void set_gui_projection_matrix_override_disabled(bool state) {
        m_disable_gui_camera_projection_matrix_override = state;
    }

    // Stops on_pre_gui_draw_element from repositioning GUI elements in VR space (the
    // hook behind "2D UI Distance" / "World-Space UI Scale"), handing each element back
    // untouched instead.
    //
    // Belongs together with the projection override above: a screen that draws through an
    // ORTHOGRAPHIC gui camera - RE4's map does, measured live: OrthographicRH - has no
    // parallax at all, every layer sits exactly on top of the others. Keeping that matrix
    // while still placing the individual elements in space is a contradiction, and it is
    // what makes a map's markers drift against its outline. Separate flag so both halves
    // can be compared on their own.
    bool is_gui_element_override_disabled() const {
        return m_disable_gui_element_override;
    }

    void set_gui_element_override_disabled(bool state) {
        m_disable_gui_element_override = state;
    }

    // Mono rendering. Both eyes render from the same eye transform, so both displays
    // end up showing the exact same image (scopes, binoculars, map).
    bool is_mono_rendering() const {
        return m_mono_rendering;
    }

    void set_mono_rendering(bool state) {
        m_mono_rendering = state;
    }

    uint32_t get_mono_rendering_eye() const {
        return m_mono_rendering_eye;
    }

    // 0 = left eye, 1 = right eye
    void set_mono_rendering_eye(uint32_t eye) {
        m_mono_rendering_eye = eye != 0 ? 1 : 0;
    }

    // Whether mono rendering also forces the chosen eye's PROJECTION matrix onto both eyes.
    //
    // Default (false) is what you almost always want: both eyes render from the same
    // position, but each display keeps its own off-center frustum, so the two identical
    // images still line up and fuse into one flat picture.
    //
    // With this on, both displays get the same asymmetric frustum. The pixels are then
    // identical but sit laterally offset on the right panel, and the eyes can no longer
    // fuse them - the image visibly refuses to come together. Kept switchable only so
    // both variants can be compared without another rebuild.
    bool is_mono_projection() const {
        return m_mono_projection;
    }

    void set_mono_projection(bool state) {
        m_mono_projection = state;
    }

    // --- Flatscreen canvas ---------------------------------------------------
    // Shows the finished game frame as a flat quad in front of the head (a SteamVR
    // overlay) instead of stretching it across both eyes as a stereo image. While it
    // runs, all camera overrides are suspended, so the engine renders exactly what it
    // would render on a monitor - every UI layer then sits relative to the others just
    // like it does on a TV, which is something no stereo setting can achieve.
    //
    // Requirements: OpenVR and D3D12. Under OpenXR or D3D11 nothing happens at all.
    // Everything here is additive and off by default; with the flag off, not a single
    // existing code path changes.
    bool is_flatscreen_overlay() const {
        return m_flatscreen_overlay;
    }

    // [FXAA 12.11.2026] FXAA off in every view (CameraDuplicator::force_fxaa_off, disable_bad_effects)
    bool is_fxaa_forced_off() const {
        return m_force_fxaa_off->value();
    }

    // [WINDOW MODE fix103 20.11.2026]
    bool is_force_windowed() const {
        return m_force_windowed->value();
    }

    // [ENGINE SHADOWS 30.10.2026] the engine shadow test of FoveatedRendering: while >= 0 disable_bad_effects keeps the
    // dynamic shadows at this value (0 off, 1 on) instead of forcing them on (it did so every frame: the test of 30.10
    // measured nothing). -1 = no test.
    void set_dynamic_shadow_override(int value) {
        m_dynamic_shadow_override.store(value);
    }

    // [DIRECT 8 BIT 30.10.2026] the headset texture the quad view's eye pass may write for `eye` itself, or null (see
    // vrmod::D3D12Component::direct_eye_target). Render thread.
    ID3D12Resource* direct_eye_target(int eye) {
        return m_d3d12.direct_eye_target(this, eye);
    }

    void set_flatscreen_overlay(bool state) {
        m_flatscreen_overlay = state;
    }

    // Width of the canvas in meters (height follows from the frame's aspect ratio).
    float get_flatscreen_overlay_width() const {
        return m_flatscreen_overlay_width;
    }

    void set_flatscreen_overlay_width(float width) {
        if (width < 0.1f) { width = 0.1f; }
        if (width > 20.0f) { width = 20.0f; }
        m_flatscreen_overlay_width = width;
    }

    // [CANVAS ASPECT 12.11.2026] width / height of the picture in the frame (0 = as the texture). The frame is the headset's
    // backbuffer (RE7: 3400x3468); a game picture made for another shape is shown with that shape (wider texels).
    float get_flatscreen_overlay_aspect() const {
        return m_flatscreen_overlay_aspect;
    }

    void set_flatscreen_overlay_aspect(float aspect) {
        m_flatscreen_overlay_aspect = aspect > 0.2f && aspect < 5.0f ? aspect : 0.0f;
    }

    // [CANVAS_RECENTER 26.09.2026] Die raumfeste Leinwand stellt sich bei jedem Recenter neu vor
    // den Kopf (Recenter-Knopf/-Taste und das Recenter-Signal der Runtime).
    void request_flatscreen_reanchor() {
        m_flatscreen_reanchor = true;
    }

    bool consume_flatscreen_reanchor() {
        return m_flatscreen_reanchor.exchange(false);
    }

    // Distance of the canvas in front of the head, in meters.
    float get_flatscreen_overlay_distance() const {
        return m_flatscreen_overlay_distance;
    }

    void set_flatscreen_overlay_distance(float distance) {
        if (distance < 0.1f) { distance = 0.1f; }
        if (distance > 20.0f) { distance = 20.0f; }
        m_flatscreen_overlay_distance = distance;
    }

    // --- Suspend: echtes Flatscreen ------------------------------------------
    // Parkt saemtliche Engine-Eingriffe auf einmal: Kamera-, Projektions-, GUI-
    // Projektions- und GUI-Element-Override, die HMD-Groesse fuer den Backbuffer
    // sowie die Overlay-/PostEffect-Layer-Eingriffe. Das Spiel rendert dann so,
    // als liefe es flach -- inklusive der orthografischen GUI-Kamera, an der die
    // Karte sonst scheitert; beide Augen bekommen dasselbe Bild.
    //
    // Was BEWUSST weiterlaeuft: der Frame-Zyklus der Runtime (Submit bzw.
    // xrEndFrame). Eine Runtime, die kein Frame mehr bekommt, reprojiziert das
    // alte weiter -- das Headset wuerde einfrieren statt flach zu zeigen.
    //
    // Default false, und jede Abfrage ist ein zusaetzliches ||: solange kein
    // Script set_vr_suspended(true) ruft, ist der Code bitgleich zu vorher.
    bool is_vr_suspended() const {
        return m_vr_suspended;
    }

    void set_vr_suspended(bool state) {
        m_vr_suspended = state;
    }

    // --- RE4: Karte am Kopf festpinnen --------------------------------------
    // Messbefund 2026-08-10: on_pre_gui_draw_element heftet jede Screen-View vor die
    // SPIELKAMERA (m_original_camera_matrix) und dreht/skaliert sie aus ihrem eigenen
    // Abstand zum Render-Auge. Der Kopf bewegt sich davon unabhaengig -- deshalb driften
    // Kartenumriss, Navigationskreuz und Funde im HMD gegeneinander, obwohl die Karte am
    // Monitor korrekt aussieht (ihre GUI-Kamera ist orthografisch, dort gibt es keine
    // Parallaxe). Gui_ui3120 kam obendrein als World herein und wurde gar nicht angefasst.
    //
    // Mit diesem Flag bekommen alle sechs Karten-GUIs denselben Anker (den Kopf), dieselbe
    // Distanz und dieselbe Rotation -- sie koennen sich dann gar nicht mehr gegeneinander
    // verschieben. Default aus; bei false ist der Code bitgleich zu vorher.
    bool is_map_face_glue() const {
        return m_map_face_glue;
    }

    void set_map_face_glue(bool state) {
        m_map_face_glue = state;
    }

    // Staffelung der Karten-Ebenen in Metern (Default 2 mm). 0 = alle exakt gleich weit,
    // dann entscheidet die Zeichenreihenfolge und eine Ebene kann eine andere schlucken.
    float get_map_glue_layer_gap() const {
        return m_map_glue_layer_gap;
    }

    void set_map_glue_layer_gap(float gap) {
        if (gap < 0.0f) { gap = 0.0f; }
        if (gap > 0.05f) { gap = 0.05f; }
        m_map_glue_layer_gap = gap;
    }

    // --- Welche GUIs gepinnt werden: Liste, KEIN Hardcode --------------------
    // Frueher standen die sechs Karten-GUIs fest im Code. Jetzt ist es eine Liste
    // Name-Hash -> Reihenfolge, die ein Script zur Laufzeit fuellt: eine neue Problem-GUI
    // braucht damit kein Compile mehr, nur eine Zeile Lua. Ohne Zutun stehen die sechs
    // Karten-GUIs drin, das Verhalten bleibt also wie gehabt.
    // Die Reihenfolge (0 = am weitesten hinten) staffelt die Ebenen um `layer_gap`.
    bool is_glue_gui(uint32_t name_hash, int* order_out = nullptr);
    void set_glue_gui_hash(uint32_t name_hash, int order);
    void remove_glue_gui_hash(uint32_t name_hash);
    void clear_glue_guis();
    void reset_glue_guis();          // zurueck auf die sechs Karten-GUIs
    size_t get_glue_gui_count();

    float get_map_glue_distance() const {
        return m_map_glue_distance;
    }

    void set_map_glue_distance(float distance) {
        if (distance < 0.2f) { distance = 0.2f; }
        if (distance > 10.0f) { distance = 10.0f; }
        m_map_glue_distance = distance;
    }

    // --- [GOLD-FX 29.09.2026] Gold-Partikel-Spuren im Inlay-Menue -------------
    // Blendet in VR via.gui.Effect2D/Effect2DTexture mit Target 4 aus (zeichnen in
    // das ganze Bild, das in VR nie geleert wird -> bleibende Schlieren). Details
    // bei gold_fx in VR.cpp. Gesteuert von RE4VRUi (Option, Standard an).
    // --- [MAP-ASPECT 29.09.2026] Karten-Umriss in VR seitlich gestreckt -----------
    // Die GUICamera der Karte (Gui_ui3120) baut ihre Ortho-Projektion aus der View-
    // Groesse = Augengroesse (Seitenverhaeltnis ~0.95 statt 16:9) -> Umriss pannt
    // schneller als die Icons. Solange die Karte offen ist, wird die x-Spalte der
    // GUI-Kamera-Projektion auf 16:9 zurueckgerechnet. Gesteuert von RE4VRUi.
    void set_map_aspect(bool active, bool fix) {
        m_map_aspect_active = active;
        m_map_aspect_fix = fix;
    }
    static void map_aspect_apply(Matrix4x4f& m);

    void set_hide_feedback_fx(bool hide) {
        m_hide_feedback_fx = hide;
    }

    // True while the engine must be left alone (canvas mode or suspend). Deliberately
    // separate from the m_disable_*_override checkboxes so those keep whatever was set there.
    bool should_suspend_camera_overrides() const {
        return m_flatscreen_overlay || m_vr_suspended;
    }

    // Canvas mode shows the finished monitor frame on a quad in front of the head.
    // For that to look like a TV, the stereo image behind it must go away - otherwise
    // the canvas merely floats in front of a still-rendered (and, with the overrides
    // suspended, badly distorted) world. So both eyes get black while it is on.
    //
    // Black is submitted, the submit itself is NOT skipped: a runtime that gets no
    // frame starts reprojecting the previous one, which is exactly the judder we are
    // trying to avoid. The eye textures are cleared instead of filled.
    bool should_blank_all_eyes() const {
        return m_flatscreen_overlay;
    }

    // The two remaining override checkboxes, exposed so a script can reach them without
    // the VR menu (which a release build may not show at all).
    bool is_projection_matrix_override_disabled() const {
        return m_disable_projection_matrix_override;
    }

    void set_projection_matrix_override_disabled(bool state) {
        m_disable_projection_matrix_override = state;
    }

    bool is_view_matrix_override_disabled() const {
        return m_disable_view_matrix_override;
    }

    void set_view_matrix_override_disabled(bool state) {
        m_disable_view_matrix_override = state;
    }

    // --- Projection tweaks (scope zoom) --------------------------------------
    // A scope zoom is nothing but a narrow FOV on the game camera - and that FOV is
    // exactly what gets thrown away in VR, because the projection is built from the
    // headset frustum instead. These let a script put the zoom back.
    //
    // Applied to the projection we already have rather than building a new matrix, so
    // handedness, near/far and the per-eye asymmetry all survive untouched.
    //
    // zoom: factor, 1.0 = off (2.0 = twice as close).
    float get_projection_zoom() const {
        return m_projection_zoom;
    }

    void set_projection_zoom(float zoom) {
        if (zoom < 0.01f) { zoom = 0.01f; }
        if (zoom > 50.0f) { zoom = 50.0f; }
        m_projection_zoom = zoom;
    }

    // [ZOOM_STEREO] Siehe m_zoom_scales_eye_offset. Umschaltbar, um beide Varianten im
    // Spiel zu vergleichen, ohne neu zu bauen.
    bool is_zoom_scaling_eye_offset() const {
        return m_zoom_scales_eye_offset->value();
    }

    void set_zoom_scales_eye_offset(bool state) {
        m_zoom_scales_eye_offset->value() = state;
    }

    // [ZOOM_DEPTH] Siehe m_zoom_shrinks_ipd.
    bool is_zoom_shrinking_ipd() const {
        return m_zoom_shrinks_ipd->value();
    }

    void set_zoom_shrinks_ipd(bool state) {
        m_zoom_shrinks_ipd->value() = state;
    }

    // fov: vertical field of view in degrees, 0 = off. Wins over zoom when set, so a
    // script can hand over the game's own scope FOV directly.
    float get_projection_fov() const {
        return m_projection_fov;
    }

    void set_projection_fov(float fov) {
        if (fov < 0.0f) { fov = 0.0f; }
        if (fov > 179.0f) { fov = 179.0f; }
        m_projection_fov = fov;
    }

    // --- Image shift ---------------------------------------------------------
    // Moves the finished image inside the panel, applied at submit time via the
    // compositor's texture bounds.
    //
    // This is deliberately the LAST step in the chain: once the projection and the view
    // matrix are handed back to the game (scope aiming), nothing we compute upstream is
    // used any more, so a shift built into the projection has no effect at all. The
    // bounds, however, are ours in every configuration.
    //
    // Units are fractions of the image: 0.01 = one percent of its width/height.
    float get_image_shift_x() const {
        return m_image_shift_x;
    }

    void set_image_shift_x(float shift) {
        if (shift < -0.5f) { shift = -0.5f; }
        if (shift > 0.5f) { shift = 0.5f; }
        m_image_shift_x = shift;
    }

    float get_image_shift_y() const {
        return m_image_shift_y;
    }

    void set_image_shift_y(float shift) {
        if (shift < -0.5f) { shift = -0.5f; }
        if (shift > 0.5f) { shift = 0.5f; }
        m_image_shift_y = shift;
    }

    // The bounds to submit with, shift included. Sampling outside 0..1 is clamped by the
    // runtime, so the edge smears rather than wrapping - fine for the small nudges this
    // is meant for.
    vr::VRTextureBounds_t get_shifted_bounds(bool right_eye) const {
        auto bounds = right_eye ? m_right_bounds : m_left_bounds;

        bounds.uMin -= m_image_shift_x;
        bounds.uMax -= m_image_shift_x;
        bounds.vMin -= m_image_shift_y;
        bounds.vMax -= m_image_shift_y;

        return bounds;
    }

    // Blanks one eye entirely (that display gets black instead of the frame).
    // -1 = off, 0 = blank the left eye, 1 = blank the right eye.
    //
    // For a scope this is what you actually want: with both eyes fed the same image the
    // brain still tries to fuse two slightly different views of the reticle. Blacking the
    // non-aiming eye removes the conflict outright, the way closing an eye does in reality.
    // [POSE_FREEZE 2026-08-11] Blick einfrieren, ohne aus Lua hinterherzuschreiben.
    //
    // Warum im Fork und nicht im Script: das Scope-Lua neutralisiert die Kopfdrehung, indem
    // es pro Frame rotation_offset = conjugate(HMD) setzt -- aber nur an zwei Punkten
    // (Frame-Mitte und BeginRendering). Danach holt der Renderer die HMD-Pose erneut, im
    // Multipass sogar je Pass, und der Compositor bekommt zusaetzlich die frische Pose zum
    // Reprojizieren. Jede dieser Stellen sieht eine andere Kopfhaltung, und weil das
    // Scope-Bild bewusst kopfunabhaengig ist, bleibt die Differenz als Wackeln stehen --
    // sichtbar sogar am Scope-RAND, der ja bildschirmfest sein muesste.
    //
    // Mit diesem Schalter liefert die HMD-Rotation ab dem Einfrieren ueberall denselben
    // Wert: fuer jeden Renderpass, fuer die Kamera-Overrides und fuer die Pose, die an den
    // Compositor geht. Die POSITION bleibt echt -- der seitliche Augen-Versatz im Scope
    // laeuft weiter ueber standing_origin.
    bool is_pose_freeze() const {
        return m_pose_freeze;
    }

    void set_pose_freeze(bool on);

    // [POSE_FREEZE/SUBMIT 2026-08-11] Welche Pose der Compositor als "dafuer wurde
    // gerendert" bekommt, waehrend der Blick eingefroren ist. Live umschaltbar, damit die
    // Richtung im Spiel entschieden werden kann statt per Neubau:
    //   0 = wie bisher: gar keine Angabe (Runtime nimmt ihre eigene Pose an)
    //   1 = die EINGEFRORENE Pose -> Compositor dreht die Differenz nach, das Bild bleibt
    //       weltfest und wandert bei Kopfbewegung
    //   2 = die FRISCHE Pose -> Differenz ~0, der Compositor dreht nichts nach, das Bild
    //       klebt am Display; das ist es, was ein eingefrorener Blick braucht
    int32_t get_pose_freeze_submit() const {
        return m_pose_freeze_submit;
    }

    void set_pose_freeze_submit(int32_t mode) {
        m_pose_freeze_submit = (mode >= 0 && mode <= 2) ? mode : 0;

        if (m_openxr != nullptr) {
            m_openxr->pose_freeze_submit = m_pose_freeze_submit;
        }
    }

    vr::HmdMatrix34_t get_submit_pose() const;

    int32_t get_blank_eye() const {
        return m_blank_eye;
    }

    void set_blank_eye(int32_t eye) {
        m_blank_eye = (eye == 0 || eye == 1) ? eye : -1;
    }

    // Lens shift in projection units, for lining the zoomed image up with the optic.
    float get_projection_shift_x() const {
        return m_projection_shift_x;
    }

    void set_projection_shift_x(float shift) {
        m_projection_shift_x = shift;
    }

    float get_projection_shift_y() const {
        return m_projection_shift_y;
    }

    void set_projection_shift_y(float shift) {
        m_projection_shift_y = shift;
    }

    const Matrix4x4f& get_last_render_matrix() {
        return m_render_camera_matrix;
    }

    Vector4f get_position(uint32_t index)  const;
    Vector4f get_velocity(uint32_t index)  const;
    Vector4f get_angular_velocity(uint32_t index)  const;
    Matrix4x4f get_rotation(uint32_t index)  const;
    Matrix4x4f get_transform(uint32_t index) const;
    vr::HmdMatrix34_t get_raw_transform(uint32_t index) const;

    const auto& get_eyes() const {
        return get_runtime()->eyes;
    }

    void apply_hmd_transform(glm::quat& rotation, Vector4f& position);
    void apply_hmd_transform(::REJoint* camera_joint);
    
    bool is_hand_behind_head(VRRuntime::Hand hand, float sensitivity = 0.2f) const;
    bool is_action_active(vr::VRActionHandle_t action, vr::VRInputValueHandle_t source = vr::k_ulInvalidInputValueHandle) const;

    // [MENUE-STEUERUNG 11.09.2026] Solange das Mod-Menue offen ist (und kurz danach,
    // bis alles losgelassen ist), liefern is_action_active und get_*_stick_axis
    // NICHTS -- die zentrale Stelle, ueber die alle RE4VR-Module und Lua die
    // Controller lesen. Das Menue selbst liest ueber die _raw-Varianten.
    bool is_action_active_raw(vr::VRActionHandle_t action, vr::VRInputValueHandle_t source = vr::k_ulInvalidInputValueHandle) const;
    bool is_menu_input_blocked() const;
    void set_menu_release_guard(bool on) { m_menu_release_guard = on; }
    bool is_menu_release_guard() const { return m_menu_release_guard; }
    bool m_menu_release_guard{false};

    // [GRIP_FORCE] Everything about the grip threshold is configured from Lua
    // (autorun/re4_vr_capacitive.lua) -- deliberately NO UI in the framework.
    // hand: 0 = left, 1 = right.
    float get_grip_analog(int hand) const {
        if (hand < 0 || hand > 1) {
            return 0.0f;
        }

        return m_grip_last_value[hand];
    }

    // 0 = runtime boolean (no analog input bound), 1 = squeeze/value (capacitive), 2 = squeeze/force.
    int get_grip_source(int hand) const {
        if (hand < 0 || hand > 1) {
            return 0;
        }

        return m_grip_last_source[hand];
    }

    void set_grip_settings(bool use_analog, bool prefer_force, float press, float release) {
        m_grip_use_analog->value() = use_analog;
        m_grip_prefer_force->value() = prefer_force;
        m_grip_activate_threshold->value() = press;
        // A release point above the press point would latch the grip on forever.
        m_grip_deactivate_threshold->value() = (release > press) ? press : release;
    }
    Vector2f get_joystick_axis(vr::VRInputValueHandle_t handle) const;

    Vector2f get_left_stick_axis() const;
    Vector2f get_right_stick_axis() const;

    // [MENUE-STEUERUNG 11.09.2026] Ungesperrt, nur fuers Mod-Menue.
    Vector2f get_joystick_axis_raw(vr::VRInputValueHandle_t handle) const;
    Vector2f get_left_stick_axis_raw() const;
    Vector2f get_right_stick_axis_raw() const;

    void trigger_haptic_vibration(float seconds_from_now, float duration, float frequency, float amplitude, vr::VRInputValueHandle_t source = vr::k_ulInvalidInputValueHandle);
    
    auto get_action_set() const { return m_action_set; }
    auto& get_active_action_set() const { return m_active_action_set; }
    auto get_action_trigger() const { return m_action_trigger; }
    auto get_action_grip() const { return m_action_grip; }
    auto get_action_joystick() const { return m_action_joystick; }
    auto get_action_joystick_click() const { return m_action_joystick_click; }
    auto get_action_a_button() const { return m_action_a_button; }
    auto get_action_b_button() const { return m_action_b_button; }
    auto get_action_weapon_dial() const { return m_action_weapon_dial; }
    auto get_action_minimap() const { return m_action_minimap; }
    auto get_action_block() const { return m_action_block; }
    auto get_action_dpad_up() const { return m_action_dpad_up; }
    auto get_action_dpad_down() const { return m_action_dpad_down; }
    auto get_action_dpad_left() const { return m_action_dpad_left; }
    auto get_action_dpad_right() const { return m_action_dpad_right; }
    auto get_action_frame_left_a() const { return m_action_frame_left_a; }   // [STEAM_FRAME]
    auto get_action_frame_left_b() const { return m_action_frame_left_b; }   // [STEAM_FRAME]
    auto get_action_frame_menu() const { return m_action_frame_menu; }       // [STEAM_FRAME]
    auto get_action_heal() const { return m_action_heal; }
    auto get_action_touchpad_click() const { return m_action_touchpad_click; }
    auto get_action_touchpad() const { return m_action_touchpad; }
    // [TRACKPAD 15.09.2026] Rohe Trackpad-Achse der rechten Hand, unabhaengig
    // vom Stick. 0 auf Controllern ohne Trackpad.
    Vector2f get_right_touchpad_axis() const;
    // [TRACKPAD-PRESS 15.09.2026] "Gedrueckt?" fuer beide Runtimes: unter
    // OpenVR der Klick, unter OpenXR die Kraft gegen eine Schwelle.
    bool is_touchpad_pressed(VRRuntime::Hand hand) const;
    // [DIAGNOSE 15.09.2026] Rohe Kraft am Trackpad (nur OpenXR/Index), fuer die
    // Anzeige im Dev-Tree.
    float get_touchpad_force(VRRuntime::Hand hand) const;
    auto get_action_touchpad_force() const { return m_action_touchpad_force; }
    auto get_left_joystick() const { return m_left_joystick; }
    auto get_right_joystick() const { return m_right_joystick; }

    const auto& get_action_handles() const { return m_action_handles;}

    auto get_ui_scale() const { return m_ui_scale_option->value(); }
    const auto& get_raw_projections() const { return get_runtime()->raw_projections; }

    void unhide_crosshair() {
        m_last_crosshair_hide = std::chrono::steady_clock::now();
    }
    
    void notify_camera_destroyed(RECamera* camera) {
        for (auto& existing_camera : m_multipass_cameras) {
            if (existing_camera == camera) {
                existing_camera = nullptr;
            }
        }
    }

    void set_multipass_camera(RECamera* camera, uint32_t index) {
        if (index >= m_multipass_cameras.size()) {
            return;
        }

        m_multipass_cameras[index] = camera;
    }

    // [STEREO FOVEA] primary camera or one of its clones in use (the projection hook must serve all of them)
    bool is_multipass_camera(const REManagedObject* camera) const {
        if (camera == nullptr) {
            return false;
        }

        for (auto existing_camera : m_multipass_cameras) {
            if (existing_camera != nullptr && (const REManagedObject*)existing_camera == camera) {
                return true;
            }
        }

        return false;
    }

    // The cameras that get the headset pose every frame (update_camera_origin) and the render settings:
    // [0] primary, then its clones in use, nullptr after them. [STEREO FOVEA 27.10.2026] 4 entries: the fovea clones
    // of the multipass quad view got no pose (test 27.10.2026: third-person view inside the fovea).
    static constexpr size_t MAX_CAMERAS = 4;
    std::array<RECamera*, MAX_CAMERAS> get_cameras() const;

#if defined(RE7)
    void update_menu_canvas();     // [MENU CANVAS 12.11.2026]
    void apply_menu_sheet();       // [MENU SHEET 14.11.2026]
    void update_menu_sheet_objects(); // [MENU SHEET fix63] LateUpdateBehavior: the label's mesh dynamic while the sheet is up
    void find_menu_sheet_label();  // [MENU SHEET 14.11.2026]
    void update_game_vr_menus();   // [GAME VR MENUS 12.11.2026]
#if !REVR_RELEASE // [RELEASE SWITCH fix141]
    void write_vr_research_file(); // [VR RESEARCH 12.11.2026]
#endif
#endif

    // [HEIGHT PROBE 12.11.2026] the frame's camera heights for the periodic log (VR.cpp)
#if !REVR_RELEASE // [RELEASE SWITCH fix141]
    std::string height_probe_text();
#endif
    auto& get_camera_duplicator() {
        return m_camera_duplicator;
    }

    bool is_quadview_inset_layer(void* scene_layer) const; // [QUADVIEW] scene layer of the cloned (inset) camera
    // [FOUR VIEWS fix185] ... or of the right eye's wide view: every view but the main camera's
    bool is_quadview_clone_layer(void* scene_layer) const;

private:
    Vector4f get_position_unsafe(uint32_t index) const;
    Vector4f get_velocity_unsafe(uint32_t index) const;
    Vector4f get_angular_velocity_unsafe(uint32_t index) const;

private:
    // Hooks
    void on_view_get_size(REManagedObject* scene_view, float* result) override;
    static void inputsystem_update_hook(void* ctx, REManagedObject* input_system);
    bool wants_camera_matrix_hooks() const override { return true; }
    void on_camera_get_projection_matrix(REManagedObject* camera, Matrix4x4f* result) override;
    static Matrix4x4f* gui_camera_get_projection_matrix_hook(REManagedObject* camera, Matrix4x4f* result);
    // [QUADVIEW] Turns the eye projection into the inset (gaze) sub-frustum when the inset view is being set up.
    void apply_quadview_inset(REManagedObject* camera, Matrix4x4f& projection, bool gui_camera);
    void narrow_fovea_layer(sdk::renderer::layer::Scene* layer, int32_t eye, uint32_t keep_whole); // [LIGHTS fix82 / fix83] see VR.cpp
    void on_camera_get_view_matrix(REManagedObject* camera, Matrix4x4f* result) override;
    
    static HookManager::PreHookResult pre_set_hdr_mode(std::vector<uintptr_t>& args, std::vector<sdk::RETypeDefinition*>& arg_tys, uintptr_t ret_addr);
    static void post_set_hdr_mode(uintptr_t& ret_val, sdk::RETypeDefinition* ret_ty, uintptr_t ret_addr) {}

    bool on_pre_overlay_layer_update(sdk::renderer::layer::Overlay* layer, void* render_context) override;
    bool on_pre_overlay_layer_draw(sdk::renderer::layer::Overlay* layer, void* render_context) override;
    void on_overlay_layer_draw(sdk::renderer::layer::Overlay* overlay_layer, void* render_context) override;

    bool on_pre_post_effect_layer_update(sdk::renderer::layer::PostEffect* layer, void* render_context) override;
    bool on_pre_post_effect_layer_draw(sdk::renderer::layer::PostEffect* layer, void* render_context) override;
    void on_post_effect_layer_draw(sdk::renderer::layer::PostEffect* layer, void* render_context) override;
    uint32_t m_previous_distortion_type{};
    bool m_set_next_post_effect_distortion_type{false};

    bool on_pre_scene_layer_update(sdk::renderer::layer::Scene* layer, void* render_context) override;
    void on_scene_layer_update(sdk::renderer::layer::Scene* layer, void* render_context) override;
    bool on_pre_scene_layer_draw(sdk::renderer::layer::Scene* layer, void* render_context) override;

    void on_prepare_output_layer_draw(sdk::renderer::layer::PrepareOutput* layer, void* render_context) override;
    bool on_pre_prepare_output_layer_draw(sdk::renderer::layer::PrepareOutput* layer, void* render_context) override;   // [UI_TEST 28.09.2026]

    struct SceneLayerData {
        SceneLayerData() = default;
        SceneLayerData(sdk::renderer::SceneInfo* info) {
            setup(info);
        }

        void setup(sdk::renderer::SceneInfo* info) {
            scene_info = info;
            if (scene_info != nullptr) {
                this->view_projection_matrix = scene_info->view_projection_matrix;
            }
        }

        void post_setup(int32_t index) {
            scene_info->old_view_projection_matrix = previous_view_projection_matrices[(index - 1) % 2];
            previous_view_projection_matrices[index % 2] = scene_info->view_projection_matrix;
        }

        sdk::renderer::SceneInfo* scene_info{};
        Matrix4x4f view_projection_matrix{};
        std::array<Matrix4x4f, 2> previous_view_projection_matrices{};
    };

    std::unordered_map<sdk::renderer::layer::Scene*, std::array<SceneLayerData, 5>> m_scene_layer_data {};

    static void wwise_listener_update_hook(void* listener);

    //static float get_sharpness_hook(void* tonemapping);

    // initialization functions
    std::optional<std::string> initialize_openvr();
    std::optional<std::string> initialize_openvr_input();
    std::optional<std::string> initialize_openxr();
    std::optional<std::string> initialize_openxr_input();
    std::optional<std::string> initialize_openxr_swapchains();
    std::optional<std::string> hijack_resolution();
    std::optional<std::string> hijack_input();
    std::optional<std::string> hijack_camera();
    std::optional<std::string> hijack_wwise_listeners(); // audio hook

    std::optional<std::string> reinitialize_openvr() {
        REVR_LOG(spdlog::info("Reinitializing OpenVR"));
        std::scoped_lock _{m_openvr_mtx};

        m_runtime.reset();
        m_runtime = std::make_shared<VRRuntime>();
        m_openvr.reset();

        // Reinitialize openvr input, hopefully this fixes the issue
        m_controllers.clear();
        m_controllers_set.clear();

        auto e = initialize_openvr();

        if (e) {
            REVR_LOG(spdlog::error("Failed to reinitialize OpenVR: {}", *e));
        }

        return e;
    }

    std::optional<std::string> reinitialize_openxr() {
        REVR_LOG(spdlog::info("Reinitializing OpenXR"));
        std::scoped_lock _{m_openvr_mtx};

        if (m_is_d3d12) {
            m_d3d12.openxr().destroy_swapchains();
        } else {
            m_d3d11.openxr().destroy_swapchains();
        }

        m_openxr.reset();
        m_runtime.reset();
        m_runtime = std::make_shared<VRRuntime>();
        
        m_controllers.clear();
        m_controllers_set.clear();

        auto e = initialize_openxr();

        if (e) {
            REVR_LOG(spdlog::error("Failed to reinitialize OpenXR: {}", *e));
        }

        return e;
    }

    bool detect_controllers();
    bool is_any_action_down();
    void update_hmd_state();
    void update_action_states();
    void update_camera(); // if not in firstperson mode
    void update_camera_origin(); // every frame
    void update_audio_camera();
    void update_render_matrix();
    void restore_audio_camera(); // after wwise listener update
    void restore_camera(); // After rendering
    void set_lens_distortion(bool value);
    void disable_bad_effects();
    void fix_temporal_effects();

    // input functions
    // Purpose: "Emulate" OpenVR input to the game
    // By setting things like input flags based on controller state
    void openvr_input_to_re2_re3(REManagedObject* input_system);
    void openvr_input_to_re_engine(); // generic, can be used on any game

    // Sets overlay layer to return instantly
    // causes world-space gui elements to render properly
    Patch::Ptr m_overlay_draw_patch{};
    
    mutable std::recursive_mutex m_openvr_mtx{};
    mutable std::recursive_mutex m_wwise_mtx{};
    mutable std::recursive_mutex m_scene_update_mtx{};
    mutable std::shared_mutex m_gui_mtx{};
    mutable std::shared_mutex m_rotation_mtx{};

    vr::VRTextureBounds_t m_right_bounds{ 0.0f, 0.0f, 1.0f, 1.0f };
    vr::VRTextureBounds_t m_left_bounds{ 0.0f, 0.0f, 1.0f, 1.0f };

    glm::vec3 m_overlay_rotation{-1.550f, 0.0f, -1.330f};
    glm::vec4 m_overlay_position{0.0f, 0.06f, -0.07f, 1.0f};

    float m_nearz{ 0.1f };
    float m_farz{ 3000.0f };

    // [STEREO FOVEA] [0] = primary camera, [1..3] = its clones (multipass: [1] = right eye; quad view: the fovea /
    // the other eye's views, see view_of_camera)
    std::array<RECamera*, 4> m_multipass_cameras{};

    // [CPU 22.10.2026] The view matrix hook runs hundreds of times per frame and needs the primary camera, which is a
    // reflection call through the camera duplicator's hook. Looked up once per application entry instead.
    std::atomic<uint32_t> m_entry_serial{1};
    std::mutex m_view_cameras_mtx{};
    uint32_t m_view_cameras_serial{0};
    std::array<RECamera*, MAX_CAMERAS> m_view_cameras{};
    std::array<RECamera*, MAX_CAMERAS> get_cameras_for_view_hook();

    std::shared_ptr<VRRuntime> m_runtime{std::make_shared<VRRuntime>()}; // will point to the real runtime if it exists
    std::shared_ptr<runtimes::OpenVR> m_openvr{std::make_shared<runtimes::OpenVR>()};
    std::shared_ptr<runtimes::OpenXR> m_openxr{std::make_shared<runtimes::OpenXR>()};

    Vector4f m_standing_origin{ 0.0f, 1.5f, 0.0f, 0.0f };
    glm::quat m_rotation_offset{ glm::identity<glm::quat>() };
    glm::quat m_gui_rotation_offset{ glm::identity<glm::quat>() };

    std::vector<int32_t> m_controllers{};
    std::unordered_set<int32_t> m_controllers_set{};

    // Action set handles
    vr::VRActionSetHandle_t m_action_set{};
    vr::VRActiveActionSet_t m_active_action_set{};

    // Action handles
    vr::VRActionHandle_t m_action_trigger{ };
    vr::VRActionHandle_t m_action_grip{ };
    // [GRIP_THRESHOLD] Analog counterpart of m_action_grip, OpenXR only (see VR::is_action_active).
    vr::VRActionHandle_t m_action_grip_value{ };
    // [GRIP_FORCE] Index force sensor -- the input the OpenVR profile actually thresholds.
    vr::VRActionHandle_t m_action_grip_force{ };
    // Hysteresis state per hand: index 0 = left, 1 = right. mutable because is_action_active is const.
    mutable bool m_grip_value_state[2]{ false, false };
    // [GRIP_FORCE] Purely informational, for the readout in the main menu: last analog value seen
    // per hand and where it came from (0 = boolean fallback, 1 = squeeze/value, 2 = squeeze/force).
    mutable float m_grip_last_value[2]{ 0.0f, 0.0f };
    mutable int m_grip_last_source[2]{ 0, 0 };
    vr::VRActionHandle_t m_action_joystick{};
    vr::VRActionHandle_t m_action_joystick_click{};
    vr::VRActionHandle_t m_action_a_button{};
    vr::VRActionHandle_t m_action_b_button{};
    vr::VRActionHandle_t m_action_dpad_up{};
    vr::VRActionHandle_t m_action_dpad_right{};
    vr::VRActionHandle_t m_action_dpad_down{};
    vr::VRActionHandle_t m_action_dpad_left{};
    // [STEAM_FRAME 2026-09-28] Frame rechts B/Y = bisheriges linkes A/B.
    // Nur im Frame-Profil gebunden, sonst immer aus.
    vr::VRActionHandle_t m_action_frame_left_a{};
    vr::VRActionHandle_t m_action_frame_left_b{};
    vr::VRActionHandle_t m_action_frame_menu{};
    vr::VRActionHandle_t m_action_system_button{};
    vr::VRActionHandle_t m_action_weapon_dial{};
    vr::VRActionHandle_t m_action_re3_dodge{};
    vr::VRActionHandle_t m_action_re2_quickturn{};
    vr::VRActionHandle_t m_action_re2_firstperson_toggle{};
    vr::VRActionHandle_t m_action_re2_reset_view{};
    vr::VRActionHandle_t m_action_re2_change_ammo{};
    vr::VRActionHandle_t m_action_re2_toggle_flashlight{};
    vr::VRActionHandle_t m_action_minimap{};
    vr::VRActionHandle_t m_action_block{};
    vr::VRActionHandle_t m_action_haptic{};
    vr::VRActionHandle_t m_action_heal{};
    // [TRACKPAD 15.09.2026] Klick auf das Trackpad (Valve Index). OPTIONAL wie
    // GripValue/GripForce: Controller ohne Trackpad (Quest) binden die Aktion
    // nicht, das darf die VR-Initialisierung NIE abbrechen.
    vr::VRActionHandle_t m_action_touchpad_click{};
    // [TRACKPAD] Achse des Trackpads (vector2), ebenfalls optional.
    vr::VRActionHandle_t m_action_touchpad{};
    // [TRACKPAD-PRESS] Kraft am Trackpad (Index, OpenXR) -- optional.
    vr::VRActionHandle_t m_action_touchpad_force{};

    bool m_was_firstperson_toggle_down{false};
    bool m_was_flashlight_toggle_down{false};
    
    
    std::unordered_map<std::string, std::reference_wrapper<vr::VRActionHandle_t>> m_action_handles {
        { "/actions/default/in/Trigger", m_action_trigger },
        { "/actions/default/in/Grip", m_action_grip },
        { "/actions/default/in/GripValue", m_action_grip_value },
        { "/actions/default/in/GripForce", m_action_grip_force },
        { "/actions/default/in/TouchpadClick", m_action_touchpad_click },
        { "/actions/default/in/Touchpad", m_action_touchpad },
        { "/actions/default/in/TouchpadForce", m_action_touchpad_force },
        { "/actions/default/in/Joystick", m_action_joystick },
        { "/actions/default/in/JoystickClick", m_action_joystick_click },
        { "/actions/default/in/AButton", m_action_a_button },
        { "/actions/default/in/BButton", m_action_b_button },
        { "/actions/default/in/DPad_Up", m_action_dpad_up },
        { "/actions/default/in/DPad_Right", m_action_dpad_right },
        { "/actions/default/in/DPad_Down", m_action_dpad_down },
        { "/actions/default/in/DPad_Left", m_action_dpad_left },
        { "/actions/default/in/Frame_LeftA", m_action_frame_left_a },
        { "/actions/default/in/Frame_LeftB", m_action_frame_left_b },
        { "/actions/default/in/Frame_Menu", m_action_frame_menu },
        { "/actions/default/in/SystemButton", m_action_system_button },
        { "/actions/default/in/WeaponDial_Start", m_action_weapon_dial },
        { "/actions/default/in/RE3_Dodge", m_action_re3_dodge },
        { "/actions/default/in/RE2_Quickturn", m_action_re2_quickturn },
        { "/actions/default/in/RE2_FirstPerson_Toggle", m_action_re2_firstperson_toggle },
        { "/actions/default/in/RE2_Reset_View", m_action_re2_reset_view },
        { "/actions/default/in/RE2_Change_Ammo", m_action_re2_change_ammo },
        { "/actions/default/in/RE2_Toggle_Flashlight", m_action_re2_toggle_flashlight },
        { "/actions/default/in/MiniMap", m_action_minimap },
        { "/actions/default/in/Block", m_action_block },
        { "/actions/default/in/Heal", m_action_heal },

        // Out
        { "/actions/default/out/Haptic", m_action_haptic },
    };

    // Input sources
    vr::VRInputValueHandle_t m_left_joystick{};
    vr::VRInputValueHandle_t m_right_joystick{};

    // Input system history
    std::bitset<64> m_button_states_down{};
    std::bitset<64> m_button_states_on{};
    std::bitset<64> m_button_states_up{};
    std::chrono::steady_clock::time_point m_last_controller_update{};
    // [AUTO_RECENTER 2026-08-18] Einmaliges Recenter kurz nach JEDER Runtime-Initialisierung.
    // OpenXR braucht es zwingend (der Blick steht sonst schief), unter OpenVR schadet es nicht.
    // Ein Reinit (wants_reinitialize) laeuft durch dieselben initialize_*-Funktionen und macht
    // es damit automatisch wieder scharf.
    bool m_wants_auto_recenter{false};
    std::chrono::steady_clock::time_point m_auto_recenter_armed_at{};
    std::chrono::steady_clock::time_point m_last_interaction_display{};
    std::chrono::steady_clock::time_point m_last_crosshair_hide{};
    uint32_t m_backbuffer_inconsistency_start{};
    std::chrono::nanoseconds m_last_input_delay{};
    std::chrono::nanoseconds m_avg_input_delay{};

    HANDLE m_present_finished_event{CreateEvent(nullptr, TRUE, FALSE, nullptr)};

    Vector4f m_raw_projections[2]{};

    vrmod::D3D11Component m_d3d11{};
    vrmod::D3D12Component m_d3d12{};
    vrmod::OverlayComponent m_overlay_component{};
    vrmod::CameraDuplicator m_camera_duplicator{};

    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct MultiPass {
        std::array<d3d12::TextureContext, 2> eye_contexts{}; // For the SRV
        std::array<ComPtr<ID3D12Resource>, 2> eye_textures{};
        std::array<sdk::intrusive_ptr<sdk::renderer::Texture>, 2> native_res_copies{}; // used with TemporalUpscaler disabled
        std::array<uint32_t, 2> allocated_size{};
        uint32_t pass{0}; // eye of the scene layer being updated; [MONO PERIPHERY] CENTER_EYE for the shared wide view
        bool wide{false}; // [FOUR VIEWS fix185] ... and it is that eye's wide view (the frustum of both eyes)
    } m_multipass{};

    // [PROBE FIX 27.10.2026] the scene layer each clone rendered into (by clone index) and whether we switched it off
    std::array<sdk::renderer::layer::Scene*, MAX_CAMERAS - 1> m_clone_layers{};
    std::array<bool, MAX_CAMERAS - 1> m_clone_layer_off{};
    // [MONO PERIPHERY] union projection and frusta of this frame (recomputed once per frame)
    int m_union_frame{-1};
    Matrix4x4f m_union_projection{glm::identity<Matrix4x4f>()};
    // [LAYER TRACE] GUI projection requests per pass in the current frame (0 left, 1 right, 2 centre)
    std::array<std::atomic<uint32_t>, 3> m_gui_proj_calls{};
    

    Vector4f m_original_camera_position{ 0.0f, 0.0f, 0.0f, 0.0f };

    // [HEIGHT PROBE 12.11.2026]
    struct HeightProbe {
        bool valid{false};
        float hmd{}, standing{}, game_camera{}, camera_transform{};
        std::array<float, 4> views{};
        int view_count{0};
        bool has_player{false};
        bool has_head{false};
        float player{}, head{};
    };

    std::mutex m_height_probe_mutex{};
    HeightProbe m_height_probe{};
#if !REVR_RELEASE // [RELEASE SWITCH fix141]
    void sample_height_probe(const std::array<RECamera*, MAX_CAMERAS>& cameras);
#endif
    glm::quat m_original_camera_rotation{ glm::identity<glm::quat>() };

    Matrix4x4f m_original_camera_matrix{ glm::identity<Matrix4x4f>() };

    Vector4f m_original_audio_camera_position{ 0.0f, 0.0f, 0.0f, 0.0f };
    glm::quat m_original_audio_camera_rotation{ glm::identity<glm::quat>() };

    Matrix4x4f m_render_camera_matrix{ glm::identity<Matrix4x4f>() };

    sdk::helpers::NativeObject m_via_hid_gamepad{ "via.hid.GamePad" };

    // options
    int m_frame_count{};
    int m_render_frame_count{};
    int m_last_frame_count{-1};
    int m_left_eye_frame_count{0};
    int m_right_eye_frame_count{0};

    bool m_submitted{false};
    //bool m_disable_sharpening{true};

    bool m_needs_camera_restore{false};
    bool m_needs_audio_restore{false};
    bool m_in_render{false};
    bool m_in_lightshaft{false};
    bool m_positional_tracking{true};
    bool m_is_d3d12{false};
    bool m_backbuffer_inconsistency{false};
    bool m_init_finished{false};
    bool m_has_hw_scheduling{false}; // hardware accelerated GPU scheduling

    // on the backburner
    bool m_depth_aided_reprojection{false};

    // == 1 or == 0
    uint8_t m_left_eye_interval{0};
    uint8_t m_right_eye_interval{1};

    static std::string actions_json;
    static std::string binding_rift_json;
    static std::string bindings_oculus_touch_json;
    static std::string binding_vive;
    static std::string bindings_vive_controller;
    static std::string bindings_knuckles;
    static std::string bindings_frame_controller;   // [STEAM_FRAME 2026-09-28]

    const std::unordered_map<std::string, std::string> m_binding_files {
        { "actions.json", actions_json },
        { "binding_rift.json", binding_rift_json },
        { "bindings_oculus_touch.json", bindings_oculus_touch_json },
        { "binding_vive.json", binding_vive },
        { "bindings_vive_controller.json", bindings_vive_controller },
        { "bindings_knuckles.json", bindings_knuckles },
        { "bindings_frame.json", bindings_frame_controller }   // [STEAM_FRAME]
    };

    const ModKey::Ptr m_set_standing_key{ ModKey::create(generate_name("SetStandingOriginKey")) };
    const ModKey::Ptr m_recenter_view_key{ ModKey::create(generate_name("RecenterViewKey")) };
    const ModToggle::Ptr m_decoupled_pitch{ ModToggle::create(generate_name("DecoupledPitch_V2"), true) };
    // [ZOOM_STEREO 2026-08-14] Ob der Scope-Zoom die Off-Center-Terme der Projektion
    // mitskaliert. Die sind PRO AUGE verschieden (asymmetrisches HMD-Frustum), beim
    // Skalieren waechst der Versatz zwischen beiden Bildern also mit dem Zoomfaktor --
    // gemessen im Spiel: "je mehr Zoom, desto schlimmer", bis hin zum Schielen.
    // false (Default) = jedes Auge zoomt um SEINE Blickachse, die Bilder bleiben
    // fusionierbar. true = altes Verhalten, nur fuer den direkten Vergleich.
    const ModToggle::Ptr m_zoom_scales_eye_offset{ ModToggle::create(generate_name("ZoomScalesEyeOffset"), false) };
    // [ZOOM_DEPTH 2026-08-14] Beim Zoom den AUGENABSTAND mitverkleinern (IPD / Zoom).
    // Der Zoom vergroessert auch die Parallaxe zwischen den Augen, und daraus liest das
    // Gehirn die Entfernung: im Spiel gemessen "ausgezoomt wirkt der Scope-Mittelpunkt
    // weit weg, eingezoomt nah dran", und jede Zoomstufe braucht neues Einstellen der
    // Augen. Ein echtes Fernglas hat dafuer eine kleinere Basis. Mit dieser Kopplung
    // bleibt die wahrgenommene Tiefe ueber alle Zoomstufen gleich.
    const ModToggle::Ptr m_zoom_shrinks_ipd{ ModToggle::create(generate_name("ZoomShrinksIPD"), true) };
    // Zuletzt in apply_projection_tweaks errechneter Zoomfaktor -- auch der aus einem
    // gesetzten FOV, den man ohne die Projektion nicht kennt.
    mutable float m_last_zoom_factor{1.0f};
    // [AFW fix91 19.11.2026] AFW's values were here (ClearBeforeFramewarp, EnableUIFix, FramewarpDebug, IgnoreMotionThreshold,
    // Framewarp Mode); none of them was saved or had a menu entry
    const ModCombo::Ptr m_rendering_technique{ 
        ModCombo::create(generate_name("RenderingTechnique_V2"),
        {
            "Alternating/AFR", 
            "Two Frame Sequential", 
            "Single Frame Multipass",
            "(3: was AFW, gone)"
        }, 
#if TDB_VER < 69
        1 // Previous rendering technique
#else
        // ([AFW fix91 19.11.2026] the fourth name only keeps the stored values what they were: AFW itself is gone)
        2 // Single Frame Multipass
#endif
        )
    };
    // [SYNC_MODE_CFG 2026-09-30] Sync Mode in der Config: 1=Early, 2=Late, 3=Very Late.
    // [fix142 23.11.2026] Early in every game (RE4 had Late from fix132: the user found Early better)
    const ModInt32::Ptr m_sync_mode{ ModInt32::create(generate_name("SyncMode"), 1) };
    const ModToggle::Ptr m_user_mono{ ModToggle::create(generate_name("UserMonoRendering"), false) };   // [USER_MONO]
    void apply_sync_mode() {
        const auto stage = (VRRuntime::SynchronizeStage)std::clamp(m_sync_mode->value() - 1, 0, 2);
        m_openvr->custom_stage = stage;
        m_openxr->custom_stage = stage;
    }
    const ModToggle::Ptr m_use_custom_view_distance{ ModToggle::create(generate_name("UseCustomViewDistance"), false) };
    const ModToggle::Ptr m_hmd_oriented_audio{ ModToggle::create(generate_name("HMDOrientedAudio"), true) };
    const ModSlider::Ptr m_view_distance{ ModSlider::create(generate_name("CustomViewDistance"), 10.0f, 3000.0f, 500.0f) };
    // [NEAR CLIP 09.11.2026] smallest near clip plane of the VR cameras (m, 0 = the game's own). RE2 / RE3 first person:
    // with the head hidden (its bone scaled to zero) the hair is pulled into strands that end at the head, 1-4 cm from the
    // camera (dumps of 09.11.2026: a dark diagonal line in the lower half of every view); a near plane past them clips them.
#if defined(RE2) || defined(RE3)
    const ModSlider::Ptr m_near_clip_min{ ModSlider::create(generate_name("NearClipMin"), 0.0f, 0.2f, 0.05f) };
#else
    const ModSlider::Ptr m_near_clip_min{ ModSlider::create(generate_name("NearClipMin"), 0.0f, 0.2f, 0.0f) };
#endif
#if defined(RE4)
    // [CRAFT fix159] see craft_push_m (centimetres; the user's 28 cm of fix132)
    const ModSlider::Ptr m_craft_push_cm{ ModSlider::create(generate_name("CraftMenuItemFartherFromEyes"), 0.0f, 50.0f, 28.0f) };
#endif
#if !defined(RE4)
    // [MENU SIZE 11.11.2026] the VR menu panel's width (m) and its text size (right side: options and explanations);
    // RE4 sets both in its own menu editor
    const ModSlider::Ptr m_menu_panel_width{ ModSlider::create(generate_name("MenuPanelWidth"), 0.6f, 2.5f, 1.15f) };
    const ModSlider::Ptr m_menu_text_scale{ ModSlider::create(generate_name("MenuTextScale"), 0.6f, 2.0f, 0.9f) };
#if defined(RE7)
    // [MENU CANVAS 12.11.2026] the main menu on the flat canvas (VR.cpp update_menu_canvas)
    // [MENU HANG 14.11.2026] off by default: with it on the game's GPU hangs in the main menu after 1-9 minutes (DRED: the
    // game's own frame stops in a compute dispatch); in stereo the menu ran 24 minutes without it
    const ModToggle::Ptr m_menu_canvas{ ModToggle::create(generate_name("MainMenuCanvas"), false) };
    // [MOVIE CANVAS 14.11.2026] full-screen movies (the game's 2D VR movie request) on the canvas in 16:9, on its own
    const ModToggle::Ptr m_movie_canvas{ ModToggle::create(generate_name("MovieCanvas"), true) };
    // [MENU VIEW 14.11.2026] main menu in stereo: the view raised by this much (m) while the game camera is the menu's
    // (defaults: the user's values of 14.11.2026, cassette deck readable)
    const ModSlider::Ptr m_menu_view_height{ ModSlider::create(generate_name("MainMenuViewHeight"), -1.0f, 1.5f, 0.15f) };
    // and moved back (m, horizontally, away from where the game camera looks; negative moves forward)
    const ModSlider::Ptr m_menu_view_back{ ModSlider::create(generate_name("MainMenuViewBack"), -1.0f, 2.0f, 0.15f) };
    // [MENU SHEET 14.11.2026] the options: the game takes its camera 12 cm above the cassette label (the options sheet).
    // In stereo the view stays where it is at the deck (the scene keeps its size) and only the sheet - the label mesh and
    // the options GUI drawn on it - is brought up in front of the view, enlarged by this factor, at this distance from the
    // head, turned so it is seen as the game's close-up shows it (VR.cpp apply_menu_sheet; user 14.11.2026: "only the
    // sheet, not the whole scene")
    const ModToggle::Ptr m_menu_sheet{ ModToggle::create(generate_name("MainMenuOptionsSheet"), true) };
    const ModSlider::Ptr m_menu_sheet_size{ ModSlider::create(generate_name("MainMenuOptionsSheetSize"), 1.0f, 5.0f, 2.44f) };
    const ModSlider::Ptr m_menu_sheet_distance{ ModSlider::create(generate_name("MainMenuOptionsSheetDistance"), 0.2f, 1.2f, 0.45f) };
    // [MENU SHEET 14.11.2026 fix61] how far below eye level the sheet comes, straight ahead of the head (degrees)
    // [fix64] the guide line below the sheet while it is up (degrees lower; negative: higher)
    const ModSlider::Ptr m_menu_sheet_guide_down{ ModSlider::create(generate_name("MainMenuOptionsGuideLower"), -45.0f, 45.0f, -30.4f) };
    const ModSlider::Ptr m_menu_sheet_below{ ModSlider::create(generate_name("MainMenuOptionsSheetBelowEyes"), 0.0f, 45.0f, 13.65f) };

    float m_menu_closeup{0.0f};   // 0 = the deck's framing .. 1 = the options close-up (the game camera's way to the label)
    bool m_menu_camera_active{false};
    // the game camera's pose at the deck (recorded while it stands still there), held for the view during the options
    bool m_menu_deck_valid{false};
    Vector4f m_menu_deck_pos{};
    glm::quat m_menu_deck_rot{glm::identity<glm::quat>()};
    float m_menu_deck_label_dist{0.0f};
    Vector4f m_menu_prev_cam_pos{};
    bool m_menu_hold{false};
    // the options sheet: the label mesh's game object (found by name) and the options GUI's (seen when drawn)
    ::REGameObject* m_menu_label{nullptr};
    uint32_t m_menu_label_search_frame{0};
    uint32_t m_menu_label_searches{0};
    // set on the render thread (the GUI draws), read on the game thread
    std::atomic<::REGameObject*> m_menu_option_gui{nullptr};
    std::atomic<int64_t> m_menu_option_gui_seen_ns{0};
    // [MENU SHEET fix63] The label is a static mesh for the renderer (transform and draw flag ignored, fix59-62); while
    // the sheet is up its mesh is switched to dynamic and the label itself is moved.
    struct MenuSheetSaved {
        ::RETransform* transform{nullptr};
        Vector4f pos{};
        glm::quat rot{glm::identity<glm::quat>()};
        Vector4f local_scale{};
        Matrix4x4f world{glm::identity<Matrix4x4f>()};
    };
    MenuSheetSaved m_menu_sheet_saved{};    // the label's pose on the desk, saved when the move starts
    bool m_menu_sheet_applied{false};       // the label is moved (its pose to set back)
    bool m_menu_sheet_copy_wanted{false};   // the sheet is up: set by apply_menu_sheet, used by update_menu_sheet_objects
    // [fix63] the label's mesh switched from static to dynamic while the sheet is up, and its own flags to set back
    bool m_menu_sheet_label_static{false};
    bool m_menu_sheet_label_force_dyn{false};
    bool m_menu_sheet_label_enabled{true};
    bool m_menu_sheet_label_hidden{false};  // (switched to dynamic)
    ::REGameObject* m_menu_sheet_hidden_go{nullptr};
    ::REManagedObject* m_menu_sheet_hidden_mesh{nullptr};
    bool m_menu_sheet_methods_logged{false};
    bool m_menu_sheet_copy_logged{false};
    // the move for the options GUI's draws (render thread): set by apply_menu_sheet while the sheet is up
    std::mutex m_menu_sheet_gui_mtx{};
    bool m_menu_sheet_gui_valid{false};
    Matrix4x4f m_menu_sheet_gui_x{glm::identity<Matrix4x4f>()};
    Vector4f m_menu_sheet_label_up_pos{};   // where the label is moved to this frame, and where it lies
    Vector4f m_menu_sheet_label_down_pos{};
    // [fix64] per GUI element (render thread): its world matrix before the move and what was written, set back after the draw
    struct MenuSheetGuiEntry {
        Matrix4x4f original{};
        Matrix4x4f written{};
        bool pending{false};
    };
    std::unordered_map<REComponent*, MenuSheetGuiEntry> m_menu_sheet_gui_entries{};
    std::atomic<bool> m_menu_sheet_up_for_gui{false};
    Vector3f m_menu_sheet_heading{};      // the sheet's horizontal direction from the head (under m_menu_sheet_gui_mtx)
    Vector4f m_menu_sheet_eye{};
    Vector4f m_menu_sheet_head_fwd{};
    bool m_menu_sheet_engaged{false};
    uint32_t m_menu_sheet_log_lines{0};
    bool m_menu_sheet_logged_full{false};
    std::atomic<bool> m_menu_sheet_logged_gui{false};
    std::atomic<bool> m_menu_sheet_gui_tree_logged{false};
    // the game camera's framings in the main menu, logged when they change (for the booklet's close-up)
    Vector4f m_menu_framing_pos{};
    glm::quat m_menu_framing_rot{glm::identity<glm::quat>()};
    float m_menu_framing_fov{-1.0f};
    uint32_t m_menu_framing_lines{0};
    const ModSlider::Ptr m_menu_canvas_width{ ModSlider::create(generate_name("MainMenuCanvasWidth"), 0.5f, 6.0f, 2.445f) };
    const ModSlider::Ptr m_menu_canvas_distance{ ModSlider::create(generate_name("MainMenuCanvasDistance"), 0.5f, 6.0f, 2.055f) };
    // [CANVAS ASPECT 12.11.2026] the screen's width / height, 0 = automatic (the game camera's projection)
    const ModSlider::Ptr m_menu_canvas_aspect{ ModSlider::create(generate_name("MainMenuCanvasAspect"), 0.0f, 2.5f, 0.0f) };
    float m_menu_canvas_logged_aspect{-1.0f};
    bool m_menu_canvas_on{false};
    // [GAME VR MENUS 12.11.2026] experimental: app.VrGui.is3DVrMode() answers true, the game places its menus as in its
    // PlayStation VR mode (VR.cpp update_game_vr_menus)
    const ModToggle::Ptr m_game_vr_menus{ ModToggle::create(generate_name("GameVrMenus"), false) };
    bool m_game_vr_menus_hooked{false};
    static inline std::atomic<bool> s_game_vr_menus_active{false};
    // [MOVIE CANVAS 14.11.2026] the game's standing 2D VR requests (app.vr.VrSystemService.Request2DVRTypeEnum flags)
    static inline std::atomic<uint32_t> s_2dvr_requests{0};
    bool m_2dvr_hooked{false};
#endif
    // [MENU COMBO 11.11.2026] left trigger + left B (triangle on PS VR2 Sense) opens / closes the menu, as in RE4
    bool m_menu_combo_was{false};
#endif
    const ModSlider::Ptr m_motion_controls_inactivity_timer{ ModSlider::create(generate_name("MotionControlsInactivityTimer"), 30.0f, 100.0f, 30.0f) };
    const ModSlider::Ptr m_joystick_deadzone{ ModSlider::create(generate_name("JoystickDeadzone"), 0.01f, 0.9f, 0.15f) };
    // [GRIP_THRESHOLD] OpenXR only. Defaults match the OpenVR Index profile (Bindings.cpp): press at
    // 0.3, release at 0.25. Toggle off to go back to the runtime's own thresholding.
    const ModToggle::Ptr m_grip_use_analog{ ModToggle::create(generate_name("GripUseAnalogThreshold"), true) };
    // [GRIP_FORCE] Off = ignore the force sensor and threshold squeeze/value again (old behaviour).
    const ModToggle::Ptr m_grip_prefer_force{ ModToggle::create(generate_name("GripPreferForceSensor"), true) };
    const ModSlider::Ptr m_grip_activate_threshold{ ModSlider::create(generate_name("GripActivateThreshold"), 0.05f, 0.95f, 0.30f) };
    const ModSlider::Ptr m_grip_deactivate_threshold{ ModSlider::create(generate_name("GripDeactivateThreshold"), 0.05f, 0.95f, 0.25f) };
    const ModSlider::Ptr m_ui_scale_option{ ModSlider::create(generate_name("2DUIScale"), 1.0f, 100.0f, 12.0f) };
    const ModSlider::Ptr m_ui_distance_option{ ModSlider::create(generate_name("2DUIDistance"), 0.01f, 100.0f, 1.0f) };
    const ModSlider::Ptr m_world_ui_scale_option{ ModSlider::create(generate_name("WorldSpaceUIScale"), 1.0f, 100.0f, 15.0f) };
    // [DEFAULT 12.09.2026] 0.5 statt 1.0 -- Neueinsteiger ohne Config starten mit der
    // halben Runtime-Aufloesung, damit das Spiel erstmal fluessig laeuft.
    const ModSlider::Ptr m_resolution_scale{ ModSlider::create(generate_name("OpenXRResolutionScale"), 0.1f, 5.0f, 0.5f) };
    // [POINTER_PITCH 2026-08-15] Neigung des Menue-Zeigestrahls, in GRAD um die eigene X-Achse
    // des rechten Controllers. Grund: gezeigt wird mit der GRIFF-Pose ("/user/hand/*/input/grip/pose"
    // bzw. der rohen OpenVR-Controller-Pose) -- deren -Z ist die Achse des Griffs, nicht die
    // Zeigerichtung des Zeigefingers. Der Strahl tritt dadurch zu hoch aus (gefuehlt am Daumen),
    // man muss den Controller nach unten kippen. Eine Aim-Pose ist hier nicht gebunden, in OpenVR
    // gibt es sie gar nicht -- deshalb ein fester Winkelausgleich statt einer zweiten Pose.
    // Negativ = Strahl nach UNTEN (das ist die Korrekturrichtung), 0 = altes Verhalten.
    // BEWUSST OHNE UI (wie DLSSPreset): eingestellt wird ueber VR_OverlayPointerPitch in
    // re2_fw_config.txt bei beendetem Spiel, im fertigen Menue soll kein Regler stehen.
    const ModSlider::Ptr m_overlay_pointer_pitch{ ModSlider::create(generate_name("OverlayPointerPitch"), -60.0f, 60.0f, -35.0f) };

    const ModToggle::Ptr m_force_fps_settings{ ModToggle::create(generate_name("ForceFPS"), true) };

#if TDB_VER < 69
    const ModToggle::Ptr m_force_aa_settings{ ModToggle::create(generate_name("ForceAntiAliasing"), true) };
#else
    // On new versions, since we're using the new rendering technique, we don't need to turn AA off
#if defined(RE4) || defined(RE7) || defined(RE2)
    // [fix143 23.11.2026] RE7: on by default (the user's configuration); [fix144] RE2 and RE4 too
    const ModToggle::Ptr m_force_aa_settings{ ModToggle::create(generate_name("ForceAntiAliasing_V2"), true) };
#else
    const ModToggle::Ptr m_force_aa_settings{ ModToggle::create(generate_name("ForceAntiAliasing_V2"), false) };
#endif
#endif

    // [FXAA 12.11.2026] the game's anti-aliasing off in every view (FXAA always, SMAA / TAA while the mod's upscaler runs)
    // and the via.render.FXAA components of the cameras (RE2, RE7, RE4)
    const ModToggle::Ptr m_force_fxaa_off{ ModToggle::create(generate_name("ForceDisableGameAA"), true) };
    // [WINDOW MODE fix103 20.11.2026] the game's window taken out of full screen (GAME OPTIONS 12.11.2026, made for RE7: its
    // window resized in a loop in full screen). It ran in every game: RE4 with the game's option on full screen, which the
    // release build before the RE2 port left alone, got a window instead (log of 20.11.2026: "window mode set to windowed
    // (was 1)", one more resize of the swap chain a minute after the start). Off in RE4 by default: as that build.
#if defined(RE4)
    const ModToggle::Ptr m_force_windowed{ ModToggle::create(generate_name("ForceWindowed"), false) };
#else
    const ModToggle::Ptr m_force_windowed{ ModToggle::create(generate_name("ForceWindowed"), true) };
#endif

    const ModToggle::Ptr m_force_motionblur_settings{ ModToggle::create(generate_name("ForceMotionBlur"), true) };
    const ModToggle::Ptr m_force_vsync_settings{ ModToggle::create(generate_name("ForceVSync"), true) };
    const ModToggle::Ptr m_force_lensdistortion_settings{ ModToggle::create(generate_name("ForceLensDistortion"), true) };
    const ModToggle::Ptr m_force_volumetrics_settings{ ModToggle::create(generate_name("ForceVolumetrics"), true) };
    const ModToggle::Ptr m_force_lensflares_settings{ ModToggle::create(generate_name("ForceLensFlares"), true) };
    const ModToggle::Ptr m_force_dynamic_shadows_settings{ ModToggle::create(generate_name("ForceDynamicShadows"), true) };
    std::atomic<int> m_dynamic_shadow_override{-1}; // [ENGINE SHADOWS 30.10.2026] see set_dynamic_shadow_override

#if TDB_VER < 73
    const ModToggle::Ptr m_allow_engine_overlays{ ModToggle::create(generate_name("AllowEngineOverlays_V2"), true) };
#else
    const ModToggle::Ptr m_allow_engine_overlays{ ModToggle::create(generate_name("AllowEngineOverlays_V2"), false) };
#endif

    const ModToggle::Ptr m_desktop_fix{ ModToggle::create(generate_name("DesktopRecordingFix"),
#if defined(RE4) || defined(RE7) || defined(RE2)
        false // [RELEASE fix132 23.11.2026] the user's default for RE4; [fix143] and for RE7; [fix144] and for RE2
#else
        true
#endif
    ) };
    const ModToggle::Ptr m_desktop_fix_skip_present{ ModToggle::create(generate_name("DesktopRecordingFixSkipPresent"), true) };

#if TDB_VER >= 73
    const ModToggle::Ptr m_enable_asynchronous_rendering{ ModToggle::create(generate_name("AsyncRendering_V3"), false) };
#else
    const ModToggle::Ptr m_enable_asynchronous_rendering{ ModToggle::create(generate_name("AsyncRendering_V3"), true) };
#endif

    bool m_disable_projection_matrix_override{ false };
    bool m_disable_gui_camera_projection_matrix_override{ false };
    bool m_disable_gui_element_override{ false };
    bool m_disable_view_matrix_override{false};
    bool m_disable_backbuffer_size_override{false};
    bool m_disable_temporal_fix{false};
    bool m_disable_post_effect_fix{false};

    bool m_mono_rendering{false};
    uint32_t m_mono_rendering_eye{0}; // 0 = left, 1 = right
    bool m_mono_projection{false};    // also force the chosen eye's projection (breaks fusion)

    bool m_flatscreen_overlay{false};          // show the frame as a flat quad instead of stereo
    float m_flatscreen_overlay_width{2.5f};    // meters
    float m_flatscreen_overlay_distance{2.0f}; // meters in front of the head
    float m_flatscreen_overlay_aspect{0.0f};   // [CANVAS ASPECT 12.11.2026] 0 = as the texture
    std::atomic<bool> m_flatscreen_reanchor{false}; // [CANVAS_RECENTER]

    bool m_vr_suspended{false};                // park every engine override, see is_vr_suspended()
    bool m_map_face_glue{false};               // RE4 map layers head-locked, see is_map_face_glue()
    float m_map_glue_distance{1.5f};           // meters in front of the head while glued
    float m_map_glue_layer_gap{0.002f};        // per-layer stagger, see get_map_glue_layer_gap()
    std::atomic<bool> m_hide_feedback_fx{true}; // [GOLD-FX] s. set_hide_feedback_fx()
    std::atomic<bool> m_map_aspect_active{false}; // [MAP-ASPECT] Karte offen
    std::atomic<bool> m_map_aspect_fix{true};     // [MAP-ASPECT] Option an
    // Liste der gepinnten GUIs, siehe is_glue_gui(). Wird beim ersten Zugriff mit den
    // Karten-GUIs vorbelegt; ein bewusstes clear_glue_guis() bleibt leer.
    std::unordered_map<uint32_t, int> m_glue_guis{};
    bool m_glue_guis_initialized{false};
    std::mutex m_glue_guis_mutex{};

    int32_t m_blank_eye{-1};          // -1 = off, 0 = left, 1 = right
    bool m_pose_freeze{false};        // [POSE_FREEZE] HMD-Rotation eingefroren (Scope)
    int32_t m_pose_freeze_submit{2};  // 0 = keine Angabe, 1 = eingefrorene, 2 = frische Pose
    glm::quat m_frozen_hmd_rotation{glm::identity<glm::quat>()};
    Vector4f m_frozen_hmd_position{};
    float m_image_shift_x{0.0f};      // fractions of the image, applied at submit
    float m_image_shift_y{0.0f};
    float m_projection_zoom{1.0f};    // 1 = off
    float m_projection_fov{0.0f};     // 0 = off, else vertical FOV in degrees (wins over zoom)
    float m_projection_shift_x{0.0f};
    float m_projection_shift_y{0.0f};

    Matrix4x4f apply_projection_tweaks(Matrix4x4f proj) const;
    // [ZOOM_DEPTH] Augenversatz durch den Zoomfaktor teilen, siehe m_zoom_shrinks_ipd.
    Matrix4x4f apply_zoom_eye_offset(Matrix4x4f eye) const;

    ValueList m_options{
        *m_set_standing_key,
        *m_recenter_view_key,
        *m_decoupled_pitch,
        *m_zoom_scales_eye_offset,
        *m_zoom_shrinks_ipd,
        *m_rendering_technique,
        *m_sync_mode,
        *m_use_custom_view_distance,
        *m_hmd_oriented_audio,
        *m_view_distance,
        *m_near_clip_min,
#if defined(RE4)
        *m_craft_push_cm,
#endif
#if !defined(RE4)
        *m_menu_panel_width,
        *m_menu_text_scale,
#if defined(RE7)
        *m_menu_canvas,
        *m_movie_canvas,
        *m_menu_view_height,
        *m_menu_view_back,
        *m_menu_sheet,
        *m_menu_sheet_size,
        *m_menu_sheet_distance,
        *m_menu_sheet_below,
        *m_menu_sheet_guide_down,
        *m_game_vr_menus,
        *m_menu_canvas_width,
        *m_menu_canvas_distance,
        *m_menu_canvas_aspect,
#endif
#endif
        *m_motion_controls_inactivity_timer,
        *m_joystick_deadzone,
        *m_grip_use_analog,
        *m_grip_prefer_force,
        *m_grip_activate_threshold,
        *m_grip_deactivate_threshold,
        *m_force_fps_settings,
        *m_force_aa_settings,
        *m_force_fxaa_off,
        *m_force_windowed,
        *m_force_motionblur_settings,
        *m_force_vsync_settings,
        *m_force_lensdistortion_settings,
        *m_force_volumetrics_settings,
        *m_force_lensflares_settings,
        *m_force_dynamic_shadows_settings,
        *m_ui_scale_option,
        *m_ui_distance_option,
        *m_world_ui_scale_option,
        *m_allow_engine_overlays,
        *m_resolution_scale,
        *m_user_mono,
        *m_overlay_pointer_pitch,
        *m_desktop_fix,
        *m_desktop_fix_skip_present,
        *m_enable_asynchronous_rendering
    };

    bool m_use_rotation{true};

    friend class vrmod::D3D11Component;
    friend class vrmod::D3D12Component;
    friend class vrmod::OverlayComponent;
};
