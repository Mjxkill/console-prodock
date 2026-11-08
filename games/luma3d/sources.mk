# Maintained common source list for both display profiles.
# Ordering preserves the released MAZE recipe; new modules follow it.
GAME_SOURCES := \
  src/activities.c \
  src/activity_observer.c \
  src/amber.c \
  src/arcade_core.c \
  src/game.c \
  src/hud.c \
  src/main.c \
  src/maze_events.c \
  src/maze_motion.c \
  src/maze_render.c \
  src/mini_ui.c \
  src/presentation.c \
  src/progress.c \
  src/puzzle_gpu.c \
  src/puzzle_motion.c \
  src/puzzle_presentation.c \
  src/render.c \
  src/shooter_render.c \
  src/showcase.c \
  src/simon_light.c \
  src/simon_native_gpu.c \
  src/simon_presentation.c \
  src/story.c \
  src/surface.c \
  src/workshop.c \
  src/world.c \
  minigames/l3_minigames.c \
  minigames/l3_platform.c \
  minigames/l3_shooter.c \
  minigames/l3_simon.c \
  world/packed_materials.c \
  world/packed_meshes.c \
  world/packed_scene.c \
  assets/packed_assets.S \
  ../../fw_console/gpu_v1.c \
  ../../fw_console/gpu_geometry.c \
  minigames/l3_chroma.c \
  minigames/l3_hangman.c \
  minigames/l3_othello.c \
  minigames/l3_solitaire.c \
  minigames/l3_table.c \
  src/festival.c \
  src/l3_table_progress.c \
  minigames/l3_memory.c \
  src/memory_scene.c \
  src/memory_progress.c \
  src/festival_metrics.c \
  src/submit_diag.c \
  src/card_motion.c \
  src/village_quest.c \
  src/sky_assets.c \
  src/garden.c \
  ../../fw_console/gpu_raster_commands.c \
  src/puzzle_damage.c \
  src/astrolabe.c \
  src/celestial.c \
  src/celestial_terrain.c \
  src/celestial_living.c \
  src/celestial_render.c \
  src/celestial_stone.c \
  src/celestial_moss.c \
  src/celestial_dial.c

# Common autonomous tour scheduler and real-engine driver.
GAME_SOURCES += src/full_tour.c src/full_tour_runtime.c

# Shared static background resources for both display profiles.
GAME_SOURCES += src/sky_background.c assets/cloud_background.S
