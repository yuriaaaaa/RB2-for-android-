// Windows build: symbols the Android JNI glue (android_main.cpp) provides on the phone.
#include <atomic>
#include <cstdint>
// Live FPS cap set from the in-game menu on Android; -1 = use the fps_cap cvar.
extern "C" std::atomic<int32_t> g_rexrestuff_live_fps_cap{-1};
