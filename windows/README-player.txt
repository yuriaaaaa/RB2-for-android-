Raging Blast 2 for Windows (ROG Xbox Ally X)
=====================================================
Same game code as the Android port 0.4.2, with local 2 player and ReShade,
built for Windows x64 with the Vulkan renderer. Private build: it contains code recompiled from
your own disc, so don't share it.

Play: double-click RagingBlast2.exe (or the Desktop / Start menu shortcut).
The settings launcher opens first: D-pad (or arrows / touch) to pick a setting, A (Enter) to
change it, then Play (Start button). Settings marked "(restarts the window)" make the game
start again by itself once you press Play.

In game: hold Start + Select (View + Menu) together for "Quit the game?" - Exit or Continue.
B also means Continue.

Keep the game files on an internal SSD: a USB hard drive spins down when idle and the
game then freezes for ~2.5 s while it spins back up.

Files
  rb2.toml          all settings (the launcher edits it; Notepad works too). Fullscreen, resolution, players.
  game_path.txt      where the game files are (the extracted disc folder with default.xex).
                     If you'd rather keep a copy here, put the disc files in a "game" folder and delete this file.
  user\              your saves and profile (created on first start)
  cache\             shader cache (the first fight on each stage can hitch once while it fills)
  logs\rb2.log      log of the last run - send this if something goes wrong
  reshade\           ReShade effects: copy your phone's "Raging Blast 2/reshade" folder contents here,
                     then set reshade_enabled = true in rb2.toml

Two players: in rb2.toml set
  input_merge_controllers = false
  input_player1 = "pad1"
  input_player2 = "pad2"

Sharper picture: resolution_scale = 2 (1440p inside, more GPU work).
If the picture is wrong or it crashes on start, try graphics_backend = "d3d12".
