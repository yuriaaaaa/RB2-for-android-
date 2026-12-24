// Raging Blast 2 for Windows: the settings launcher shown before the game starts, and the
// Start + Back "Quit the game?" prompt in game.
//
// The launcher is an ImGui dialog drawn through the SDK's own presenter (ReXApp's
// OnFinalizePaths hook holds the runtime back until Play is chosen). It reads and writes
// rb2.toml next to the exe line by line, so the comments in the file stay. Controllers are
// read with XInput directly (the SDK's input system doesn't exist yet at this point); the
// keyboard, mouse and touch screen work too.
#pragma once
#ifdef _WIN32

#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/window.h>
#include <rex/ui/windowed_app_context.h>

#pragma comment(lib, "xinput.lib")

namespace rb2_win {

// ---------------------------------------------------------------------------
// rb2.toml, edited in place (comments and unknown keys are kept)
// ---------------------------------------------------------------------------
class TomlFile {
 public:
  explicit TomlFile(std::filesystem::path path) : path_(std::move(path)) {
    std::ifstream in(path_);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines_.push_back(line);
    }
  }

  // Raw TOML value text for key ("true", "2", "\"pad1\""), or fallback.
  std::string Get(const std::string& key, const std::string& fallback) const {
    for (const auto& l : lines_) {
      std::string k, v;
      if (Split(l, k, v) && k == key) return v;
    }
    return fallback;
  }

  void Set(const std::string& key, const std::string& value) {
    for (auto& l : lines_) {
      std::string k, v;
      if (Split(l, k, v) && k == key) {
        l = key + " = " + value;
        return;
      }
    }
    lines_.push_back(key + " = " + value);
  }

  bool Save() const {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    for (const auto& l : lines_) out << l << "\r\n";
    return bool(out);
  }

 private:
  static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
  }
  static bool Split(const std::string& line, std::string& key, std::string& value) {
    std::string t = Trim(line);
    if (t.empty() || t[0] == '#' || t[0] == '[') return false;
    size_t eq = t.find('=');
    if (eq == std::string::npos) return false;
    key = Trim(t.substr(0, eq));
    value = Trim(t.substr(eq + 1));
    // Drop a trailing comment after a bare value (not inside a string).
    if (!value.empty() && value[0] != '"') {
      size_t hash = value.find('#');
      if (hash != std::string::npos) value = Trim(value.substr(0, hash));
    }
    return !key.empty();
  }

  std::filesystem::path path_;
  std::vector<std::string> lines_;
};

// ---------------------------------------------------------------------------
// Controller: XInput, any of the four slots, with edge detection and repeat
// ---------------------------------------------------------------------------
struct PadInput {
  uint16_t held = 0, pressed = 0;
  std::chrono::steady_clock::time_point repeat_at{};

  void Poll() {
    uint16_t now = 0;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
      XINPUT_STATE s{};
      if (XInputGetState(i, &s) != ERROR_SUCCESS) continue;
      now |= s.Gamepad.wButtons;
      // Left stick as a d-pad.
      if (s.Gamepad.sThumbLY > 16000) now |= XINPUT_GAMEPAD_DPAD_UP;
      if (s.Gamepad.sThumbLY < -16000) now |= XINPUT_GAMEPAD_DPAD_DOWN;
      if (s.Gamepad.sThumbLX < -16000) now |= XINPUT_GAMEPAD_DPAD_LEFT;
      if (s.Gamepad.sThumbLX > 16000) now |= XINPUT_GAMEPAD_DPAD_RIGHT;
    }
    pressed = uint16_t(now & ~held);
    // Auto-repeat the d-pad while held.
    const uint16_t dirs = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                          XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT;
    auto t = std::chrono::steady_clock::now();
    if (pressed & dirs) {
      repeat_at = t + std::chrono::milliseconds(350);
    } else if ((now & dirs) && t >= repeat_at) {
      pressed |= uint16_t(now & dirs);
      repeat_at = t + std::chrono::milliseconds(110);
    }
    held = now;
  }
  bool Pressed(uint16_t b) const { return (pressed & b) != 0; }
};

inline bool KeyPressed(ImGuiKey k) { return ImGui::IsKeyPressed(k, true); }

// ---------------------------------------------------------------------------
// Settings rows
// ---------------------------------------------------------------------------
struct Choice {
  const char* label;
  const char* value;  // TOML value text
};

struct Row {
  const char* section;  // printed above the row when it changes
  const char* label;
  const char* hint;
  std::vector<std::string> keys;              // keys this row writes
  std::vector<Choice> choices;                // one value per choice (first key)
  std::function<void(TomlFile&, int)> write;  // custom writer (optional)
  std::function<int(const TomlFile&)> read;   // custom reader (optional)
  bool needs_restart = false;                 // window/renderer setting
  int index = 0;
};

inline std::vector<Choice> OnOff() { return {{"Off", "false"}, {"On", "true"}}; }

inline std::vector<Row> MakeRows() {
  std::vector<Row> rows;
  auto simple = [&](const char* section, const char* label, const char* key,
                    std::vector<Choice> choices, const char* hint, bool restart = false) {
    Row r;
    r.section = section;
    r.label = label;
    r.hint = hint;
    r.keys = {key};
    r.choices = std::move(choices);
    r.needs_restart = restart;
    rows.push_back(std::move(r));
  };
  simple("Screen", "Fullscreen", "fullscreen", OnOff(), "Off = a window you can move and resize.",
         true);
  simple("Screen", "Resolution", "resolution_scale",
         {{"720p (Xbox 360)", "1"}, {"1440p", "2"}, {"4K", "3"}},
         "Sharper picture at higher settings; uses more of the GPU.", true);
  simple("Screen", "Renderer", "graphics_backend", {{"Vulkan", "\"vulkan\""}, {"D3D12", "\"d3d12\""}},
         "Vulkan is the tested one; D3D12 is there if Vulkan misbehaves.", true);

  {
    Row r;
    r.section = "Players";
    r.label = "Controllers";
    r.hint = "1 player: every pad controls player 1. 2 players: pad 1 is P1, pad 2 is P2.";
    r.keys = {"input_merge_controllers", "input_player1", "input_player2"};
    r.choices = {{"1 player (all pads)", ""}, {"2 players", ""}};
    r.read = [](const TomlFile& t) { return t.Get("input_merge_controllers", "true") == "false" ? 1 : 0; };
    r.write = [](TomlFile& t, int i) {
      t.Set("input_merge_controllers", i ? "false" : "true");
      t.Set("input_player1", i ? "\"pad1\"" : "\"auto\"");
      t.Set("input_player2", i ? "\"pad2\"" : "\"auto\"");
    };
    rows.push_back(std::move(r));
  }

  simple("Effects", "ReShade", "reshade_enabled", OnOff(),
         "Effects from the reshade folder next to the game (see README.txt).");
  return rows;
}

// ---------------------------------------------------------------------------
// The launcher dialog
// ---------------------------------------------------------------------------
class LauncherDialog : public rex::ui::ImGuiDialog {
 public:
  // on_play(restart): the settings are saved; restart = a window/renderer setting changed.
  LauncherDialog(rex::ui::ImGuiDrawer* drawer, std::filesystem::path config,
                 std::function<void(bool)> on_play, std::function<void()> on_quit)
      : ImGuiDialog(drawer),
        config_(std::move(config)),
        toml_(config_),
        rows_(MakeRows()),
        on_play_(std::move(on_play)),
        on_quit_(std::move(on_quit)) {
    for (auto& r : rows_) {
      r.index = 0;
      if (r.read) {
        r.index = r.read(toml_);
      } else {
        std::string v = toml_.Get(r.keys[0], r.choices[0].value);
        for (size_t i = 0; i < r.choices.size(); ++i) {
          if (v == r.choices[i].value) r.index = int(i);
        }
      }
      initial_.push_back(r.index);
    }
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    pad_.Poll();
    const int n_rows = int(rows_.size());
    const int n_items = n_rows + 2;  // + Play, Quit
    if (pad_.Pressed(XINPUT_GAMEPAD_DPAD_DOWN) || KeyPressed(ImGuiKey_DownArrow)) {
      sel_ = (sel_ + 1) % n_items;
      scroll_to_sel_ = true;
    }
    if (pad_.Pressed(XINPUT_GAMEPAD_DPAD_UP) || KeyPressed(ImGuiKey_UpArrow)) {
      sel_ = (sel_ + n_items - 1) % n_items;
      scroll_to_sel_ = true;
    }
    int delta = 0;
    if (pad_.Pressed(XINPUT_GAMEPAD_DPAD_RIGHT) || KeyPressed(ImGuiKey_RightArrow)) delta = 1;
    if (pad_.Pressed(XINPUT_GAMEPAD_DPAD_LEFT) || KeyPressed(ImGuiKey_LeftArrow)) delta = -1;
    bool activate = pad_.Pressed(XINPUT_GAMEPAD_A) || KeyPressed(ImGuiKey_Enter) ||
                    KeyPressed(ImGuiKey_KeypadEnter) || KeyPressed(ImGuiKey_Space);
    if (pad_.Pressed(XINPUT_GAMEPAD_START)) {
      Play();
      return;
    }
    if (sel_ < n_rows) {
      if (activate) delta = 1;
      if (delta) Cycle(rows_[sel_], delta);
    } else if (activate) {
      if (sel_ == n_rows) {
        Play();
      } else {
        Quit();
      }
      return;
    }

    // Full-screen window.
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.07f, 0.05f, 0.03f, 1.0f));
    ImGui::Begin("##rb2_launcher", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const float scale = std::max(1.0f, io.DisplaySize.y / 540.0f);
    ImGui::SetWindowFontScale(scale);
    const float width = io.DisplaySize.x;
    const float col1 = width * 0.08f, col2 = width * 0.45f;

    ImGui::SetCursorPosX(col1);
    ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.15f, 1.0f), "DRAGON BALL: RAGING BLAST 2");
    ImGui::SameLine();
    ImGui::TextDisabled("  Windows %s", kVersion);
    ImGui::Spacing();

    ImGui::BeginChild("##rows", ImVec2(0, io.DisplaySize.y - ImGui::GetTextLineHeightWithSpacing() * 7),
                      false, ImGuiWindowFlags_NoScrollbar);
    // The font scale belongs to one window; the rows are a child window of their own.
    ImGui::SetWindowFontScale(scale);
    const char* section = nullptr;
    for (int i = 0; i < n_rows; ++i) {
      Row& r = rows_[i];
      if (!section || std::string(section) != r.section) {
        section = r.section;
        ImGui::Spacing();
        ImGui::SetCursorPosX(col1);
        ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "%s", r.section);
      }
      ImGui::PushID(i);
      const bool selected = sel_ == i;
      ImGui::SetCursorPosX(col1);
      if (ImGui::Selectable("##row", selected, 0, ImVec2(width * 0.84f, 0))) {
        if (sel_ == i) Cycle(r, 1);
        sel_ = i;
      }
      if (selected && scroll_to_sel_) {
        ImGui::SetScrollHereY(0.5f);
        scroll_to_sel_ = false;
      }
      ImGui::SameLine(col1 + 12 * scale);
      ImGui::Text("%s", r.label);
      ImGui::SameLine(col2);
      bool changed = r.index != initial_[i];
      ImGui::TextColored(selected ? ImVec4(1, 1, 1, 1) : ImVec4(0.8f, 0.8f, 0.8f, 1),
                         selected ? "<  %s  >%s" : "   %s   %s", r.choices[r.index].label,
                         changed && r.needs_restart ? "   (restarts the window)" : "");
      ImGui::PopID();
    }
    ImGui::EndChild();

    // Hint for the selected row.
    ImGui::Separator();
    ImGui::SetCursorPosX(col1);
    if (sel_ < n_rows) {
      ImGui::TextWrapped("%s", rows_[sel_].hint);
    } else {
      ImGui::TextDisabled(" ");
    }
    ImGui::Spacing();

    // Play / Quit.
    ImGui::SetCursorPosX(col1);
    auto button = [&](int item, const char* label) {
      const bool selected = sel_ == item;
      if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.42f, 0.05f, 1.0f));
      bool clicked = ImGui::Button(label, ImVec2(width * 0.2f, 0));
      if (selected) ImGui::PopStyleColor();
      return clicked;
    };
    if (button(n_rows, "Play")) {
      ImGui::End();
      ImGui::PopStyleColor();
      Play();
      return;
    }
    ImGui::SameLine();
    if (button(n_rows + 1, "Quit")) {
      ImGui::End();
      ImGui::PopStyleColor();
      Quit();
      return;
    }
    ImGui::SameLine(col1 + width * 0.45f);
    ImGui::TextDisabled("D-pad: choose   A: change   Start: Play");

    ImGui::End();
    ImGui::PopStyleColor();
  }

 private:
  static constexpr const char* kVersion = "0.1.0";

  void Cycle(Row& r, int delta) {
    int n = int(r.choices.size());
    r.index = (r.index + delta + n) % n;
  }

  void Save(bool& restart) {
    restart = false;
    for (size_t i = 0; i < rows_.size(); ++i) {
      Row& r = rows_[i];
      if (r.write) {
        r.write(toml_, r.index);
      } else {
        toml_.Set(r.keys[0], r.choices[r.index].value);
      }
      if (r.index != initial_[i] && r.needs_restart) restart = true;
    }
    if (!toml_.Save()) {
      REXLOG_ERROR("Launcher: couldn't save {}", config_.string());
    }
    // Live values for what the runtime reads when it starts (players, ReShade...).
    for (const auto& r : rows_) {
      for (const auto& key : r.keys) {
        std::string v = toml_.Get(key, "");
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
        if (!v.empty() || key.rfind("input_player", 0) == 0) rex::cvar::SetFlagByName(key, v);
      }
    }
  }

  void Play() {
    if (done_) return;
    done_ = true;
    bool restart = false;
    Save(restart);
    auto cb = on_play_;
    Close();
    cb(restart);
  }

  void Quit() {
    if (done_) return;
    done_ = true;
    auto cb = on_quit_;
    Close();
    cb();
  }

  std::filesystem::path config_;
  TomlFile toml_;
  std::vector<Row> rows_;
  std::vector<int> initial_;
  std::function<void(bool)> on_play_;
  std::function<void()> on_quit_;
  PadInput pad_;
  int sel_ = 0;
  bool scroll_to_sel_ = false;
  bool done_ = false;
};

// ---------------------------------------------------------------------------
// "Quit the game?" (Start + Back held together in game)
// ---------------------------------------------------------------------------
class QuitDialog : public rex::ui::ImGuiDialog {
 public:
  QuitDialog(rex::ui::ImGuiDrawer* drawer, rex::input::InputSystem* input,
             std::function<void()> on_exit, std::function<void()> on_closed)
      : ImGuiDialog(drawer), input_(input), on_exit_(std::move(on_exit)),
        on_closed_(std::move(on_closed)) {
    if (input_) input_->AddUIInputBlocker();
    pad_.Poll();  // the Start + Back that opened us counts as already held
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    pad_.Poll();
    if (pad_.Pressed(XINPUT_GAMEPAD_DPAD_LEFT) || pad_.Pressed(XINPUT_GAMEPAD_DPAD_RIGHT) ||
        KeyPressed(ImGuiKey_LeftArrow) || KeyPressed(ImGuiKey_RightArrow)) {
      sel_ ^= 1;
    }
    if (pad_.Pressed(XINPUT_GAMEPAD_B) || KeyPressed(ImGuiKey_Escape)) {
      Finish(false);
      return;
    }
    if (pad_.Pressed(XINPUT_GAMEPAD_A) || KeyPressed(ImGuiKey_Enter)) {
      Finish(sel_ == 0);
      return;
    }

    const float scale = std::max(1.0f, io.DisplaySize.y / 540.0f);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("##rb2_quit", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::SetWindowFontScale(scale);
    ImGui::Text("Quit the game?");
    ImGui::Spacing();
    auto button = [&](int item, const char* label) {
      const bool selected = sel_ == item;
      if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.42f, 0.05f, 1.0f));
      bool clicked = ImGui::Button(label, ImVec2(110 * scale, 0));
      if (selected) ImGui::PopStyleColor();
      return clicked;
    };
    bool exit = button(0, "Exit");
    ImGui::SameLine();
    bool cont = button(1, "Continue");
    ImGui::End();
    if (exit) Finish(true);
    else if (cont) Finish(false);
  }

 private:
  void Finish(bool exit) {
    if (done_) return;
    done_ = true;
    if (input_) input_->RemoveUIInputBlocker();
    auto on_exit = on_exit_;
    auto on_closed = on_closed_;
    Close();
    on_closed();
    if (exit) on_exit();
  }

  rex::input::InputSystem* input_;
  std::function<void()> on_exit_, on_closed_;
  PadInput pad_;
  int sel_ = 1;  // Continue first, so a stray A press doesn't quit
  bool done_ = false;
};

// Watches every XInput pad for Start + Back held together and asks the UI thread to open the
// prompt. A background thread, so it works whatever the game is doing.
class QuitWatcher {
 public:
  explicit QuitWatcher(std::function<void()> open) : open_(std::move(open)) {
    thread_ = std::thread([this] { Loop(); });
  }
  ~QuitWatcher() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
  }
  void SetOpen(bool open) { dialog_open_ = open; }

 private:
  void Loop() {
    auto held_since = std::chrono::steady_clock::time_point{};
    bool fired = false;
    while (!stop_) {
      bool combo = false;
      for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE s{};
        if (XInputGetState(i, &s) != ERROR_SUCCESS) continue;
        const WORD b = s.Gamepad.wButtons;
        if ((b & XINPUT_GAMEPAD_START) && (b & XINPUT_GAMEPAD_BACK)) combo = true;
      }
      auto now = std::chrono::steady_clock::now();
      if (!combo) {
        held_since = {};
        fired = false;
      } else if (held_since == std::chrono::steady_clock::time_point{}) {
        held_since = now;
      } else if (!fired && !dialog_open_ && now - held_since > std::chrono::milliseconds(150)) {
        fired = true;
        dialog_open_ = true;
        open_();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
  }

  std::function<void()> open_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> dialog_open_{false};
};

// Starts this exe again with the same arguments (after a window/renderer setting changed),
// skipping the launcher.
inline void RelaunchSkippingLauncher() {
  SetEnvironmentVariableW(L"RB2_SKIP_LAUNCHER", L"1");
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = GetCommandLineW();
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
}

}  // namespace rb2_win

#endif  // _WIN32
